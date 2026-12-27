/* Algodown core -> Zig 0.14+: `main.zig` plus the runtime `mdc.zig`, built with `zig build-exe` and the C library
 * (Zig brings its own for every target). Linked .zig files are imported; their `pub` functions are the native
 * functions. A port of the reference compiler's languages/zig; the walk itself is in walk.h, which the Mojo pack
 * shares. */
#include "walk.h"

#include "runtime_files.h"

static const KitPack PACK = {"zig", false, zig_glue};

static void write(Dyn *d, const MdFiles *out) {
    bk_file(out, "main.zig", zig_module(d, &PACK));
    dyn_runtime_file(out, md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.zig");
}

static void setup(Dyn *d, MdArena *A, const IrModule *m, const char *spec, BkFail *fail) {
    dyn_init(d, A, m, spec, fail);
    d->indent_unit = "    ";
    d->comment = "//";
    d->w = kw_new(A, d->indent_unit);
    zig_state(d);
    zig_names(d);
    dyn_func_names(d);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, setup, write);
}

static char *available(const MdHost *host) {
    char *zig = bk_find_tool(host, (const char *const[]){"zig", NULL}, NULL);
    if (!zig) return bk_strdup("no zig on PATH");
    free(zig);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    bk_cmd_reset();
#if defined(_WIN32)
    const char *exe = bk_keepf("%s.exe", project);
#else
    const char *exe = bk_keep(project);
#endif
    char *zig = bk_find_tool(host, (const char *const[]){"zig", NULL}, NULL);
    const char *tool = bk_keep(zig ? zig : "zig");
    free(zig);
    return (MdRunCommands){NULL, bk_argv(tool, "build-exe", "main.zig", "-lc", "-O", "ReleaseSafe", "--name", bk_keep(project), NULL),
                           bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "zig", "Zig", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NULL, NULL, false, emit_module, NULL, NULL, available, commands, NULL};
    return &backend;
}
