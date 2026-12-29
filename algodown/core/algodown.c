#include "frontend.h"
#include "driver.h"
#include "host.h"
#include "import_python.h"
#include "source_version.h"
#include "targets.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* The compiler runs once and leaves its memory to the system at exit, which LeakSanitizer (on by default only on
 * Linux) reports as leaks. Sanitized builds check everything else; ASAN_OPTIONS=detect_leaks=1 still asks for it. */
#if !defined(_WIN32)
#if defined(__SANITIZE_ADDRESS__)
#define MD_ADDRESS_SANITIZER 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define MD_ADDRESS_SANITIZER 1
#endif
#endif
#endif
#if defined(MD_ADDRESS_SANITIZER)
const char *__asan_default_options(void);
const char *__asan_default_options(void) { return "detect_leaks=0"; }
#endif

static int usage(FILE *output) {
    fputs("Usage: algodown check [--json|--json=v2] SPEC [--target ID] [--profile exact|fast] [--as-0.2]\n"
          "       algodown test SPEC [--list] [--filter TEXT] [--json] [--target ID ...] [-o DIRECTORY] [--profile exact|fast]\n"
          "       algodown fmt [--check] SPEC\n"
          "       algodown build SPEC [--target TARGET] [-o DIRECTORY] [--profile exact|fast] [--library]\n"
          "       algodown run SPEC [--target TARGET] [-o DIRECTORY] [--profile exact|fast] [-- ARGUMENT ...]\n"
          "       algodown import PYTHON_SOURCE [--from python] [--source-message SYMBOL=POSITION]\n"
          "                     [--catalog LOCALE=FILE] [--bundle] -o DIRECTORY\n"
          "       algodown targets [--require-installed]\n"
          "       algodown --version\n"
          "       algodown --help\n"
          "\n"
          "SPEC is a Markdown file. Its name can have any ending, and .md is the usual one.\n"
          "check --json emits v1. Use --json=v2 for stable diagnostic codes and all v1 fields.\n"
          "build writes target source and creates missing output directories.\n"
          "run invokes the target toolchain for full-language backend specs.\n"
          "For scalar-generator specs, use build with -o, then invoke the target toolchain.\n"
          "targets lists generator packs and their alpha tiers.\n", output);
    return output == stderr ? 2 : 0;
}

static int unavailable(const char *feature, const char *hint) {
    fprintf(stderr, "error: %s is unavailable in the standalone compiler\n  hint: %s\n", feature, hint);
    return 2;
}

static int import_command(int argc, char **argv) {
    if (argc < 3 || !*argv[2] || argv[2][0] == '-') return usage(stderr);
    const char *directory = NULL, *language = NULL;
    MdPythonImportOptions options = {0};
    int status = 2;
    for (int i = 3; i < argc; ++i) {
        if (strcmp(argv[i], "-o") == 0 && !directory && i + 1 < argc) directory = argv[++i];
        else if (strcmp(argv[i], "--from") == 0 && !language && i + 1 < argc) language = argv[++i];
        else if (strcmp(argv[i], "--source-message") == 0 && i + 1 < argc) {
            const char *binding = argv[++i];
            const char *equals = strchr(binding, '=');
            if (!equals || equals == binding || !memchr(binding, '.', (size_t)(equals - binding)) ||
                strspn(binding, "._abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") !=
                    (size_t)(equals - binding) ||
                (strcmp(equals + 1, "1") != 0 && strcmp(equals + 1, "2") != 0)) {
                fputs("error: --source-message expects a qualified import symbol followed by =1 or =2\n", stderr);
                goto done;
            }
            md_vec_push(&options.messages, binding);
        } else if (strcmp(argv[i], "--catalog") == 0 && i + 1 < argc) {
            const char *catalog = argv[++i], *equals = strchr(catalog, '=');
            if (!equals || equals == catalog || !equals[1] ||
                strspn(catalog, "._@-abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") !=
                    (size_t)(equals - catalog)) {
                fputs("error: --catalog expects LOCALE=FILE\n", stderr);
                goto done;
            }
            md_vec_push(&options.catalog_paths, catalog);
        } else if (strcmp(argv[i], "--bundle") == 0 && !options.bundle) {
            options.bundle = true;
        } else if (strcmp(argv[i], "--verify") == 0) {
            status = unavailable("import --verify", "build and run the imported spec, then compare it with the original");
            goto done;
        } else {
            status = usage(stderr);
            goto done;
        }
    }
    if (!directory || !*directory) status = usage(stderr);
    else if (language && strcmp(language, "python") != 0) {
        fprintf(stderr, "error: import supports Python source, got '%s'\n", language);
    } else {
        status = md_import_python(argv[2], directory, &options) ? 0 : 1;
    }
done:
    md_vec_free(&options.catalog_paths);
    md_vec_free(&options.messages);
    return status;
}

static char *join(const char *first, const char *separator, const char *last) {
    size_t a = strlen(first), b = strlen(separator), c = strlen(last);
    if (b > SIZE_MAX - a || c >= SIZE_MAX - a - b) return NULL;
    char *result = malloc(a + b + c + 1);
    if (result) {
        memcpy(result, first, a);
        memcpy(result + a, separator, b);
        memcpy(result + a + b, last, c + 1);
    }
    return result;
}

/* Stage each file next to its destination. Replace the destinations after the generator finishes. */
#define MD_MAX_OUTPUT_FILES 8

typedef struct {
    const char *base;      /* <directory>/<project> */
    const char *spec_path;
    char *paths[MD_MAX_OUTPUT_FILES], *staged[MD_MAX_OUTPUT_FILES];
    size_t count;
    FILE *file;            /* the file being written */
    bool reported;         /* the generator rejected the program */
} Outputs;

static bool write_file(void *context, const char *text, size_t size) {
    Outputs *outputs = context;
    return outputs->file && fwrite(text, 1, size, outputs->file) == size;
}

static bool close_current(Outputs *outputs) {
    if (!outputs->file) return true;
    bool ok = fclose(outputs->file) == 0;
    outputs->file = NULL;
    return ok;
}

static void report_error(void *context, size_t line, const char *message, const char *hint);

static bool open_file(Outputs *outputs, const char *suffix) {
    if (!close_current(outputs) || outputs->count == MD_MAX_OUTPUT_FILES) return false;
    char *path = join(outputs->base, "", suffix);
    if (!path) return false;
    for (size_t i = 0; i < outputs->count; ++i) {
        if (strcmp(outputs->paths[i], path) == 0) {
            free(path);
            return false;
        }
    }
    if (md_host_same_file(outputs->spec_path, path)) {
        report_error(outputs, 0, MD_OVERWRITES_SPEC, MD_OVERWRITES_SPEC_HINT);
        free(path);
        return false;
    }
    char *temporary = join(path, "", ".XXXXXX");
    FILE *file = temporary ? md_host_stage(temporary) : NULL;
    if (!file) {
        fprintf(stderr, "%s: error: %s\n", path, temporary ? strerror(errno) : "out of memory");
        free(path);
        free(temporary);
        return false;
    }
    outputs->paths[outputs->count] = path;
    outputs->staged[outputs->count++] = temporary;
    outputs->file = file;
    return true;
}

static bool safe_suffix(const char *suffix) {
    size_t size = suffix ? strlen(suffix) : 0;
    if (size < 2 || size > 16 || (suffix[0] != '.' && suffix[0] != '_') || strstr(suffix, "..")) return false;
    for (const char *p = suffix; *p; ++p) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
              *p == '.' || *p == '_' || *p == '-')) return false;
    }
    return true;
}

static bool next_file(void *context, const char *suffix) {
    return safe_suffix(suffix) && open_file(context, suffix);
}

static void report_error(void *context, size_t line, const char *message, const char *hint) {
    Outputs *outputs = context;
    if (outputs->reported || !message) return;
    outputs->reported = true;
    if (line) fprintf(stderr, "%s:%zu:1: error: %s\n", outputs->spec_path, line, message);
    else fprintf(stderr, "%s: error: %s\n", outputs->spec_path, message);
    if (hint && *hint) fprintf(stderr, "  hint: %s\n", hint);
}

static bool emit_file(const MdGenerator *generator, MdEmitSource named, const MdProgram *program,
                      const size_t *update_lines, const char *spec_path, const char *directory) {
    if (!md_host_directory(directory)) {
        fprintf(stderr, "%s: error: %s\n", directory, strerror(errno));
        return false;
    }
    char *base = join(directory, "/", program->project);
    if (!base) {
        fputs("error: out of memory\n", stderr);
        return false;
    }
    Outputs outputs = {.base = base, .spec_path = spec_path};
    MdOutput output = {&outputs, write_file, next_file, report_error};
    MdArena arena = {0};
    bool ok = open_file(&outputs, generator->extension) &&
              (named ? named(program, &output, md_source_name(&arena, spec_path), update_lines)
                     : generator->emit(program, &output));
    md_arena_free(&arena);
    if (!close_current(&outputs)) ok = false;
    if (!ok && !outputs.reported) {
        fprintf(stderr, "%s: error: could not write generated source\n",
                outputs.count ? outputs.paths[outputs.count - 1] : base);
    }
    for (size_t i = 0; ok && i < outputs.count; ++i) {
        if (!md_host_replace(outputs.staged[i], outputs.paths[i])) {
            fprintf(stderr, "%s: error: %s\n", outputs.paths[i], strerror(errno));
            ok = false;
        } else {
            printf("wrote %s\n", outputs.paths[i]);
            free(outputs.staged[i]);
            outputs.staged[i] = NULL;
        }
    }
    for (size_t i = 0; i < outputs.count; ++i) {
        if (outputs.staged[i]) md_host_discard(outputs.staged[i]);
        free(outputs.staged[i]);
        free(outputs.paths[i]);
    }
    free(base);
    return ok;
}

static bool safe_extension(const char *extension) {
    if (!extension || extension[0] != '.' || !extension[1]) return false;
    for (const char *p = extension + 1; *p; ++p) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))) return false;
    }
    return true;
}

static char *pack_path(const char *directory, const char *target) {
    char *filename = join("algodown-", target, MD_PACK_SUFFIX);
    char *path = filename ? join(directory, "/", filename) : NULL;
    free(filename);
    return path;
}

static char *first_party_directory(void) {
    char *configured = md_host_environment("ALGODOWN_PACK_DIR");
    if (configured) return configured;
    char *executable_directory = md_host_executable_directory();
    char *packs = executable_directory ? join(executable_directory, "/", "packs") : NULL;
    free(executable_directory);
    return packs;
}

static bool safe_target(const char *target) {
    if (*target < 'a' || *target > 'z') return false;
    for (const char *p = target + 1; *p; ++p) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return false;
    }
    return true;
}

static bool pack_present(const char *directory, const char *target) {
    if (!directory || !*directory) return false;
    char *path = pack_path(directory, target);
    if (!path) return false;
    bool present = md_host_regular_file(path);
    free(path);
    return present;
}

static bool recognizes_target(const char *target) {
    if (md_known_target(target)) return true;
    if (!safe_target(target)) return false;
    char *directory = md_host_environment("ALGODOWN_EXTERNAL_PACK_DIR");
    bool recognized = pack_present(directory, target);
    free(directory);
    return recognized;
}

static void list_external_pack(const char *name, void *data) {
    const char *directory = data;
    const size_t prefix = sizeof("algodown-") - 1, suffix = sizeof(MD_PACK_SUFFIX) - 1;
    size_t length = strlen(name);
    if (length <= prefix + suffix || strncmp(name, "algodown-", prefix) != 0 ||
        strcmp(name + length - suffix, MD_PACK_SUFFIX) != 0) return;
    char *target = join(name + prefix, "", "");
    if (!target) return;
    target[length - suffix - prefix] = '\0';
    if (!md_known_target(target) && safe_target(target) && pack_present(directory, target)) {
        printf("%-12s external pack present\n", target);
    }
    free(target);
}

static int list_targets(bool required) {
    char *directory = first_party_directory();
    size_t installed = 0;
    for (size_t i = 0; i < md_target_count; ++i) {
        const char *id = md_targets[i].id;
        bool present = pack_present(directory, id);
        printf("%-12s pack %s  %s", id, present ? "present" : "missing", md_targets[i].tier);
        if (strcmp(id, "asm") == 0) {
            fputs("  Native assembly generation is experimental and architecture-specific.", stdout);
        } else if (strcmp(id, "glsl") == 0 || strcmp(id, "hlsl") == 0) {
            fputs("  Shader source generation and C host generation only. GPU execution is not verified in this release.", stdout);
        }
        putchar('\n');
        if (present) ++installed;
    }
    free(directory);
    if (!required) {
        char *external = md_host_environment("ALGODOWN_EXTERNAL_PACK_DIR");
        if (external && *external) md_host_list(external, list_external_pack, external);
        free(external);
    }
    if (required && installed != md_target_count) {
        fprintf(stderr, "error: %zu of %zu required generator packages are present\n",
                installed, md_target_count);
        return 1;
    }
    return 0;
}

static bool uses_float(const MdSource *source) {
    for (size_t i = 0; i < source->expression_count; ++i) {
        if (source->expressions[i].type == MD_FLOAT) return true;
    }
    for (size_t i = 0; i < source->variable_count; ++i) {
        if (source->variables[i].type == MD_FLOAT) return true;
    }
    return false;
}

static size_t parallel_sum_line(const MdSource *source) {
    for (size_t i = 0; i < source->statement_count; ++i) {
        if (source->statements[i].kind == MD_PARALLEL_SUM) return source->statements[i].line;
    }
    return 0;
}

static bool build(const MdSource *source, const char *spec_path, const char *target, const char *directory) {
    bool first_party = md_known_target(target);
    const char *variable = first_party ? "ALGODOWN_PACK_DIR" : "ALGODOWN_EXTERNAL_PACK_DIR";
    char *pack_dir = first_party ? first_party_directory() : md_host_environment(variable);
    if (!pack_present(pack_dir, target)) {
        fprintf(stderr, "error: generator '%s' is not installed; set %s to the directory containing algodown-%s%s\n",
                target, variable, target, MD_PACK_SUFFIX);
        free(pack_dir);
        return false;
    }
    char *path = pack_path(pack_dir, target);
    free(pack_dir);
    if (!path) {
        fputs("error: out of memory\n", stderr);
        return false;
    }
    char load_error[320];
    void *handle = md_host_library(path, load_error, sizeof(load_error));
    if (!handle) {
        fprintf(stderr, "%s: error: could not load generator '%s': %s\n", path, target, load_error);
        free(path);
        return false;
    }

    MdLoadGenerator load = md_host_generator(handle);
    const MdGenerator *generator = load ? load() : NULL;
    size_t parallel_line = parallel_sum_line(source);
    bool ok = false;
    if (!generator || generator->abi != ALGODOWN_GENERATOR_ABI || !generator->emit ||
        !generator->target || strcmp(generator->target, target) != 0 || !safe_extension(generator->extension)) {
        fprintf(stderr, "%s: error: incompatible generator '%s' (expected ABI %u)\n",
                path, target, ALGODOWN_GENERATOR_ABI);
    } else if (!generator->supports_parallel_sum && parallel_line) {
        fprintf(stderr, "%s:%zu:1: error: native generator '%s' does not support parallel_range\n",
                spec_path, parallel_line, target);
    } else if (!generator->supports_float && uses_float(source)) {
        fprintf(stderr, "error: native generator '%s' does not yet support float\n", target);
    } else {
        MdProgram program = {.project = source->project, .variables = source->variables,
            .variable_count = source->variable_count,
            .expressions = source->expressions, .expression_count = source->expression_count,
            .statements = source->statements, .statement_count = source->statement_count,
            .constants = source->constants, .main = source->main,
            .functions = source->functions, .function_count = source->function_count,
            .arguments = source->arguments};
        ok = emit_file(generator, md_host_source_emitter(handle), &program, source->update_lines, spec_path, directory);
    }
    md_host_close(handle);
    free(path);
    return ok;
}

/* The scalar frontend reads the spec without reporting anything. */
static bool legacy_accepts(const char *spec_path) {
    FILE *input = md_host_open_text(spec_path);
    if (!input) return false;
    MdSource source = {0};
    MdCheckError error = {0};
    bool ok = md_check_candidate_for(input, &source, &error, recognizes_target);
    fclose(input);
    md_free_source(&source);
    return ok;
}

static const char *const ALIASES[][2] = {
    {"c++", "cpp"}, {"c#", "csharp"}, {"golang", "go"}, {"py", "python"}, {"js", "javascript"},
    {"ts", "typescript"}, {"rs", "rust"}, {"rb", "ruby"}, {"cs", "csharp"}, {"kt", "kotlin"},
    {"sh", "bash"}, {"pl", "perl"}, {"jl", "julia"}, {"ps1", "powershell"}, {"pwsh", "powershell"},
    {"m", "matlab"}, {"octave", "matlab"}, {"gd", "gdscript"}, {"objective-c", "objc"}, {"🔥", "mojo"},
};

static const char *resolve_target(const char *name) {
    char lower[64];
    size_t n = strlen(name);
    if (n >= sizeof lower) return NULL;
    for (size_t i = 0; i <= n; ++i) lower[i] = (name[i] >= 'A' && name[i] <= 'Z') ? (char)(name[i] - 'A' + 'a') : name[i];
    for (size_t i = 0; i < sizeof ALIASES / sizeof *ALIASES; ++i)
        if (strcmp(lower, ALIASES[i][0]) == 0) return ALIASES[i][1];
    for (size_t i = 0; i < md_target_count; ++i)
        if (strcmp(lower, md_targets[i].id) == 0) return md_targets[i].id;
    return recognizes_target(name) ? name : NULL;
}

static char *driver_pack_path(const char *target) {
    bool first_party = md_known_target(target);
    const char *variable = first_party ? "ALGODOWN_PACK_DIR" : "ALGODOWN_EXTERNAL_PACK_DIR";
    char *pack_dir = first_party ? first_party_directory() : md_host_environment(variable);
    if (!pack_present(pack_dir, target)) {
        fprintf(stderr, "error: generator '%s' is not installed; set %s to the directory containing algodown-%s%s\n",
                target, variable, target, MD_PACK_SUFFIX);
        free(pack_dir);
        return NULL;
    }
    char *path = pack_path(pack_dir, target);
    free(pack_dir);
    return path;
}

/* A spec that only the scalar generators might build. When it has mistakes, those are the answer. */
static int scalar_spec(const char *command, const char *path) {
    FILE *input = md_host_open_text(path);
    if (!input) {
        fprintf(stderr, "%s: error: %s\n", path, strerror(errno));
        return 1;
    }
    MdSource source = {0};
    bool ok = md_check(input, path, &source, recognizes_target);
    fclose(input);
    md_free_source(&source);
    if (!ok) return 1;
    fprintf(stderr, "error: %s can't run %s: the scalar generator builds it, because of `## Host Functions` or `parallel_range`\n"
                    "  hint: write the program with `algodown build SPEC --target NAME -o DIRECTORY`, then run it with that language's tools\n",
            command, path);
    return 2;
}

static int test_command(int argc, char **argv, MdDriverRequest *request) {
    if (argc < 3 || argv[2][0] == '-') return usage(stderr);
    request->command = MD_COMMAND_TEST;
    request->spec_path = argv[2];
    bool targets = false;
    for (int i = 3; i < argc; ++i) {
        if (!strcmp(argv[i], "--list")) request->test_list = true;
        else if (!strcmp(argv[i], "--json")) request->test_json = true;
        else if (!strcmp(argv[i], "--filter") && !request->filter && i + 1 < argc && *argv[i + 1])
            request->filter = argv[++i];
        else if (strcmp(argv[i], "-o") == 0 && !request->directory && i + 1 < argc && *argv[i + 1]) {
            request->directory = argv[++i];
        } else if (strcmp(argv[i], "--target") == 0 && i + 1 < argc && argv[i + 1][0] != '-') {
            targets = true;
            while (i + 1 < argc && argv[i + 1][0] != '-') {
                if (!resolve_target(argv[++i])) {
                    fprintf(stderr, "error: unknown target '%s'\n", argv[i]);
                    return 2;
                }
            }
        } else return usage(stderr);
    }
    int status = 0;
    MdReport report = {0};
    request->report = &report;
    if (request->test_json) fputs("{\"version\":1,\"results\":[",stdout);
    for (int i = 3; i < argc || !targets; ++i) {
        if (targets) {
            if (!strcmp(argv[i], "--list") || !strcmp(argv[i], "--json")) continue;
            if (!strcmp(argv[i], "--filter") || !strcmp(argv[i], "-o")) { ++i; continue; }
            if (strcmp(argv[i], "--target") == 0) continue;
            request->target = argv[i];
        }
        int code = md_driver(request);
        if (code == MD_DRIVER_LEGACY) code = scalar_spec("algodown test", request->spec_path);
        if (code == MD_DRIVER_NO_BACKEND)
            code = unavailable("algodown test", "test needs an executable full-language spec and backend");
        if (code) status = code;
        if (!targets) break;
    }
    md_report_end(&report, request->test_json, status);
    return status;
}

static int main_utf8(int argc, char **argv) {
    if (argc < 2) return usage(stderr);
    const char *command = argv[1];
    if (argc == 2 && strcmp(command, "--help") == 0) return usage(stdout);
    if (strcmp(command, "--version") == 0) {
        if (argc != 2) return usage(stderr);
        puts("algodown " MD_COMPILER_VERSION);
        return 0;
    }
    if (strcmp(command, "targets") == 0) {
        if (argc == 2) return list_targets(false);
        if (argc == 3 && strcmp(argv[2], "--require-installed") == 0) return list_targets(true);
        return usage(stderr);
    }
    if (strcmp(command, "import") == 0) {
        return import_command(argc, argv);
    }
    if (strcmp(command, "lang") == 0) {
        return unavailable("algodown lang", "use algodown targets to list generator packs");
    }
    const char *directory = NULL, *target = NULL;
    const char *const *program_args = NULL;
    size_t program_arg_count = 0;
    MdDriverRequest request = {0};
    request.legacy_accepts = legacy_accepts;
    request.resolve_target = resolve_target;
    request.pack_path = driver_pack_path;
    /* Remove this common option before parsing command-specific arguments. Never consume a
     * program argument after --, or a filename supplied to -o. */
    if (strcmp(command, "check") == 0 || strcmp(command, "test") == 0 ||
        strcmp(command, "build") == 0 || strcmp(command, "run") == 0) {
        int next = 2;
        bool options = true;
        for (int i = 2; i < argc; ++i) {
            if (strcmp(argv[i], "--") == 0) options = false;
            if (options && strcmp(argv[i], "--profile") == 0) {
                if (request.profile || ++i == argc) return usage(stderr);
                request.profile = argv[i];
                if (strcmp(argv[i], "exact") != 0 && strcmp(argv[i], "fast") != 0) {
                    fprintf(stderr, "error: unknown profile '%s' (choose exact or fast)\n", argv[i]);
                    return 2;
                }
            } else {
                argv[next++] = argv[i];
                if (options && strcmp(argv[i], "-o") == 0 && i + 1 < argc) argv[next++] = argv[++i];
            }
        }
        argc = next;
        argv[argc] = NULL;
    }
    if (strcmp(command, "test") == 0) return test_command(argc, argv, &request);
    MdCommand which;
    const char *path = argv[2];
    if (strcmp(command, "check") == 0 || strcmp(command, "fmt") == 0) {
        bool format = command[0] == 'f';
        const char *flag = format ? "--check" : "--json";
        if (!format && argc == 4 && strcmp(argv[3], "--explain") == 0) {
            return unavailable("check --explain", "use algodown check SPEC for validation");
        }
        path = NULL;
        bool seen = false;
        for (int i = 2; i < argc; ++i) {
            if (!format && !request.preview && !strcmp(argv[i], "--as-0.2")) request.preview = true;
            else if (!format && !seen && strcmp(argv[i], "--json=v2") == 0) {
                request.json_version = 2;
                seen = true;
            } else if (!seen && strcmp(argv[i], flag) == 0) {
                if (!format) request.json_version = 1;
                seen = true;
            } else if (!format && !target && strcmp(argv[i], "--target") == 0 && i + 1 < argc) {
                target = resolve_target(argv[++i]);
                if (!target) return usage(stderr);
            } else if (!path && *argv[i] && *argv[i] != '-') path = argv[i];
            else return usage(stderr);
        }
        if (!path) return usage(stderr);
        request.check_format = format && seen;
        which = format ? MD_COMMAND_FMT : MD_COMMAND_CHECK;
    } else if (strcmp(command, "build") == 0 || strcmp(command, "run") == 0) {
        if (argc < 3 || !*path || path[0] == '-') return usage(stderr);
        for (int i = 3; i < argc; ++i) {
            if (strcmp(argv[i], "--") == 0 && command[0] == 'r') {   /* the rest are the program's */
                program_args = (const char *const *)argv + i + 1;
                program_arg_count = (size_t)(argc - i - 1);
                break;
            }
            if (command[0] == 'b' && strcmp(argv[i], "--deploy") == 0 && !request.deploy && i + 1 < argc)
                request.deploy = argv[++i];
            else if (command[0] == 'b' && strcmp(argv[i], "--library") == 0 && !request.library)
                request.library = true;
            else if (strcmp(argv[i], "--target") == 0 && !target && i + 1 < argc) target = argv[++i];
            else if (strcmp(argv[i], "-o") == 0 && !directory && i + 1 < argc) directory = argv[++i];
            else return usage(stderr);
        }
        if ((directory && !*directory) || (request.library && request.deploy)) return usage(stderr);
        if (target && !resolve_target(target)) {
            fprintf(stderr, "error: unknown target '%s'\n", target);
            return 2;
        }
        which = command[0] == 'b' ? MD_COMMAND_BUILD : MD_COMMAND_RUN;
    } else {
        fprintf(stderr, "error: unknown command '%s'\n", command);
        return usage(stderr);
    }

    request.command = which;
    request.spec_path = path;
    request.target = target;
    request.directory = directory;
    request.program_args = program_args;
    request.program_arg_count = program_arg_count;
    int status = md_driver(&request);
    if (status == MD_DRIVER_NO_BACKEND) {
        fprintf(stderr, "error: generator '%s' supports only scalar programs; this spec needs its full backend\n",
                target ? target : "selected");
        return 1;
    }
    if (status != MD_DRIVER_LEGACY) return status;
    if (request.library) {
        fprintf(stderr, "%s:1: error: --library requires a full-language backend\n", path);
        return 1;
    }
    if (which == MD_COMMAND_RUN) {
        return scalar_spec("algodown run", path);
    }
    if (which == MD_COMMAND_BUILD && !directory) return usage(stderr);

    FILE *input = md_host_open_text(path);
    if (!input) {
        MdError e = md_coded_error(MD_DIAG_INPUT, strerror(errno), 1, NULL);
        if (request.json_version) md_json_result(path, &e, request.json_version);
        else fprintf(stderr, "%s: error: %s\n", path, e.message);
        return 1;
    }
    MdSource source = {0};
    MdCheckError captured = {0};
    bool ok = request.json_version ? md_check_candidate_for(input, &source, &captured, recognizes_target)
                           : md_check(input, path, &source, recognizes_target);
    fclose(input);
    if (request.json_version) {
        MdError e = md_coded_error(MD_DIAG_SCALAR, captured.message, captured.line, NULL);
        e.col_start = captured.column;
        md_json_result(path, ok ? NULL : &e, request.json_version);
    }
    if (ok && which == MD_COMMAND_FMT) {
        md_free_source(&source);
        return unavailable("algodown fmt", "formatting needs a full-language spec");
    }
    if (ok && directory) {
        if (target) target = resolve_target(target);
        if (!target) target = source.target;
        if (!target) {
            fputs("error: select an output language using --target or language: in the spec\n", stderr);
            ok = false;
        } else {
            ok = build(&source, argv[2], target, directory);
        }
    }
    if (ok && !directory && !request.json_version) printf("%s: check passed\n", path);
    md_free_source(&source);
    return ok ? 0 : 1;
}

#if defined(_WIN32)
int wmain(int argc, wchar_t **argv) {
    char **arguments = calloc((size_t)argc + 1, sizeof(*arguments));
    if (!arguments) return 1;
    int i = 0;
    while (i < argc && (arguments[i] = md_host_utf8(argv[i])) != NULL) ++i;
    int status;
    if (i == argc) {
        /* Option parsing compacts argv. Keep the original pointers for cleanup. */
        char **view = malloc(((size_t)argc + 1) * sizeof(*view));
        if (view) memcpy(view, arguments, ((size_t)argc + 1) * sizeof(*view));
        status = view ? main_utf8(argc, view) : 1;
        free(view);
    } else {
        fputs("error: could not read command-line argument\n", stderr);
        status = 1;
    }
    for (int j = 0; j < i; ++j) free(arguments[j]);
    free(arguments);
    return status;
}
#else
int main(int argc, char **argv) {
    return main_utf8(argc, argv);
}
#endif
