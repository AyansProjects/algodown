/* Memory, text and maps for the native compiler. Allocation failure ends the program with a message: the
 * compiler is a short-lived process, and every caller would otherwise have to unwind by hand. */
#ifndef ALGODOWN_UTIL_H
#define ALGODOWN_UTIL_H

/* GCC on 64-bit Windows: keep longjmp from unwinding the stack, which can crash an optimized program. Nothing here
 * needs unwinding. This must come before <setjmp.h>. */
#if defined(__MINGW32__) && !defined(__USE_MINGW_SETJMP_NON_SEH)
#define __USE_MINGW_SETJMP_NON_SEH
#endif

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#if defined(__GNUC__) || defined(__clang__)
#define MD_PRINTF(index, first) __attribute__((__format__(__printf__, index, first)))
#define MD_NORETURN __attribute__((noreturn))
#define MD_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define MD_PRINTF(index, first)
#define MD_NORETURN __declspec(noreturn)
#define MD_NOINLINE __declspec(noinline)
#else
#define MD_PRINTF(index, first)
#define MD_NORETURN
#define MD_NOINLINE
#endif

MD_NORETURN void md_out_of_memory(void);
void *md_xmalloc(size_t size);
void *md_xcalloc(size_t count, size_t size);
void *md_xrealloc(void *items, size_t size);

/* Grows an array to hold at least `needed` items of `width` bytes. */
void *md_grow(void *items, size_t needed, size_t *capacity, size_t width);

#define MD_VEC(T) struct { T *items; size_t count, capacity; }
/* `value` may report an error and leave by longjmp, so the item counts only once it is there. `value` must not push
 * to the same vector. */
#define md_vec_push(vec, value) \
    ((void)((vec)->items = md_grow((vec)->items, (vec)->count + 1, &(vec)->capacity, sizeof *(vec)->items), \
            (vec)->items[(vec)->count] = (value), ++(vec)->count))
#define md_vec_free(vec) (free((vec)->items), (vec)->items = NULL, (vec)->count = (vec)->capacity = 0)
#define md_vec_last(vec) ((vec)->items[(vec)->count - 1])

/* A bump allocator for things that live as long as the compilation. */
typedef struct MdArenaBlock MdArenaBlock;
typedef struct {
    MdArenaBlock *head;
} MdArena;

void *md_alloc(MdArena *arena, size_t size);
char *md_strdup(MdArena *arena, const char *text);
char *md_strndup(MdArena *arena, const char *text, size_t length);
char *md_format(MdArena *arena, const char *format, ...) MD_PRINTF(2, 3);

/* The exact value in hexadecimal, as in 0x1.8p+0. C libraries write "%a" differently, and generated code must be the
 * same on every system. */
typedef struct { char text[40]; } MdHexFloat; /* "-0x1.fffffffffffffp+1023" needs 25; room for any int */
MdHexFloat md_hex_float(double value);
void md_arena_free(MdArena *arena);

/* A growable text buffer, always NUL-terminated. */
typedef struct {
    char *data;
    size_t length, capacity;
} MdBuf;

void md_buf_reserve(MdBuf *buf, size_t extra);
void md_buf_put(MdBuf *buf, const char *text);
void md_buf_putn(MdBuf *buf, const char *text, size_t length);
void md_buf_putc(MdBuf *buf, char ch);
void md_buf_printf(MdBuf *buf, const char *format, ...) MD_PRINTF(2, 3);
void md_buf_vprintf(MdBuf *buf, const char *format, va_list args);
void md_buf_clear(MdBuf *buf);
void md_buf_free(MdBuf *buf);
/* The buffer's text, copied into the arena. */
char *md_buf_take(MdBuf *buf, MdArena *arena);
/* The buffer's text, which then belongs to the caller; the buffer is empty again. */
char *md_buf_detach(MdBuf *buf);

/* Insertion-ordered map from text to a pointer, like a Python dict. Removed entries keep their slot (with
 * `removed` set) so iteration order stays stable; md_map_set on a removed key appends it again. */
typedef struct {
    const char *key;
    void *value;
    bool removed;
} MdMapEntry;

typedef struct {
    MdMapEntry *entries;
    size_t count, capacity, live;
    size_t *slots;      /* open addressing: entry index + 1, 0 for empty */
    size_t slot_count;
} MdMap;

void *md_map_get(const MdMap *map, const char *key);
bool md_map_has(const MdMap *map, const char *key);
/* Sets the value; a new key is appended at the end. The key is not copied. */
void md_map_set(MdMap *map, const char *key, void *value);
bool md_map_remove(MdMap *map, const char *key);
void md_map_free(MdMap *map);
/* An empty map has no entries array, and adding even 0 to a null pointer is undefined. */
#define md_map_each(map, entry) \
    for (MdMapEntry *entry = (map)->entries; entry && entry < (map)->entries + (map)->count; ++entry) \
        if (!entry->removed)

/* Text helpers. */
bool md_starts_with(const char *text, const char *prefix);
bool md_ends_with(const char *text, const char *suffix);
bool md_equal(const char *left, const char *right);
bool md_iequal(const char *left, const char *right);
bool md_istarts_with(const char *text, const char *prefix);
char md_lower(char ch);
bool md_space(char ch);    /* Python's str.isspace() for ASCII */
bool md_digit(char ch);
/* The byte length of the first `chars` code points of UTF-8 `text` (Python's text[:chars]). */
size_t utf8_prefix(const char *text, size_t chars);
bool md_alpha(char ch);
bool md_word(char ch);     /* [A-Za-z0-9_] or any byte of a multi-byte UTF-8 character */
/* Python's str.strip() for ASCII whitespace, into the arena. */
char *md_strip(MdArena *arena, const char *text);
char *md_strip_chars(MdArena *arena, const char *text, const char *chars);
char *md_lowercase(MdArena *arena, const char *text);
/* The number of characters (UTF-8 code points) in the first `size` bytes of `text`, as Python counts them. */
size_t md_chars(const char *text, size_t size);
/* Is text a number as school mathematics writes it (docs/semantics.md, "Numbers from text")? Spaces, tabs and line
 * breaks around it; an optional + or -; the digits 0-9. Unless whole: then optionally a decimal point with digits
 * after it, and standard form as calculators show it (e or E, an optional sign, digits). Range is checked apart. */
bool md_number_text(const char *text, bool whole);
/* Reads a whole file; returns NULL (with errno) if it can't. */
char *md_read_file(const char *path, size_t *length);

#endif
