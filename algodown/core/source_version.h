/* Shared by the full and scalar frontends. Unversioned documents retain the 0.1 grammar. */
#ifndef ALGODOWN_SOURCE_VERSION_H
#define ALGODOWN_SOURCE_VERSION_H
#include <stdbool.h>
#include <string.h>
/* The release that `algodown --version` prints. algodown/sbom.spdx.json names the same one. */
#define MD_COMPILER_VERSION "0.1.0-alpha.1"
/* The versions of the language that a document can name. */
#define MD_SOURCE_VERSION "0.1"
#define MD_SOURCE_HIERARCHICAL "0.2"
#define MD_VERSION_ERROR "unsupported algodown version (expected 0.1 or 0.2)"
static inline bool md_supported_version(const char *v) {
    return !strcmp(v, MD_SOURCE_VERSION) || !strcmp(v, MD_SOURCE_HIERARCHICAL);
}
#define MD_VERSION_REPEATED "duplicate algodown version"
/* The names from before the project was called Algodown. A document that uses one gets an error that gives the new one. */
#define MD_OLD_NAME "mdcode"
#define MD_OLD_VERSION_KEY "`" MD_OLD_NAME ":` is the old name of the version setting"
#define MD_OLD_VERSION_HINT "write algodown: " MD_SOURCE_VERSION
#define MD_OLD_FENCE "```" MD_OLD_NAME " is the old tag of code blocks"
#define MD_OLD_FENCE_HINT "write ```algodown"
/* The front matter key that declares the version. */
static inline bool md_version_key(const char *key) {
    return strcmp(key, "algodown") == 0;
}
#endif
