#ifndef ALGODOWN_NATIVE_GENERATOR_H
#define ALGODOWN_NATIVE_GENERATOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A generator reads the checked program for the duration of emit(). */
#define ALGODOWN_GENERATOR_ABI 12u
#define ALGODOWN_GENERATOR_SYMBOL algodown_generator_v12
#define ALGODOWN_QUOTE_IMPL(symbol) #symbol
#define ALGODOWN_QUOTE(symbol) ALGODOWN_QUOTE_IMPL(symbol)
#define ALGODOWN_GENERATOR_ENTRY ALGODOWN_QUOTE(ALGODOWN_GENERATOR_SYMBOL)
#if defined(_WIN32)
#define ALGODOWN_GENERATOR_EXPORT __declspec(dllexport)
#else
#define ALGODOWN_GENERATOR_EXPORT
#endif

typedef enum {
    MD_INT, MD_BOOL, MD_TEXT, MD_FLOAT
} MdType;

typedef enum {
    MD_INTEGER, MD_BOOLEAN, MD_STRING, MD_VARIABLE,
    MD_NEGATE, MD_ADD, MD_SUBTRACT, MD_MULTIPLY, MD_FLOOR_DIVIDE, MD_MODULO,
    MD_EQUAL, MD_NOT_EQUAL, MD_LESS, MD_LESS_EQUAL, MD_GREATER, MD_GREATER_EQUAL,
    MD_NOT, MD_AND, MD_OR, MD_CALL, MD_LENGTH, MD_CONCAT, MD_REPEAT, MD_POWER,
    MD_FLOAT_LITERAL, MD_TO_FLOAT, MD_DIVIDE, MD_BIND, MD_TO_TEXT,
    MD_ABS, MD_MIN, MD_MAX, MD_ROUND_INT, MD_ROUND_TO, MD_UTF8_BYTE, MD_UTF8_CHAR, MD_FAILURE
} MdExprKind;

typedef struct {
    MdExprKind kind;
    MdType type;
    union {
        int64_t integer;
        double floating;
        bool boolean;
        const char *text;
        size_t variable;
        struct { size_t left, right; } operands;
        struct { size_t function, first_argument; } call;
        /* Evaluate initializer once, then evaluate body with the binding in scope. */
        struct { size_t variable, initializer, body; } binding;
    } value;
} MdExpr;

typedef struct {
    const char *name;
    MdType type;
} MdVariable;

typedef struct { size_t first, past; } MdBlock;

typedef struct {
    size_t expression, next;
} MdArgument;

typedef struct {
    const char *name;
    MdType type;
    size_t first_parameter, parameter_count;
    MdBlock body;
    size_t line; /* the spec line of its `def` */
    bool host_only;
} MdFunction;

typedef enum {
    MD_DECLARE, MD_ASSIGN, MD_PRINT, MD_IF, MD_WHILE, MD_RANGE, MD_RETURN,
    MD_BREAK, MD_CONTINUE, MD_PASS, MD_PARALLEL_SUM
} MdStatementKind;

typedef struct {
    size_t variable, start, stop, step;
    size_t threads; /* SIZE_MAX lets the execution runtime choose. */
    size_t accumulator, term;
} MdParallelSum;

typedef struct {
    MdStatementKind kind;
    size_t line, next;
    union {
        struct { size_t variable, expression; } assignment;
        size_t first_argument;
        size_t expression;
        struct { size_t condition; MdBlock body, alternate; } branch;
        struct { size_t variable, start, stop, step; MdBlock body; } range;
        MdParallelSum parallel_sum;
    } value;
} MdStatement;

typedef struct {
    const char *project;
    const MdVariable *variables;
    size_t variable_count;
    const MdExpr *expressions;
    size_t expression_count;
    const MdStatement *statements;
    size_t statement_count;
    MdBlock constants, main;
    const MdFunction *functions;
    size_t function_count;
    const MdArgument *arguments;
} MdProgram;

typedef bool (*MdWrite)(void *output, const char *text, size_t size);

/* Where emit() writes. The compiler opens <project><extension> before emit() starts and keeps every file
 * staged until emit() succeeds: a failed emit leaves the output directory as it was. */
typedef struct {
    void *context;
    /* Appends text to the file being written. */
    MdWrite write;
    /* Finishes the current file and starts <project><suffix> beside it, for a target that needs several
     * files. The suffix is one to 16 characters from [A-Za-z0-9._-], starts with '.' or '_', and differs
     * from the files already written. */
    bool (*next_file)(void *context, const char *suffix);
    /* Rejects the program with a compile error at a spec line (0 for none) and an optional hint. A
     * generator reports at most one error and then returns false from emit(). */
    void (*error)(void *context, size_t line, const char *message, const char *hint);
} MdOutput;

typedef struct {
    unsigned abi;
    const char *target;
    const char *extension;
    bool (*emit)(const MdProgram *program, const MdOutput *output);
    bool supports_float;
    bool supports_parallel_sum;
} MdGenerator;

typedef const MdGenerator *(*MdLoadGenerator)(void);

/* Optional entry point for source-aware scalar packs. The v12 tables stay unchanged. */
#define ALGODOWN_SOURCE_ENTRY "algodown_emit_source_v1"
/* update_lines, when supplied, is indexed only at MD_PARALLEL_SUM statements. */
typedef bool (*MdEmitSource)(const MdProgram *, const MdOutput *, const char *spec, const size_t *update_lines);

/* ------------------------------------------------------------------------------------------------ backends
 *
 * A backend generates the whole language from the checked module (core/ir.h): classes, generics, collections,
 * lambdas, errors and natives. A pack exports it beside its generator; the compiler uses it for every program the
 * checker accepts and keeps the generator above for the scalar programs only it reads. */
#define ALGODOWN_BACKEND_ABI 5u
#define ALGODOWN_BACKEND_SYMBOL algodown_backend_v1
#define ALGODOWN_BACKEND_ENTRY ALGODOWN_QUOTE(ALGODOWN_BACKEND_SYMBOL)

struct IrModule;
struct IrFunc;

typedef struct {
    void *context;
    /* Adds a generated file at `path` (relative to the output folder, '/' separated). */
    bool (*file)(void *context, const char *path, const char *text, size_t size);
    /* Rejects the program with a compile error at a spec line (0 for none) and an optional hint. */
    void (*error)(void *context, size_t line, const char *message, const char *hint);
    /* The compiler's services, for a backend that writes its program through another tool. */
    const struct MdHost *host;
} MdFiles;

/* Optional full-backend entry. Older packs keep the same v5 table and fail
 * closed when a library is requested. */
#define ALGODOWN_LIBRARY_SYMBOL algodown_emit_library_v1
#define ALGODOWN_LIBRARY_ENTRY ALGODOWN_QUOTE(ALGODOWN_LIBRARY_SYMBOL)
typedef bool (*MdEmitLibrary)(const struct IrModule *, const char *spec_name, const MdFiles *);

/* How to build and run a generated program inside its folder: NULL-terminated argument lists (the first item is
 * the program, found on PATH). */
typedef struct {
    const char *const *const *checks;   /* NULL-terminated list of commands run first (a shader validator), or NULL */
    const char *const *build;           /* NULL: nothing to build */
    const char *const *run;
    const char *const *env;             /* "NAME=value" pairs, NULL-terminated, or NULL */
} MdRunCommands;

/* What the compiler offers a backend at run time. */
typedef struct MdHost {
    /* The full path of a program on PATH (malloc), or NULL. */
    char *(*find_program)(const char *name);
    /* An environment variable (malloc), or NULL. */
    char *(*environment)(const char *name);
    /* What a command prints on stdout (malloc; stderr is discarded), or NULL if it could not run or failed. */
    char *(*capture)(const char *const *argv);
    /* A regular file exists at path. */
    bool (*is_file)(const char *path);
    /* A new empty folder for scratch files (malloc), or NULL. Delete what you put in it, then the folder. */
    char *(*temp_directory)(void);
    /* Writes size bytes of text to path, replacing what was there. */
    bool (*write_file)(const char *path, const char *text, size_t size);
    /* The bytes of path with a zero after them (malloc; *size leaves the zero out), or NULL. */
    char *(*read_file)(const char *path, size_t *size);
    /* Deletes a file or an empty folder. */
    void (*remove)(const char *path);
    /* Runs argv (argv[0] found on PATH) in `directory`: its exit status, or -1 if it could not start. Its stderr
     * goes to *errors (malloc) when errors is not NULL; its stdout is discarded. */
    int (*run_in)(const char *const *argv, const char *directory, char **errors);
    bool fast;                   /* selected numerical profile for this build */
    bool parallel_sum;           /* program contains the fixed-tree reduction */
} MdHost;

typedef struct {
    unsigned abi;
    const char *target;
    const char *title;                  /* how people write it: "C#" */
    const char *version;
    const char *features;               /* comma-separated FEATURES it supports */
    const char *comment;                /* line comment */
    const char *const *tags;            /* more fence tags for native code, NULL-terminated */
    const char *const *reserved_entry_names;
    const char *const *native_also;     /* other targets whose native code this pack can use */
    const char *const *compiled_with;   /* extensions of linked files compiled with the program */
    bool keeps_folders;
    /* Generates the program into `out`; false after out->error. */
    bool (*emit_module)(const struct IrModule *module, const char *spec_name, const MdFiles *out);
    /* A native function's signature in this language, for error hints (allocated with malloc). */
    char *(*native_sig)(const struct IrModule *module, const struct IrFunc *func);
    /* A part of the module this language can't express beyond the features: fills message, line and hint (malloc)
     * and returns true. NULL: none. */
    bool (*rejects)(const struct IrModule *module, char **message, size_t *line, char **hint);
    /* Why the language can't be run here (malloc), or NULL when it can. NULL: always available. */
    char *(*available)(const MdHost *host);
    /* The commands for a program written to out_dir (absolute); extra: linked files to compile with it. The lists
     * stay valid until the next call. */
    MdRunCommands (*commands)(const MdHost *host, const char *out_dir, const char *project, const char *const *extra);
    /* Programs the backend runs while it generates (NULL-terminated), or NULL for none. When none of them is on
     * PATH and the pack's scalar generator reads the spec, the compiler generates with that generator instead,
     * so generation needs only the compiler and the pack. */
    const char *const *generation_tools;
} MdBackend;

typedef const MdBackend *(*MdLoadBackend)(void);

#endif
