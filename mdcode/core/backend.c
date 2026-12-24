/* What every backend shares (backend.h). */
#include "backend.h"

#include <stdarg.h>
#include <stdio.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

void bk_fail(BkFail *fail, size_t line, const char *message, const char *hint) {
    fail->line = line;
    fail->message = message;
    fail->hint = hint;
    longjmp(fail->jump, 1);
}

bool bk_emit(const MdFiles *out, void (*run)(void *ctx, BkFail *fail), void *ctx) {
    ir_types_init();
    BkFail fail;
    if (setjmp(fail.jump) == 0) {
        run(ctx, &fail);
        return true;
    }
    out->error(out->context, fail.line, fail.message, fail.hint);
    return false;
}

bool bk_file(const MdFiles *out, const char *path, const char *text) {
    return out->file(out->context, path, text, strlen(text));
}

const char *bk_runtime(const BkRuntimeFile *files, size_t count, const char *path) {
    for (size_t i = 0; i < count; ++i)
        if (strcmp(files[i].path, path) == 0) return files[i].text;
    return NULL;
}

static bool version_number(const char **text, int *out) {
    const char *p = *text;
    int n = 0;
    while (*p >= '0' && *p <= '9' && n < 100000) n = n * 10 + (*p++ - '0');
    if (p == *text) return false;
    *text = p;
    *out = n;
    return true;
}

bool bk_next_module(const BkRuntimeFile *files, size_t count, const char *prefix, const char *suffix,
                    const BkModule *after, BkModule *next) {
    BkModule best = {0, 0, NULL};
    size_t length = strlen(prefix);
    for (size_t i = 0; i < count; ++i) {
        if (strncmp(files[i].path, prefix, length) != 0) continue;
        const char *p = files[i].path + length;
        int major, minor;
        if (!version_number(&p, &major) || *p++ != '_' || !version_number(&p, &minor) || strcmp(p, suffix) != 0) continue;
        if (after && (major < after->major || (major == after->major && minor <= after->minor))) continue;
        if (best.file && (major > best.major || (major == best.major && minor > best.minor))) continue;
        best = (BkModule){major, minor, &files[i]};
    }
    if (best.file) *next = best;
    return best.file != NULL;
}

/* ------------------------------------------------------------------------------------------------ commands */

static MdArena command_arena;

void bk_cmd_reset(void) { md_arena_free(&command_arena); }

const char *bk_keep(const char *text) { return md_strdup(&command_arena, text); }

const char *bk_keepf(const char *format, ...) {
    MdBuf buf = {0};
    va_list args;
    va_start(args, format);
    md_buf_vprintf(&buf, format, args);
    va_end(args);
    char *out = md_buf_take(&buf, &command_arena);
    md_buf_free(&buf);
    return out;
}

const char *const *bk_argv(const char *first, ...) {
    size_t n = 0;
    va_list args;
    va_start(args, first);
    for (const char *a = first; a; a = va_arg(args, const char *)) ++n;
    va_end(args);
    const char **out = md_alloc(&command_arena, (n + 1) * sizeof *out);
    size_t i = 0;
    va_start(args, first);
    for (const char *a = first; a; a = va_arg(args, const char *)) out[i++] = a;
    va_end(args);
    out[i] = NULL;
    return out;
}

const char *const *bk_argv_concat(const char *const *argv, const char *const *more) {
    size_t a = 0, b = 0;
    while (argv && argv[a]) ++a;
    while (more && more[b]) ++b;
    const char **out = md_alloc(&command_arena, (a + b + 1) * sizeof *out);
    for (size_t i = 0; i < a; ++i) out[i] = argv[i];
    for (size_t i = 0; i < b; ++i) out[a + i] = more[i];
    out[a + b] = NULL;
    return out;
}

char *bk_strdup(const char *text) {
    if (!text) return NULL;
    size_t n = strlen(text) + 1;
    char *out = malloc(n);
    if (out) memcpy(out, text, n);
    return out;
}

char *bk_find_tool(const MdHost *host, const char *const *names, const char *const *homes) {
    for (size_t i = 0; names[i]; ++i) {
        char *found = host->find_program(names[i]);
        if (found) return found;
    }
    for (size_t h = 0; homes && homes[h]; ++h) {
        /* a folder (it has a path separator), or the name of an environment variable that holds one */
        bool folder = strchr(homes[h], '/') || strchr(homes[h], '\\');
        char *home = folder ? bk_strdup(homes[h]) : host->environment(homes[h]);
        if (!home || !*home) {
            free(home);
            continue;
        }
        for (size_t i = 0; names[i]; ++i) {
            MdBuf path = {0};
            md_buf_printf(&path, "%s/bin/%s", home, names[i]);
            if (host->is_file(path.data)) {
                free(home);
                return md_buf_detach(&path);
            }
#if defined(_WIN32)
            md_buf_put(&path, ".exe");
            if (host->is_file(path.data)) {
                free(home);
                return md_buf_detach(&path);
            }
#endif
            md_buf_free(&path);
        }
        free(home);
    }
    return NULL;
}

static int by_code_point(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);   /* UTF-8 byte order is code point order */
}

const char *const *bk_list(const char *dir, bool folders, const char *suffix) {
    MD_VEC(const char *) names = {0};
#if defined(_WIN32)
    MdBuf pattern = {0};
    md_buf_printf(&pattern, "%s\\*", dir);
    int length = MultiByteToWideChar(CP_UTF8, 0, pattern.data, -1, NULL, 0);
    wchar_t *wide = length > 0 ? md_xmalloc((size_t)length * sizeof *wide) : NULL;
    WIN32_FIND_DATAW data = {0};   /* filled by FindFirstFileW; zeroed so MSVC's /W4 sees it initialised */
    HANDLE h = INVALID_HANDLE_VALUE;
    if (wide && MultiByteToWideChar(CP_UTF8, 0, pattern.data, -1, wide, length)) h = FindFirstFileW(wide, &data);
    free(wide);
    md_buf_free(&pattern);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            bool is_dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            int n = WideCharToMultiByte(CP_UTF8, 0, data.cFileName, -1, NULL, 0, NULL, NULL);
            if (n <= 0 || is_dir != folders) continue;
            char *name = md_xmalloc((size_t)n);
            WideCharToMultiByte(CP_UTF8, 0, data.cFileName, -1, name, n, NULL, NULL);
            if (strcmp(name, ".") && strcmp(name, "..") && md_ends_with(name, suffix)) md_vec_push(&names, bk_keep(name));
            free(name);
        } while (FindNextFileW(h, &data));
        FindClose(h);
    }
#else
    DIR *dp = opendir(dir);
    if (dp) {
        struct dirent *entry;
        while ((entry = readdir(dp))) {
            const char *name = entry->d_name;
            if (!strcmp(name, ".") || !strcmp(name, "..") || !md_ends_with(name, suffix)) continue;
            MdBuf path = {0};
            md_buf_printf(&path, "%s/%s", dir, name);
            struct stat st;
            bool ok = stat(path.data, &st) == 0 && (folders ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode));
            md_buf_free(&path);
            if (ok) md_vec_push(&names, bk_keep(name));
        }
        closedir(dp);
    }
#endif
    if (names.count) qsort(names.items, names.count, sizeof *names.items, by_code_point);
    md_vec_push(&names, NULL);
    const char *const *out = bk_argv_concat(bk_argv(NULL), names.items);
    md_vec_free(&names);
    return out;
}
