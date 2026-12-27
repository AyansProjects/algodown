/* What every backend (languages/<id>/backend.c) shares: the module it prints, an arena, an error exit, and the
 * kit. A backend is a port of the reference compiler's languages/<id>/backend.py. */
#ifndef ALGODOWN_BACKEND_H
#define ALGODOWN_BACKEND_H

#include "generator.h"
#include "kit.h"

#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

/* The reference's CompileError raised by a backend: the emit returns false with this error. */
typedef struct {
    jmp_buf jump;
    size_t line;
    const char *message, *hint;
} BkFail;

MD_NORETURN void bk_fail(BkFail *fail, size_t line, const char *message, const char *hint);

/* Emits with error handling: run(ctx) fills out; a bk_fail inside it is reported through out->error. */
bool bk_emit(const MdFiles *out, void (*run)(void *ctx, BkFail *fail), void *ctx);
bool bk_file(const MdFiles *out, const char *path, const char *text);

/* A runtime file embedded in the pack at build time (languages/<id>/runtime/). */
typedef struct {
    const char *path;
    const char *text;
    size_t size;
} BkRuntimeFile;
const char *bk_runtime(const BkRuntimeFile *files, size_t count, const char *path);

/* A version module: the runtime file <prefix><major>_<minor><suffix>, which says what is different from that version
 * of the language on. The rest of the runtime is the core: every supported version reads it the same way.
 * bk_next_module finds the one after `after` (NULL: the oldest), or returns false. */
typedef struct {
    int major, minor;
    const BkRuntimeFile *file;
} BkModule;
bool bk_next_module(const BkRuntimeFile *files, size_t count, const char *prefix, const char *suffix,
                    const BkModule *after, BkModule *next);

/* Run commands (MdBackend.commands): strings and lists that stay valid until the next bk_cmd_reset(). */
void bk_cmd_reset(void);
const char *bk_keep(const char *text);
const char *bk_keepf(const char *format, ...) MD_PRINTF(1, 2);
/* A NULL-terminated argument list of the arguments (strings are not copied: keep them first). */
const char *const *bk_argv(const char *first, ...);
/* argv followed by more (a NULL-terminated list, or NULL). */
const char *const *bk_argv_concat(const char *const *argv, const char *const *more);
/* An explicit opt-in keeps ordinary C toolchains usable without an OpenMP library. */
static inline const char *const *bk_parallel_flags(const MdHost *host, const char *const *argv) {
    if (!host->parallel_sum) return argv;
    char *value = host->environment("ALGODOWN_OPENMP");
    bool enabled = value && strcmp(value, "1") == 0;
    free(value);
    return enabled ? bk_argv_concat(argv, bk_argv("-fopenmp", NULL)) : argv;
}
/* find_tool(*names, homes=...): the first name on PATH, else in <home>/bin of each of homes (NULL-terminated, may be
 * NULL): an entry with a path separator is a folder, any other the name of an environment variable that holds one.
 * malloc'd, or NULL. */
char *bk_find_tool(const MdHost *host, const char *const *names, const char *const *homes);
/* The names in dir that end in suffix ("" for any), sorted by code point: its files, or its folders when folders is
 * true. NULL-terminated, kept like the rest; empty if dir can't be read. */
const char *const *bk_list(const char *dir, bool folders, const char *suffix);
/* A malloc'd copy (for MdBackend.available and native_sig). */
char *bk_strdup(const char *text);

#define IS(a, b) (strcmp((a), (b)) == 0)

#endif
