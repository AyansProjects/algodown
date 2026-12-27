/* "runs on" and --deploy. The compiler only prepares local files. */
#include "deploy.h"

#include <string.h>

enum { DOCKER = 1, KUBE = 2, MAKE = 4, ESP = 8, WEB = 16 };

typedef struct {
    const char *name, *target;
    unsigned files;
} Platform;

static const Platform platforms[] = {
    {"any", "python", 0}, {"desktop", "python", 0}, {"server", "go", 0},
    {"container", "go", DOCKER}, {"kubernetes", "go", DOCKER | KUBE},
    {"raspberry-pi", "c", MAKE}, {"esp32", "c", ESP}, {"browser", "javascript", WEB}
};

typedef struct {
    const char *target, *builder, *image, *build, *entry;
} Image;

/* Each %s expands to the checked project identifier. The executable is
 * always /app/program for compiled targets. No shell is used at startup. */
#define BIN "\"./program\""
#define DEBIAN "debian:bookworm-slim"
static const Image images[] = {
    {"go", "golang:1.24-bookworm", DEBIAN, "CGO_ENABLED=0 go build -o program .", BIN},
    {"c", "gcc:14-bookworm", DEBIAN, "cc -std=c11 -O1 -fwrapv -ffp-contract=off -static %s.c mdc.c -lm -o program", BIN},
    {"cpp", "gcc:14-bookworm", DEBIAN, "c++ -std=c++20 -O1 -ffp-contract=off -static %s.cpp -o program", BIN},
    {"rust", "rust:1-slim-bookworm", DEBIAN, "rustc --edition 2021 -O main.rs -o program", BIN},
    {"swift", "swift:6.1-bookworm", "swift:6.1-bookworm-slim", "swiftc -O main.swift mdc.swift -o program", BIN},
    {"java", "eclipse-temurin:21-jdk", "eclipse-temurin:21-jre",
        "mkdir program && javac -d program *.java", "\"java\", \"-cp\", \"program\", \"Main\""},
    {"csharp", "mcr.microsoft.com/dotnet/sdk:9.0", "mcr.microsoft.com/dotnet/runtime:9.0",
        "dotnet publish -c Release -o program", "\"dotnet\", \"program/%s.dll\""},
    {"python", NULL, "python:3.12-slim-bookworm", NULL, "\"python\", \"-B\", \"%s.py\""},
    {"javascript", NULL, "node:24-bookworm-slim", NULL, "\"node\", \"%s.js\""},
    {"typescript", NULL, "node:24-bookworm-slim", NULL, "\"node\", \"%s.ts\""},
    {"ruby", NULL, "ruby:3.3-slim-bookworm", NULL, "\"ruby\", \"%s.rb\""},
    {"php", NULL, "php:8.3-cli", NULL, "\"php\", \"%s.php\""},
    {"perl", NULL, "perl:5.40-slim-bookworm", NULL, "\"perl\", \"%s.pl\""},
    {"bash", NULL, DEBIAN, NULL, "\"bash\", \"%s.sh\""},
    {"lua", NULL, DEBIAN, NULL, "\"lua5.4\", \"%s.lua\""},
    {"julia", NULL, "julia:1.11-bookworm", NULL, "\"julia\", \"--compiled-modules=no\", \"%s.jl\""},
    {"r", NULL, "r-base:4.4.2", NULL, "\"Rscript\", \"%s.R\""},
    {"dart", NULL, "dart:3", NULL, "\"dart\", \"main.dart\""},
    {"powershell", NULL, "mcr.microsoft.com/powershell:7.5-ubuntu-24.04", NULL,
        "\"pwsh\", \"-NoProfile\", \"-File\", \"%s.ps1\""}
};

static const Image *image_for(const char *target) {
    for (size_t i = 0; i < sizeof images / sizeof *images; ++i)
        if (md_equal(images[i].target, target)) return &images[i];
    return NULL;
}

static const Platform *platform(MdArena *a, const char *raw) {
    char *s = md_lowercase(a, raw);
    for (char *p = s; *p; ++p) if (*p == ' ' || *p == '_') *p = '-';
    const char *name = s;
    if (md_equal(s, "docker")) name = "container";
    if (md_equal(s, "k8s")) name = "kubernetes";
    if (md_equal(s, "web") || md_equal(s, "web-browser")) name = "browser";
    if (md_equal(s, "raspberrypi") || md_equal(s, "pi") || md_equal(s, "rpi")) name = "raspberry-pi";
    if (md_equal(s, "esp-32") || md_equal(s, "esp-idf")) name = "esp32";
    for (size_t i = 0; i < sizeof platforms / sizeof *platforms; ++i)
        if (md_equal(platforms[i].name, name)) return &platforms[i];
    return NULL;
}

MdPlacement md_placement(MdArena *a, const MdSpec *spec, const IrModule *m, const char *target,
                         const char *deploy, MdErrors *errors) {
    const char *key = md_map_has(&spec->meta, "runs on") ? "runs on" : "runs_on";
    const char *raw = md_map_get(&spec->meta, key);
    size_t line = raw ? (size_t)(uintptr_t)md_map_get(&spec->meta_lines, key) : 1;
    MdPlacement result = {target, 0, line};
    if (!raw && !deploy) return result;
    const Platform *p = platform(a, raw ? raw : "any");
    if (!p) {
        const char *names[] = {"any", "desktop", "server", "container", "kubernetes", "raspberry-pi", "esp32", "browser"};
        const char *hint = md_did_you_mean(a, raw, names, sizeof names / sizeof *names);
        md_errors_add(errors, md_error(md_format(a, "unknown platform `%s`", raw), line,
                                       hint ? hint : "choose desktop, server, container, kubernetes, raspberry-pi, esp32 or browser"));
        return result;
    }
    unsigned files = p->files;
    for (const char *s = deploy; s;) {
        const char *comma = strchr(s, ',');
        const char *kind = md_strip(a, comma ? md_strndup(a, s, (size_t)(comma - s)) : s);
        if (md_equal(kind, "docker")) files |= DOCKER;
        else if (md_equal(kind, "kubernetes")) files |= DOCKER | KUBE;
        else if (md_equal(kind, "makefile")) files |= MAKE;
        else if (md_equal(kind, "browser")) files |= WEB;
        else if (md_equal(kind, "esp-idf")) files |= ESP;
        else md_errors_add(errors, md_error(md_format(a, "unknown --deploy `%s`", kind), line,
                                            "use docker, kubernetes, makefile, browser or esp-idf"));
        s = comma ? comma + 1 : NULL;
    }
    if (!target) target = m->data ? "python" : p->target;
    result.target = target;
    result.files = files;
    size_t language = (size_t)(uintptr_t)md_map_get(&spec->meta_lines, "language");
    const char *need = NULL;
    if ((files & ESP) && !md_equal(target, "c")) need = "use language: c for ESP-IDF";
    if ((files & WEB) && !md_equal(target, "javascript")) need = "use language: javascript for a browser";
    if ((files & MAKE) && !md_equal(target, "c") && !md_equal(target, "cpp") && !md_equal(target, "rust") &&
        !md_equal(target, "go") && !md_equal(target, "python")) need = "use c, cpp, rust, go or python for a Makefile";
    if ((files & DOCKER) && !image_for(target)) need = "select a Linux container target such as go, c or python";
    if (need) md_errors_add(errors, md_error(md_format(a, "`%s` doesn't run on %s with these files", target, p->name),
                                             language ? language : line, need));
    if (files && m->natives.count)
        md_errors_add(errors, md_error("deployment files for Native sections are not supported", line, NULL));
    if (files && !m->data && !m->has_main)
        md_errors_add(errors, md_error("deployment needs a Main section", line, NULL));
    if ((files & DOCKER) && m->data && m->data->next)
        md_errors_add(errors, md_error("a data container needs one dataset", line, NULL));
    return result;
}

static bool put(const MdFiles *out, const char *path, const char *text) {
    return out->file(out->context, path, text, strlen(text));
}

static const char *expand(MdArena *a, const char *pattern, const char *name) {
    const char *at = strstr(pattern, "%s");
    return at ? md_format(a, "%s%s%s", md_strndup(a, pattern, (size_t)(at - pattern)), name, at + 2) : pattern;
}

static const char *dockerfile(MdArena *a, const Image *image, const IrModule *m) {
    MdBuf b = {0};
    if (image->builder) {
        const char *cmd = expand(a, image->build, m->name);
        const char *opt = strstr(cmd, "-O1");
        if (opt && m->fast) cmd = md_format(a, "%s-O3%s", md_strndup(a, cmd, (size_t)(opt - cmd)), opt + 3);
        md_buf_printf(&b, "FROM %s AS build\nWORKDIR /app\nCOPY . .\nRUN %s\n\n", image->builder, cmd);
    }
    md_buf_printf(&b, "FROM %s\nWORKDIR /app\n", image->image);
    if (md_equal(image->target, "bash") || md_equal(image->target, "lua"))
        md_buf_printf(&b, "RUN apt-get update && apt-get install -y --no-install-recommends %s\n",
                      md_equal(image->target, "lua") ? "lua5.4" : "mawk");
    md_buf_put(&b, image->builder ? "COPY --from=build /app/program /app/program\n" : "COPY . .\n");
    md_buf_printf(&b, "USER 10001:10001\nENTRYPOINT [%s%s]\n", expand(a, image->entry, m->name),
                  m->data ? ", \"--engine\", \"sqlite\", \"--spec-path\", \"/data/spec.md\"" : "");
    return md_buf_take(&b, a);
}

static const char *job(MdArena *a, const IrModule *m) {
    char *label = md_strdup(a, m->name);
    for (char *p = label; *p; ++p) if (*p == '_') *p = '-';
    if (strlen(label) > 40) label[40] = '\0';
    const char *name = md_format(a, "md-%s-job", label);
    const char *input = m->data ? md_format(a,
        "        volumeMounts:\n        - name: readings\n          mountPath: /data\n          readOnly: true\n"
        "      volumes:\n      - name: readings\n        configMap:\n          name: %s-inputs\n", name) : "";
    return md_format(a,
        "# Build the image with docker build -t %s:latest .\n"
        "apiVersion: batch/v1\nkind: Job\nmetadata:\n  name: %s\nspec:\n  backoffLimit: 0\n"
        "  template:\n    spec:\n      restartPolicy: Never\n      containers:\n      - name: program\n"
        "        image: %s:latest\n        imagePullPolicy: IfNotPresent\n"
        "        securityContext:\n          runAsUser: 10001\n          runAsNonRoot: true\n"
        "          readOnlyRootFilesystem: true\n          allowPrivilegeEscalation: false\n"
        "          capabilities:\n            drop: [\"ALL\"]\n"
        "        resources:\n          requests:\n            cpu: 100m\n            memory: 128Mi\n"
        "          limits:\n            cpu: \"1\"\n            memory: 512Mi\n%s", name, name, name, input);
}

static const char *makefile(MdArena *a, const IrModule *m, const char *target) {
    const char *name = m->name;
    if (md_equal(target, "python")) return md_format(a,
        "PYTHON ?= python3\n.PHONY: all run\nall:\n\t$(PYTHON) -m py_compile %s.py\nrun:\n\t$(PYTHON) %s.py%s\n",
        name, name, m->data ? " --engine sqlite" : "");
    const char *recipe;
    const char *opt = m->fast ? "-O3" : "-O1";
    if (md_equal(target, "c")) recipe = md_format(a,
        "CC ?= cc\n%s: %s.c mdc.c mdc.h\n\t$(CC) $(CFLAGS) -std=c11 %s -fwrapv -ffp-contract=off %s.c mdc.c -lm -o $@\n",
        name, name, opt, name);
    else if (md_equal(target, "cpp")) recipe = md_format(a,
        "CXX ?= c++\n%s: %s.cpp mdc.hpp\n\t$(CXX) $(CXXFLAGS) -std=c++20 %s -ffp-contract=off %s.cpp -o $@\n",
        name, name, opt, name);
    else if (md_equal(target, "rust")) recipe = md_format(a,
        "%s: main.rs mdc.rs\n\trustc --edition 2021 -O main.rs -o $@\n", name);
    else recipe = md_format(a, "%s: main.go mdc.go go.mod\n\tgo build -o $@ .\n", name);
    return md_format(a, "%s\n.PHONY: run\nrun: %s\n\t./%s\n", recipe, name, name);
}

static const char *page(MdArena *a, const char *name) {
    return md_format(a,
        "<!doctype html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">\n"
        "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
        "<title>%s</title>\n<style>body{margin:8vh auto;padding:0 6vw;max-width:52rem;"
        "font:1rem system-ui;color:#162d38;background:#f6faf9}pre{padding:1.5rem;background:white;"
        "border-left:4px solid #148276;white-space:pre-wrap;overflow-wrap:anywhere;line-height:1.6}</style>\n"
        "</head><body><h1>%s</h1><pre id=\"output\" aria-live=\"polite\"></pre>\n"
        "<script>\nconst output = document.getElementById('output');\n"
        "for (const level of ['log', 'error']) {\n"
        "  const original = console[level].bind(console);\n"
        "  console[level] = (...words) => {\n"
        "    output.append(document.createTextNode(words.join(' ') + '\\n'));\n"
        "    original(...words);\n  };\n}\n"
        "addEventListener('error', event => console.error(event.message));\n"
        "</script>\n<script type=\"module\" src=\"./%s.js\"></script>\n</body></html>\n", name, name, name);
}

bool md_deployment_files(MdArena *a, MdPlacement place, const IrModule *m, const IrStrs *paths,
                         const IrStrs *texts, const MdFiles *out) {
    unsigned files = place.files;
    const char *name = m->name, *target = place.target;
    if (files & DOCKER) {
        MdBuf ignore = {0};
        md_buf_put(&ignore, "*\n");
        for (size_t i = 0; i < paths->count; ++i) md_buf_printf(&ignore, "!%s\n", paths->items[i]);
        if (!put(out, ".dockerignore", md_buf_take(&ignore, a)) ||
            !put(out, "Dockerfile", dockerfile(a, image_for(target), m))) return false;
        if ((files & KUBE) && !put(out, "k8s/job.yaml", job(a, m))) return false;
    }
    if ((files & WEB) && !put(out, "index.html", page(a, name))) return false;
    if ((files & MAKE) && !put(out, "Makefile", makefile(a, m, target))) return false;
    if (files & ESP) {
        bool args = false;
        for (size_t i = 0; i < texts->count; ++i)
            if (strstr(texts->items[i], "int main(int argc,")) args = true;
        const char *wrapper = args ?
            "int algodown_main(int, char **);\nvoid app_main(void) {\n    char *argv[] = {\"algodown\", 0};\n"
            "    (void)algodown_main(1, argv);\n}\n" :
            "int algodown_main(void);\nvoid app_main(void) { (void)algodown_main(); }\n";
        if (!put(out, "esp32/CMakeLists.txt", md_format(a, "cmake_minimum_required(VERSION 3.16)\n"
            "include($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(%s)\n", name)) ||
            !put(out, "esp32/main/CMakeLists.txt", md_format(a,
            "idf_component_register(SRCS \"../../%s.c\" \"../../mdc.c\" \"app_main.c\" INCLUDE_DIRS \"../..\")\n"
            "set_source_files_properties(\"../../%s.c\" PROPERTIES COMPILE_FLAGS \"-Dmain=algodown_main\")\n"
            "target_compile_options(${COMPONENT_LIB} PRIVATE -fwrapv -ffp-contract=off %s)\n",
            name, name, m->fast ? "-O3" : "-O1")) ||
            !put(out, "esp32/main/app_main.c", wrapper)) return false;
    }
    return true;
}
