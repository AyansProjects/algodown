/* Placement and extra output files. This interface performs no deployment. */
#ifndef ALGODOWN_DEPLOY_H
#define ALGODOWN_DEPLOY_H
#include "check.h"
#include "generator.h"

typedef struct {
    const char *target;
    unsigned files;
    size_t line;
} MdPlacement;

MdPlacement md_placement(MdArena *a, const MdSpec *spec, const IrModule *module, const char *target,
                         const char *deploy, MdErrors *errors);
bool md_deployment_files(MdArena *a, MdPlacement place, const IrModule *m, const IrStrs *paths,
                         const IrStrs *texts, const MdFiles *out);
#endif
