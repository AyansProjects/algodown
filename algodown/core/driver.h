/* `algodown check`, `build` and `run` for the whole language (driver.c). */
#ifndef ALGODOWN_DRIVER_H
#define ALGODOWN_DRIVER_H

#include "errors.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum { MD_COMMAND_CHECK, MD_COMMAND_BUILD, MD_COMMAND_RUN, MD_COMMAND_TEST, MD_COMMAND_FMT } MdCommand;

const char *md_source_name(MdArena *arena, const char *path);

/* Said by both frontends when a generated file has the spec's own name and folder. */
#define MD_OVERWRITES_SPEC "this would overwrite the spec"
#define MD_OVERWRITES_SPEC_HINT "choose another folder with -o, or rename the spec"

/* md_driver() results besides an exit status. */
#define MD_DRIVER_LEGACY (-100)       /* use the scalar frontend and generator */
#define MD_DRIVER_NO_BACKEND (-101)   /* the pack has no backend and the scalar frontend can't read the spec */

/* What `algodown test` has reported so far, over all targets. */
typedef struct {
    const char *name;
    size_t total, failed;
} MdReportTarget;

typedef struct {
    const char *path, *message, *hint, *target;     /* target: NULL when the error is in the document */
    size_t line, column;                            /* 0: none */
} MdReportError;

typedef struct {
    MdArena arena;
    size_t total, failed;
    bool listed;                    /* the tests were listed, not run */
    MD_VEC(MdReportTarget) targets;
    MD_VEC(MdReportError) errors;   /* problems that kept tests from running */
    bool suite;                     /* the output is one case of a suite, which reports it */
    const char *failure;            /* why the program's output is wrong, and the first lines that differ */
    const char *expected, *actual;
} MdReport;

/* Prints the end of the report. `status` is the command's exit status. */
void md_report_end(MdReport *report, bool json, int status);

typedef struct {
    MdReport *report;
    MdCommand command;
    const char *spec_path;
    const char *target;               /* --target, or NULL */
    const char *directory;            /* -o, or NULL (run: <spec folder>/build/<target>) */
    /* The scalar frontend reads this spec (silently). */
    bool (*legacy_accepts)(const char *spec_path);
    /* The canonical target name for a name or alias, or NULL if unknown. */
    const char *(*resolve_target)(const char *name);
    /* The pack file for a target (malloc), or NULL with an error printed. */
    char *(*pack_path)(const char *target);
    /* run: the words after `--`, passed to the program. */
    const char *const *program_args;
    size_t program_arg_count;
    unsigned json_version;            /* 0: human-readable, 1: --json, 2: --json=v2 */
    bool test_list, test_json;
    const char *filter;
    bool preview; /* check only, parse as 0.2 without editing */
    bool check_format;
    bool library;                     /* build only, emit an importable module without Main */
    const char *deploy;               /* build only, comma-separated additional files */
    const char *profile;              /* --profile overrides the document for this invocation */
} MdDriverRequest;

int md_driver(const MdDriverRequest *req);
void md_json_result(const char *path, const MdError *error, unsigned version);

/* Validate an unpublished full-language spec and capture its first error. */
bool md_check_full_candidate(MdArena *arena, const char *text, MdError *error);

#endif
