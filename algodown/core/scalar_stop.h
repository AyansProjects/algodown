/* For scalar generators whose language prints its own report when a program stops, such as a stack trace. */
#ifndef ALGODOWN_SCALAR_STOP_H
#define ALGODOWN_SCALAR_STOP_H

#include "generator.h"

/* The program can stop with an error: division by zero, a bad argument or fail(...). */
static bool md_can_stop(const MdProgram *program) {
    for (size_t i = 0; i < program->expression_count; ++i) {
        switch (program->expressions[i].kind) {
        case MD_FLOOR_DIVIDE: case MD_MODULO: case MD_DIVIDE: case MD_POWER: case MD_ROUND_INT: case MD_ROUND_TO:
        case MD_FAILURE: return true;
        default: break;
        }
    }
    for (size_t i = 0; i < program->statement_count; ++i)
        if (program->statements[i].kind == MD_RANGE) return true;
    return false;
}

#endif
