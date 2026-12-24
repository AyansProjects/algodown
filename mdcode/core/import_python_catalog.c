#include "import_python.h"

#include "frontend.h"
#include "host.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

static uint32_t word(const unsigned char *source, bool little_endian) {
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) value = (value << 8) | source[little_endian ? 3 - i : i];
    return value;
}

static const unsigned char *entry(const MdImportCatalog *catalog, uint32_t table, size_t index, size_t *length) {
    const unsigned char *at = catalog->bytes + table + index * 8;
    *length = word(at, catalog->little_endian);
    return catalog->bytes + word(at + 4, catalog->little_endian);
}

static bool valid_table(const MdImportCatalog *catalog, size_t bytes, uint32_t table) {
    if (table > bytes || catalog->count > (bytes - table) / 8) return false;
    for (size_t i = 0; i < catalog->count; ++i) {
        const unsigned char *at = catalog->bytes + table + i * 8;
        uint32_t length = word(at, catalog->little_endian), offset = word(at + 4, catalog->little_endian);
        if (offset >= bytes || length >= bytes - offset || catalog->bytes[(size_t)offset + length] != 0) return false;
    }
    return true;
}

bool md_import_catalog(MdArena *arena, const char *option, MdImportCatalog *catalog) {
    const char *equals = strchr(option, '='), *path = equals + 1;
    FILE *file = md_host_open_input(path);
    if (!file) {
        fprintf(stderr, "%s: error: %s\n", path, strerror(errno));
        return false;
    }
    MdBuf data = {0};
    char chunk[8192];
    size_t size;
    while ((size = fread(chunk, 1, sizeof chunk, file)) != 0) md_buf_putn(&data, chunk, size);
    bool ok = !ferror(file);
    if (fclose(file) != 0) ok = false;

    const unsigned char *bytes = (const unsigned char *)data.data;
    const uint32_t magic = UINT32_C(0x950412de);
    if (ok && data.length >= 28) {
        bool little_endian = word(bytes, true) == magic;
        uint32_t version = word(bytes + 4, little_endian);
        ok = (little_endian || word(bytes, false) == magic) && (version >> 16) <= 1;
        MdImportCatalog candidate = {md_strndup(arena, option, (size_t)(equals - option)), bytes,
            word(bytes + 8, little_endian), word(bytes + 12, little_endian),
            word(bytes + 16, little_endian), little_endian};
        ok = ok && valid_table(&candidate, data.length, candidate.originals) &&
                   valid_table(&candidate, data.length, candidate.translations);
        for (size_t i = 0; ok && i < candidate.count; ++i) {
            size_t length;
            const unsigned char *translation = entry(&candidate, candidate.translations, i, &length);
            ok = md_invalid_utf8(translation, length) == SIZE_MAX;
        }
        if (ok) {
            candidate.bytes = (const unsigned char *)md_strndup(arena, data.data, data.length);
            *catalog = candidate;
        }
    } else {
        ok = false;
    }
    md_buf_free(&data);
    if (!ok) fprintf(stderr, "%s: error: expected a valid UTF-8 GNU MO catalog\n", path);
    return ok;
}

const PyNode *md_catalog_message(MdArena *arena, const MdImportCatalog *catalog,
                                 const PyNode *context, const PyNode *message) {
    const PyConst *id = &message->u.Constant, *ctx = context ? &context->u.Constant : NULL;
    size_t prefix = ctx ? ctx->size + 1 : 0;
    for (size_t i = 0; i < catalog->count; ++i) {
        size_t length;
        const unsigned char *original = entry(catalog, catalog->originals, i, &length);
        if (length != prefix + id->size || memcmp(original + prefix, id->text, id->size) != 0) continue;
        if (ctx && (original[ctx->size] != 4 || memcmp(original, ctx->text, ctx->size) != 0)) continue;
        const unsigned char *translation = entry(catalog, catalog->translations, i, &length);
        if (memchr(translation, 0, length)) return message;
        PyNode *result = md_alloc(arena, sizeof *result);
        *result = *message;
        result->u.Constant.text = (const char *)translation;
        result->u.Constant.size = length;
        return result;
    }
    return message;
}

const char *md_catalog_plural_rule(MdArena *arena, const MdImportCatalog *catalog) {
    for (size_t i = 0; i < catalog->count; ++i) {
        size_t length;
        entry(catalog, catalog->originals, i, &length);
        if (length != 0) continue;
        const char *header = (const char *)entry(catalog, catalog->translations, i, &length);
        while (*header) {
            size_t line = strcspn(header, "\n");
            if (md_istarts_with(header, "Plural-Forms:")) {
                const char *rule = strstr(header, "plural=");
                if (!rule || (size_t)(rule - header) >= line) break;
                rule += sizeof "plural=" - 1;
                MdBuf expression = {0};
                for (; *rule && (size_t)(rule - header) < line && *rule != ';'; ++rule) {
                    if (*rule != ' ' && *rule != '\t' && *rule != '\r') md_buf_putc(&expression, *rule);
                }
                const char *result = md_buf_take(&expression, arena);
                md_buf_free(&expression);
                return result;
            }
            header += line;
            if (*header) ++header;
        }
    }
    return "n!=1";
}

const char *md_catalog_plural_message(MdArena *arena, const MdImportCatalog *catalog,
                                      const char *singular, const char *plural, size_t index, const char *fallback) {
    size_t first = strlen(singular), second = strlen(plural);
    for (size_t i = 0; i < catalog->count; ++i) {
        size_t length;
        const char *id = (const char *)entry(catalog, catalog->originals, i, &length);
        if (length != first + second + 1 || memcmp(id, singular, first + 1) != 0 ||
            memcmp(id + first + 1, plural, second) != 0) continue;
        const char *message = (const char *)entry(catalog, catalog->translations, i, &length);
        for (size_t form = 0; form < index; ++form) {
            const char *separator = memchr(message, 0, length);
            if (!separator) return fallback;
            size_t consumed = (size_t)(separator + 1 - message);
            message += consumed;
            length -= consumed;
        }
        size_t size = strlen(message);
        return md_strndup(arena, message, size);
    }
    return fallback;
}

void md_python_catalog_test(MdBuf *out, const MdImportCatalog *catalog, const char *key) {
    /* A bare language selects gettext's default territory, when supplied. */
    static const char *const defaults[] = {
        "ca_ES", "da_DK", "de_DE", "el_GR", "es_ES", "eu_ES", "fa_IR", "fi_FI", "fr_FR", "he_IL",
        "hu_HU", "id_ID", "it_IT", "ja_JP", "ko_KR", "nl_NL", "pl_PL", "pt_PT", "ru_RU", "sk_SK",
        "sl_SI", "sv_SE", "tr_TR", "uk_UA", "vi_VN", "zh_CN",
    };
    size_t alias = 0;
    for (size_t i = 0; i < sizeof defaults / sizeof *defaults; ++i) {
        if (md_equal(catalog->locale, defaults[i])) alias = strcspn(catalog->locale, "_");
    }
    md_buf_printf(out, "md_import_py_catalog_matches(%s, \"%s\", \"%.*s\")",
                  key, catalog->locale, (int)alias, catalog->locale);
}
