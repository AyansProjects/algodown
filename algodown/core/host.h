#ifndef ALGODOWN_NATIVE_HOST_H
#define ALGODOWN_NATIVE_HOST_H

#include "generator.h"
#include <stdio.h>

#if defined(_WIN32)
#define MD_PACK_SUFFIX ".dll"
#include <wchar.h>
char *md_host_utf8(const wchar_t *text);
#else
#define MD_PACK_SUFFIX ".so"
#endif

char *md_host_environment(const char *name);
char *md_host_executable_directory(void);
FILE *md_host_open_input(const char *path);
/* The same for a text file someone wrote: a UTF-8 byte order mark at the start, as Windows PowerShell 5.1 and
 * some editors add, is skipped. */
FILE *md_host_open_text(const char *path);
FILE *md_host_stage(char *path_template);
bool md_host_directory(const char *path);
bool md_host_new_directory(const char *path);
typedef enum { MD_PATH_ERROR, MD_PATH_FILE, MD_PATH_DIRECTORY, MD_PATH_OTHER } MdPathKind;
MdPathKind md_host_path_kind(const char *path);
bool md_host_regular_file(const char *path);
/* Whether two paths lead to one existing file, through links or different letter case. */
bool md_host_same_file(const char *a, const char *b);
bool md_host_replace(const char *source, const char *destination);
void md_host_discard(const char *path);
bool md_host_list(const char *directory, void (*visit)(const char *name, void *data), void *data);
void *md_host_library(const char *path, char *error, size_t capacity);
MdLoadGenerator md_host_generator(void *library);
MdEmitSource md_host_source_emitter(void *library);
MdLoadBackend md_host_backend(void *library);
MdEmitLibrary md_host_library_emitter(void *library);
void md_host_close(void *library);
/* The full path of a program on PATH (malloc), or NULL. */
char *md_host_find_program(const char *name);
/* Runs argv (argv[0] looked up on PATH) in `directory` with extra "NAME=value" environment pairs (or NULL),
 * stdin, stdout and stderr shared. Returns its exit status, or -1 if it could not start. */
int md_host_run(const char *const *argv, const char *directory, const char *const *env);
/* md_host_run, with the program's stdout written to `out` and its stderr to `err` (open files, or NULL to share). */
int md_host_run_to(const char *const *argv, const char *directory, const char *const *env, FILE *out, FILE *err);
/* md_host_run_to for the generated program itself. On Windows its console, if it has one, reads and writes UTF-8
 * while it runs (some languages encode output in the console's code page, even when it goes to a pipe), and
 * Ctrl+C stops the program only, so that the console's code pages are put back after it. */
int md_host_run_program(const char *const *argv, const char *directory, const char *const *env, FILE *out, FILE *err);
/* What argv prints on stdout (malloc), or NULL if it could not start or exited non-zero. stderr is discarded. */
char *md_host_capture(const char *const *argv);
/* An absolute version of `path` (malloc), or NULL. */
char *md_host_absolute(const char *path);
/* The file `name` in `directory` with every link in its path followed (malloc), or NULL. *outside says that the file
 * exists but is not inside `directory`, which may itself be reached through a link. */
char *md_host_resolve_inside(const char *directory, const char *name, bool *outside);
/* A new empty folder for scratch files (malloc), or NULL. */
char *md_host_temp_directory(void);
/* Writes size bytes of text to path, replacing what was there. */
bool md_host_write_file(const char *path, const char *text, size_t size);
/* The bytes of path with a zero after them (malloc; *size, when size is not NULL, leaves the zero out), or NULL. */
char *md_host_read_file(const char *path, size_t *size);
/* Deletes a file or an empty folder. */
void md_host_remove(const char *path);
/* Runs argv in `directory` with its stdout discarded and its stderr kept in *errors (malloc; NULL errors: dropped).
 * Returns its exit status, or -1 if it could not start. */
int md_host_run_in(const char *const *argv, const char *directory, char **errors);

#endif
