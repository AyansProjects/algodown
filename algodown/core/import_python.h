#ifndef ALGODOWN_IMPORT_PYTHON_H
#define ALGODOWN_IMPORT_PYTHON_H

#include "pyast.h"

typedef MD_VEC(const char *) MdSourceMessages;
typedef struct {
    const char *locale;
    const unsigned char *bytes;
    uint32_t count, originals, translations;
    bool little_endian;
} MdImportCatalog;
typedef MD_VEC(MdImportCatalog) MdImportCatalogs;
typedef struct {
    MdSourceMessages messages, catalog_paths;
    bool bundle;
} MdPythonImportOptions;

typedef struct {
    MdArena *arena;
    const char *path;
    PyList body;
    PyNodeVec nodes;
    MdMap bindings;
    const MdSourceMessages *messages;
    const MdImportCatalogs *catalogs;
} ModuleSource;

bool md_import_python(const char *input, const char *output, const MdPythonImportOptions *options);
bool md_import_catalog(MdArena *arena, const char *option, MdImportCatalog *catalog);
const PyNode *md_catalog_message(MdArena *arena, const MdImportCatalog *catalog,
                                 const PyNode *context, const PyNode *message);
const char *md_catalog_plural_rule(MdArena *arena, const MdImportCatalog *catalog);
const char *md_catalog_plural_message(MdArena *arena, const MdImportCatalog *catalog,
                                      const char *singular, const char *plural, size_t index, const char *fallback);
void md_python_catalog_test(MdBuf *out, const MdImportCatalog *catalog, const char *key);
void md_python_put_text(MdBuf *out, const PyNode *node);
bool md_python_nonfinite_messages(const PyNode *result, const char *input, const MdMap *bindings,
                                  const PyNode **messages);
const char *md_python_nonfinite_function(const ModuleSource *source, const PyNode *function);
const char *md_python_from_symbol(const ModuleSource *source, const char *local);
const PyNode *md_python_readonly_table(const ModuleSource *source, const char *name);
const char *md_python_separator_code(const ModuleSource *source, const char *prefix, bool require_imports);
typedef enum {
    MD_PY_NUMBER_NONE, MD_PY_NUMBER_LOCALIZED, MD_PY_NUMBER_FRACTION, MD_PY_NUMBER_SCIENTIFIC,
    MD_PY_NUMBER_FORMAT, MD_PY_NUMBER_SIZE, MD_PY_TIME, MD_PY_LIST, MD_PY_LOCALE
} MdPythonNumberStyle;
const char *md_python_format_adapter(const ModuleSource *source, const PyNode *function,
                                    MdPythonNumberStyle *style, const char **reason);
const char *md_python_time_support(const ModuleSource *source);

typedef const PyNode *(*MdMessageLiteral)(const void *context, const PyNode *call, const MdImportCatalog *catalog);

typedef struct {
    const char *code, *signature;
    bool source_messages;
    bool numeric;
} MdIntegerAdapter;

MdIntegerAdapter md_python_integer_adapter(MdArena *arena, const PyNode *function, const MdMap *bindings,
                                          MdMessageLiteral message, const void *context, const MdImportCatalogs *catalogs);

#endif
