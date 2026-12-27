/* Shared by the full and scalar frontends. An unversioned document uses this same grammar. */
#ifndef MDCODE_SOURCE_VERSION_H
#define MDCODE_SOURCE_VERSION_H
#include <stdbool.h>
#include <string.h>
#define MD_SOURCE_VERSION "0.1"
#define MD_VERSION_ERROR "unsupported algodown version (expected " MD_SOURCE_VERSION ")"
#define MD_VERSION_REPEATED "duplicate algodown version"
/* The front matter key that declares the version. `mdcode` is its older name and means the same. */
static inline bool md_version_key(const char *key) {
    return strcmp(key, "algodown") == 0 || strcmp(key, "mdcode") == 0;
}
#endif
