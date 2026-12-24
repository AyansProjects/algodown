#include "util.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void md_out_of_memory(void) {
    fputs("error: out of memory\n", stderr);
    exit(1);
}

void *md_xmalloc(size_t size) {
    void *memory = malloc(size ? size : 1);
    if (!memory) md_out_of_memory();
    return memory;
}

void *md_xcalloc(size_t count, size_t size) {
    void *memory = calloc(count ? count : 1, size ? size : 1);
    if (!memory) md_out_of_memory();
    return memory;
}

void *md_xrealloc(void *items, size_t size) {
    void *memory = realloc(items, size ? size : 1);
    if (!memory) md_out_of_memory();
    return memory;
}

void *md_grow(void *items, size_t needed, size_t *capacity, size_t width) {
    if (needed <= *capacity) return items;
    size_t next = *capacity ? *capacity : 8;
    while (next < needed) {
        if (next > SIZE_MAX / 2) md_out_of_memory();
        next *= 2;
    }
    if (next > SIZE_MAX / width) md_out_of_memory();
    items = md_xrealloc(items, next * width);
    *capacity = next;
    return items;
}

/* ------------------------------------------------------------------------------------------------ arena */

#if defined(_MSC_VER) && !defined(__clang__)
/* MSVC's UCRT C headers omit max_align_t. Its C++ <cstddef> defines it as double. */
typedef double MdArenaAlignment;
#else
typedef max_align_t MdArenaAlignment;
#endif

struct MdArenaBlock {
    MdArenaBlock *next;
    size_t used, size;
    MdArenaAlignment data[];
};

void *md_alloc(MdArena *arena, size_t size) {
    size_t align = sizeof(MdArenaAlignment);
    size = (size + align - 1) / align * align;
    if (!size) size = align;
    MdArenaBlock *block = arena->head;
    if (!block || block->size - block->used < size) {
        size_t capacity = size > 65536 ? size : 65536;
        block = md_xmalloc(sizeof *block + capacity);
        block->next = arena->head;
        block->used = 0;
        block->size = capacity;
        arena->head = block;
    }
    void *memory = (char *)block->data + block->used;
    block->used += size;
    memset(memory, 0, size);
    return memory;
}

char *md_strndup(MdArena *arena, const char *text, size_t length) {
    char *copy = md_alloc(arena, length + 1);
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}

char *md_strdup(MdArena *arena, const char *text) {
    return md_strndup(arena, text, strlen(text));
}

char *md_format(MdArena *arena, const char *format, ...) {
    MdBuf buf = {0};
    va_list args;
    va_start(args, format);
    md_buf_vprintf(&buf, format, args);
    va_end(args);
    char *text = md_buf_take(&buf, arena);
    md_buf_free(&buf);
    return text;
}

void md_arena_free(MdArena *arena) {
    MdArenaBlock *block = arena->head;
    while (block) {
        MdArenaBlock *next = block->next;
        free(block);
        block = next;
    }
    arena->head = NULL;
}

/* ------------------------------------------------------------------------------------------------ buffer */

void md_buf_reserve(MdBuf *buf, size_t extra) {
    if (extra > SIZE_MAX - buf->length - 1) md_out_of_memory();
    buf->data = md_grow(buf->data, buf->length + extra + 1, &buf->capacity, 1);
    /* Keep the text terminated even before anything is written: callers read buf->data as a string right after
     * md_buf_reserve(&buf, 0), and a fresh allocation leaves the byte unset. */
    buf->data[buf->length] = '\0';
}

void md_buf_putn(MdBuf *buf, const char *text, size_t length) {
    md_buf_reserve(buf, length);
    if (length) memcpy(buf->data + buf->length, text, length);
    buf->length += length;
    buf->data[buf->length] = '\0';
}

void md_buf_put(MdBuf *buf, const char *text) {
    md_buf_putn(buf, text, strlen(text));
}

void md_buf_putc(MdBuf *buf, char ch) {
    md_buf_putn(buf, &ch, 1);
}

void md_buf_vprintf(MdBuf *buf, const char *format, va_list args) {
    va_list copy;
    va_copy(copy, args);
    int needed = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (needed < 0) md_out_of_memory();
    md_buf_reserve(buf, (size_t)needed);
    vsnprintf(buf->data + buf->length, (size_t)needed + 1, format, args);
    buf->length += (size_t)needed;
}

void md_buf_printf(MdBuf *buf, const char *format, ...) {
    va_list args;
    va_start(args, format);
    md_buf_vprintf(buf, format, args);
    va_end(args);
}

void md_buf_clear(MdBuf *buf) {
    buf->length = 0;
    if (buf->data) buf->data[0] = '\0';
}

void md_buf_free(MdBuf *buf) {
    free(buf->data);
    buf->data = NULL;
    buf->length = buf->capacity = 0;
}

char *md_buf_take(MdBuf *buf, MdArena *arena) {
    return md_strndup(arena, buf->data ? buf->data : "", buf->length);
}

char *md_buf_detach(MdBuf *buf) {
    if (!buf->data) md_buf_reserve(buf, 0);
    char *text = buf->data;
    buf->data = NULL;
    buf->length = buf->capacity = 0;
    return text;
}

/* ------------------------------------------------------------------------------------------------ map */

static size_t hash_text(const char *text) {
    size_t hash = (size_t)14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        hash ^= *p;
        hash *= (size_t)1099511628211ULL;
    }
    return hash;
}

static size_t *find_slot(const MdMap *map, const char *key) {
    if (!map->slot_count) return NULL;
    size_t mask = map->slot_count - 1;
    for (size_t i = hash_text(key) & mask;; i = (i + 1) & mask) {
        size_t *slot = &map->slots[i];
        if (!*slot || strcmp(map->entries[*slot - 1].key, key) == 0) return slot;
    }
}

static void rehash(MdMap *map) {
    size_t size = map->slot_count ? map->slot_count : 16;
    while (size < map->count * 2 + 2) size *= 2;
    free(map->slots);
    map->slots = md_xcalloc(size, sizeof *map->slots);
    map->slot_count = size;
    /* Removed entries keep their slot so a later set finds and revives them in place of a duplicate. */
    for (size_t i = 0; i < map->count; ++i) {
        if (map->entries[i].key) *find_slot(map, map->entries[i].key) = i + 1;
    }
}

void *md_map_get(const MdMap *map, const char *key) {
    size_t *slot = find_slot(map, key);
    if (!slot || !*slot || map->entries[*slot - 1].removed) return NULL;
    return map->entries[*slot - 1].value;
}

bool md_map_has(const MdMap *map, const char *key) {
    size_t *slot = find_slot(map, key);
    return slot && *slot && !map->entries[*slot - 1].removed;
}

void md_map_set(MdMap *map, const char *key, void *value) {
    size_t *slot = find_slot(map, key);
    if (slot && *slot) {
        MdMapEntry *entry = &map->entries[*slot - 1];
        if (!entry->removed) {
            entry->value = value;
            return;
        }
        /* Python appends a key that was deleted and set again: move it to the end. */
        entry->key = NULL;
        entry->value = NULL;
        rehash(map);
    }
    map->entries = md_grow(map->entries, map->count + 1, &map->capacity, sizeof *map->entries);
    map->entries[map->count] = (MdMapEntry){key, value, false};
    ++map->count;
    ++map->live;
    if (map->count * 2 + 2 > map->slot_count) rehash(map);
    else *find_slot(map, key) = map->count;
}

bool md_map_remove(MdMap *map, const char *key) {
    size_t *slot = find_slot(map, key);
    if (!slot || !*slot || map->entries[*slot - 1].removed) return false;
    map->entries[*slot - 1].removed = true;
    --map->live;
    return true;
}

void md_map_free(MdMap *map) {
    free(map->entries);
    free(map->slots);
    memset(map, 0, sizeof *map);
}

/* ------------------------------------------------------------------------------------------------ text */

bool md_starts_with(const char *text, const char *prefix) {
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

bool md_ends_with(const char *text, const char *suffix) {
    size_t length = strlen(text), size = strlen(suffix);
    return length >= size && memcmp(text + length - size, suffix, size) == 0;
}

bool md_equal(const char *left, const char *right) {
    return strcmp(left, right) == 0;
}

char md_lower(char ch) {
    return ch >= 'A' && ch <= 'Z' ? (char)(ch - 'A' + 'a') : ch;
}

bool md_iequal(const char *left, const char *right) {
    while (*left && md_lower(*left) == md_lower(*right)) ++left, ++right;
    return md_lower(*left) == md_lower(*right);
}

bool md_istarts_with(const char *text, const char *prefix) {
    while (*prefix && md_lower(*text) == md_lower(*prefix)) ++text, ++prefix;
    return !*prefix;
}

bool md_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
}

bool md_digit(char ch) {
    return ch >= '0' && ch <= '9';
}

bool md_alpha(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

bool md_word(char ch) {
    return md_alpha(ch) || md_digit(ch) || ch == '_' || (unsigned char)ch >= 0x80;
}

char *md_strip_chars(MdArena *arena, const char *text, const char *chars) {
    while (*text && strchr(chars, *text)) ++text;
    size_t length = strlen(text);
    while (length && strchr(chars, text[length - 1])) --length;
    return md_strndup(arena, text, length);
}

char *md_strip(MdArena *arena, const char *text) {
    return md_strip_chars(arena, text, " \t\n\r\f\v");
}

char *md_lowercase(MdArena *arena, const char *text) {
    char *copy = md_strdup(arena, text);
    for (char *p = copy; *p; ++p) *p = md_lower(*p);
    return copy;
}

size_t md_chars(const char *text, size_t size) {
    size_t count = 0;
    for (size_t i = 0; i < size && text[i]; ++i) count += ((unsigned char)text[i] & 0xC0) != 0x80;
    return count;
}

char *md_read_file(const char *path, size_t *length) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    MdBuf buf = {0};
    char chunk[65536];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, file)) > 0) md_buf_putn(&buf, chunk, got);
    int failed = ferror(file);
    fclose(file);
    if (failed) {
        md_buf_free(&buf);
        errno = EIO;
        return NULL;
    }
    if (length) *length = buf.length;
    return md_buf_detach(&buf);
}

size_t utf8_prefix(const char *text, size_t chars) {
    size_t i = 0;
    while (text[i] && chars) {
        ++i;
        while (((unsigned char)text[i] & 0xC0) == 0x80) ++i;
        --chars;
    }
    return i;
}

static bool md_number_space(char ch) { return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r'; }

static const char *md_number_digits(const char *p) {
    if (*p < '0' || *p > '9') return NULL;
    while (*p >= '0' && *p <= '9') ++p;
    return p;
}

bool md_number_text(const char *text, bool whole) {
    const char *p = text;
    while (md_number_space(*p)) ++p;
    if (*p == '+' || *p == '-') ++p;
    if (!(p = md_number_digits(p))) return false;
    if (!whole && *p == '.' && !(p = md_number_digits(p + 1))) return false;
    if (!whole && (*p == 'e' || *p == 'E')) {
        ++p;
        if (*p == '+' || *p == '-') ++p;
        if (!(p = md_number_digits(p))) return false;
    }
    while (md_number_space(*p)) ++p;
    return *p == 0;
}

MdHexFloat md_hex_float(double value) {
    MdHexFloat out;
    if (!isfinite(value) || value == 0) {
        snprintf(out.text, sizeof out.text, "%s%s", signbit(value) ? "-" : "",
                 isnan(value) ? "nan" : value == 0 ? "0x0p+0" : "inf");
        return out;
    }
    int exponent;
    double fraction = frexp(fabs(value), &exponent) * 2 - 1; /* 1.fraction x 2^(exponent - 1) */
    char digits[17];
    snprintf(digits, sizeof digits, "%013llx", (unsigned long long)ldexp(fraction, 52));
    size_t count = 13;
    while (count && digits[count - 1] == '0') --count;
    digits[count] = 0;
    snprintf(out.text, sizeof out.text, "%s0x1%s%sp%+d", value < 0 ? "-" : "", count ? "." : "", digits, exponent - 1);
    return out;
}
