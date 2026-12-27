#ifndef ALGODOWN_NATIVE_TARGETS_H
#define ALGODOWN_NATIVE_TARGETS_H

#include <stdbool.h>
#include <string.h>

/* Target names are recognized even on a compiler-only installation. */
static const struct {
    const char *id;
    const char *tier;
} md_targets[] = {
    {"c", "Tier 1"}, {"go", "Tier 1"}, {"java", "Tier 1"}, {"javascript", "Tier 1"},
    {"matlab", "Tier 1"}, {"python", "Tier 1"}, {"rust", "Tier 1"}, {"typescript", "Tier 1"},
    {"bash", "Tier 2"}, {"cpp", "Tier 2"}, {"csharp", "Tier 2"}, {"dart", "Tier 2"},
    {"gdscript", "Tier 2"}, {"julia", "Tier 2"}, {"kotlin", "Tier 2"}, {"lua", "Tier 2"},
    {"mojo", "Tier 2"}, {"objc", "Tier 2"}, {"perl", "Tier 2"}, {"php", "Tier 2"},
    {"powershell", "Tier 2"}, {"r", "Tier 2"}, {"ruby", "Tier 2"}, {"scala", "Tier 2"},
    {"swift", "Tier 2"}, {"zig", "Tier 2"},
    {"asm", "Experimental"}, {"glsl", "Experimental"}, {"hlsl", "Experimental"}
};
static const size_t md_target_count = sizeof(md_targets) / sizeof(*md_targets);

static inline bool md_known_target(const char *target) {
    for (size_t i = 0; i < md_target_count; ++i) {
        if (strcmp(target, md_targets[i].id) == 0) return true;
    }
    return false;
}

#endif
