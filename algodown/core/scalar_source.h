/* Include after the scalar pack's Emitter and put(). Keep the filename local to
 * one invocation, including recursive block emission, without extending MdProgram. */
#ifndef ALGODOWN_SCALAR_SOURCE_H
#define ALGODOWN_SCALAR_SOURCE_H

#include <stdio.h>

typedef struct {
    MdProgram program;
    const char *spec;
    const size_t *update_lines;
} SourceProgram;

static bool emit_program(const MdProgram *program, const MdOutput *destination);

ALGODOWN_GENERATOR_EXPORT bool algodown_emit_source_v1(const MdProgram *program, const MdOutput *destination,
                                                  const char *spec, const size_t *update_lines) {
    SourceProgram source = {*program, spec, update_lines};
    return emit_program(&source.program, destination);
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    return algodown_emit_source_v1(program, destination, "spec.md", NULL);
}

static void source_ref(Emitter *out, const MdProgram *program, size_t line) {
    /* Both entry points pass the initial member of a SourceProgram. */
    const SourceProgram *source = (const SourceProgram *)program;
    put(out, line ? MD_SOURCE_COMMENT " " : MD_SOURCE_COMMENT " Source: ");
    put(out, source->spec);
    if (line) {
        char number[32];
        snprintf(number, sizeof number, ":%zu", line);
        put(out, number);
    }
    put(out, "\n");
}

#endif
