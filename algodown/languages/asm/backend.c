/* Algodown core -> assembly for this machine. A port of the reference compiler's languages/asm/backend.py.
 *
 * The C pack writes the program in C11; the machine's C compiler turns it into assembly (`cc -S`), which is what
 * the build folder gets. So the assembly is exactly what the C target runs, for the CPU and OS that built it
 * (arm64 macOS, x86-64 Linux, ...): rebuild on the machine you target. ```asm Native blocks go to natives.s.
 *
 * The pack embeds the C pack's runtime (build.sh and build.ps1 take it from languages/c/runtime). */
#define C_BACKEND_AS_LIBRARY
#include "../c/backend.c"

#include "runtime_files.h"

static const char *const CC_FLAGS[] = {"-std=c11", "-O1", "-fwrapv", "-ffp-contract=off", "-w",
                                       "-fno-asynchronous-unwind-tables", "-S", NULL};

/* platform.machine() and platform.system() of the machine the pack was built for. */
#if defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
#if defined(__APPLE__)
#define ASM_MACHINE "arm64"
#elif defined(_WIN32)
#define ASM_MACHINE "ARM64"
#else
#define ASM_MACHINE "aarch64"
#endif
#define ASM_COMMENT "//"
#elif defined(_WIN32)
#define ASM_MACHINE "AMD64"
#define ASM_COMMENT "#"
#else
#define ASM_MACHINE "x86_64"
#define ASM_COMMENT "#"
#endif
#if defined(__APPLE__)
#define ASM_SYSTEM "Darwin"
#elif defined(_WIN32)
#define ASM_SYSTEM "Windows"
#elif defined(__linux__)
#define ASM_SYSTEM "Linux"
#else
#define ASM_SYSTEM "Unix"
#endif

static const char *basename_of(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* Runs `cc -S` on name (a .c file in dir), reading back the .s file it writes. */
static const char *assemble(Dyn *d, const MdHost *host, const char *cc, const char *dir, const char *name) {
    size_t len = strlen(name);
    const char *s_name = DF(d, "%.*s.s", (int)(len - 2), name);
    const char *argv[16];
    size_t n = 0;
    argv[n++] = cc;
    for (size_t i = 0; CC_FLAGS[i]; ++i) argv[n++] = CC_FLAGS[i];
    argv[n++] = name;
    argv[n++] = "-o";
    argv[n++] = s_name;
    argv[n] = NULL;
    char *errors = NULL;
    int code = host->run_in(argv, dir, &errors);
    if (code != 0) {
        const char *text = errors ? errors : "";
        while (*text == ' ' || *text == '\n' || *text == '\t' || *text == '\r') ++text;
        size_t keep = strlen(text);
        while (keep && strchr(" \n\t\r", text[keep - 1])) --keep;
        if (keep > 500) keep = 500;
        const char *message = DF(d, "cc -S failed on the generated C: %.*s", (int)keep, text);
        free(errors);
        bk_fail(d->fail, 1, message, "report this: the C target's code should always compile");
    }
    free(errors);
    char *text = host->read_file(DF(d, "%s/%s", dir, s_name), NULL);
    if (!text) bk_fail(d->fail, 1, DF(d, "cc -S wrote no %s", s_name), "report this: the C target's code should always compile");
    const char *kept = md_format(d->A, "%s", text);
    free(text);
    return kept;
}

static void write(Dyn *d, const MdFiles *out) {
    const MdHost *host = out->host;
    char *found = bk_find_tool(host, C_COMPILERS, NULL);
    if (!found)
        bk_fail(d->fail, 1, "the Assembly target needs a C compiler (cc, gcc or clang) to write the assembly",
                "install one, or build with `--target c`");
    const char *cc = md_format(d->A, "%s", found);
    free(found);
    const char *project = DF(d, "%s.c", d->m->name);
    const char *names[3] = {project, "mdc.h", "mdc.c"};
    const char *texts[3] = {c_module(d), bk_runtime(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.h"),
                            bk_runtime(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc.c")};
    char *made = host->temp_directory();
    if (!made) bk_fail(d->fail, 1, "could not make a scratch folder for the assembly", NULL);
    const char *dir = md_format(d->A, "%s", made);
    free(made);
    /* The scratch files go, whether or not cc succeeds: a failure jumps back through here first. */
    BkFail *outer = d->fail, inner;
    const char *volatile program = NULL, *volatile runtime = NULL;
    volatile bool failed = false;
    if (setjmp(inner.jump) == 0) {
        d->fail = &inner;
        for (size_t i = 0; i < 3; ++i)
            if (!host->write_file(DF(d, "%s/%s", dir, names[i]), texts[i], strlen(texts[i])))
                bk_fail(d->fail, 1, "could not write the C program for the assembly", NULL);
        program = assemble(d, host, cc, dir, project);
        runtime = assemble(d, host, cc, dir, "mdc.c");
    } else {
        failed = true;
    }
    d->fail = outer;
    const char *base = d->m->name;
    const char *leftovers[] = {project, "mdc.h", "mdc.c", DF(d, "%s.s", base), "mdc.s"};
    for (size_t i = 0; i < sizeof leftovers / sizeof *leftovers; ++i) host->remove(DF(d, "%s/%s", dir, leftovers[i]));
    host->remove(dir);
    if (failed) bk_fail(outer, inner.line, inner.message, inner.hint);

    IrStrs flags = {0};
    for (size_t i = 0; CC_FLAGS[i]; ++i) md_vec_push(&flags, CC_FLAGS[i]);
    const char *c = ASM_COMMENT;
    const char *head = DF(d,
                          "%s %s: generated by Algodown from %s, through C (%s %s), for %s %s.\n"
                          "%s Do not edit: change the spec and rebuild. Build: cc %s.s mdc.s -lm -o %s\n",
                          c, base, d->spec, basename_of(cc), cjoin(d, &flags, " "), ASM_MACHINE, ASM_SYSTEM, c, base,
                          base);
    md_vec_free(&flags);
    bk_file(out, DF(d, "%s.s", base), DF(d, "%s%s", head, program));
    bk_file(out, "mdc.s", runtime);
    IrStrs native = {0};
    md_map_each(&d->m->natives, ne) {
        const IrNative *nd = ne->value;
        const IrLineTexts *code = md_map_get(&nd->code, "asm");
        if (!code) continue;
        for (size_t i = 0; i < code->count; ++i) md_vec_push(&native, code->items[i].text);
    }
    if (native.count) bk_file(out, "natives.s", DF(d, "%s Native code from %s\n%s", c, d->spec, cjoin(d, &native, "\n")));
    md_vec_free(&native);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return dyn_emit(m, spec_name, out, c_setup, write);
}

static char *available(const MdHost *host) {
    char *cc = bk_find_tool(host, C_COMPILERS, NULL);
    if (!cc) return bk_strdup("no C toolchain on PATH (it assembles the program)");
    free(cc);
    return NULL;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    bk_cmd_reset();
#if defined(_WIN32)
    const char *exe = bk_keepf("%s.exe", project);
#else
    const char *exe = bk_keep(project);
#endif
    char *cc = bk_find_tool(host, C_COMPILERS, NULL);
    const char *tool = bk_keep(cc ? cc : "cc");
    free(cc);
    const char *const *argv = bk_argv(tool, bk_keepf("%s.s", project), "mdc.s", NULL);
    if (host->is_file(bk_keepf("%s/natives.s", out_dir))) argv = bk_argv_concat(argv, bk_argv("natives.s", NULL));
    argv = bk_argv_concat(argv, extra);
    argv = bk_argv_concat(argv, bk_argv("-lm", "-o", exe, NULL));
    return (MdRunCommands){NULL, argv, bk_argv(bk_keepf("%s/%s", out_dir, exe), NULL), NULL};
}

static const char *const RESERVED_ENTRY[] = {"main", "run", NULL};
static const char *const TAGS[] = {"assembly", "s", NULL};
static const char *const NATIVE_ALSO[] = {"c", NULL};
static const char *const COMPILED_WITH[] = {".s", ".S", ".c", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "asm", "Assembly", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives", "//", TAGS,
        RESERVED_ENTRY, NATIVE_ALSO, COMPILED_WITH, false, emit_module, c_native_sig, NULL, available, commands,
        C_COMPILERS};
    return &backend;
}
