#if defined(__APPLE__) && defined(__clang__)
#if __has_feature(address_sanitizer)
#define _DARWIN_C_SOURCE 1
#define ALGODOWN_KEEP_IMAGES 1
#endif
#endif
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "host.h"
#include "util.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

#if defined(_WIN32)
static wchar_t *wide(const char *text) {
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!length) {
        errno = EILSEQ;
        return NULL;
    }
    wchar_t *result = malloc((size_t)length * sizeof(*result));
    if (result && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, result, length)) {
        free(result);
        errno = EILSEQ;
        return NULL;
    }
    return result;
}

char *md_host_utf8(const wchar_t *text) {
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, NULL, 0, NULL, NULL);
    if (!length) {
        errno = EILSEQ;
        return NULL;
    }
    char *result = malloc((size_t)length);
    if (result && !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, result, length, NULL, NULL)) {
        free(result);
        errno = EILSEQ;
        return NULL;
    }
    return result;
}

static void windows_error(DWORD error) {
    switch (error) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: errno = ENOENT; break;
    case ERROR_FILE_EXISTS: case ERROR_ALREADY_EXISTS: errno = EEXIST; break;
    case ERROR_ACCESS_DENIED: case ERROR_SHARING_VIOLATION: errno = EACCES; break;
    case ERROR_DISK_FULL: errno = ENOSPC; break;
    default: errno = EIO; break;
    }
}
#endif

char *md_host_environment(const char *name) {
#if defined(_WIN32)
    wchar_t *key = wide(name);
    if (!key) return NULL;
    const wchar_t *value = _wgetenv(key);
    free(key);
    return value ? md_host_utf8(value) : NULL;
#else
    const char *value = getenv(name);
    if (!value) return NULL;
    size_t size = strlen(value) + 1;
    char *copy = malloc(size);
    if (copy) memcpy(copy, value, size);
    return copy;
#endif
}

#if defined(_WIN32)
static char *resolved_path(const char *path);

/* The program's own file when a link started it, as WinGet's do, without the \\?\ that Windows puts before the
 * path. Takes path, and returns it when Windows can't follow it. */
static char *followed_program(char *path) {
    char *file = path ? resolved_path(path) : NULL;
    if (!file) return path;
    free(path);
    if (strncmp(file, "\\\\?\\UNC\\", 8) == 0) {
        memmove(file + 2, file + 8, strlen(file + 8) + 1);
    } else if (strncmp(file, "\\\\?\\", 4) == 0) {
        memmove(file, file + 4, strlen(file + 4) + 1);
    }
    return file;
}
#endif

char *md_host_executable_directory(void) {
    char *path = NULL;
#if defined(_WIN32)
    DWORD capacity = MAX_PATH;
    for (;;) {
        wchar_t *buffer = malloc((size_t)capacity * sizeof(*buffer));
        if (!buffer) return NULL;
        DWORD length = GetModuleFileNameW(NULL, buffer, capacity);
        if (length && length < capacity) path = md_host_utf8(buffer);
        free(buffer);
        if (length < capacity || capacity >= 32768) break;
        capacity = capacity > 16384 ? 32768 : capacity * 2;
    }
    path = followed_program(path);
#elif defined(__APPLE__)
    uint32_t capacity = 0;
    _NSGetExecutablePath(NULL, &capacity);
    if (!capacity) return NULL;
    char *buffer = malloc(capacity);
    if (!buffer) return NULL;
    if (_NSGetExecutablePath(buffer, &capacity) == 0) path = realpath(buffer, NULL);
    free(buffer);
#elif defined(__linux__)
    for (size_t capacity = 256; capacity < SIZE_MAX / 2; capacity *= 2) {
        char *buffer = malloc(capacity);
        if (!buffer) return NULL;
        ssize_t length = readlink("/proc/self/exe", buffer, capacity);
        if (length >= 0 && (size_t)length < capacity) {
            buffer[length] = '\0';
            path = buffer;
            break;
        }
        free(buffer);
        if (length < 0) return NULL;
    }
#endif
    if (!path) return NULL;
#if defined(_WIN32)
    char *separator = strrchr(path, '\\');
#else
    char *separator = strrchr(path, '/');
#endif
    if (!separator) {
        free(path);
        return NULL;
    }
    *separator = '\0';
    return path;
}

FILE *md_host_open_input(const char *path) {
#if defined(_WIN32)
    wchar_t *file = wide(path);
    if (!file) return NULL;
    FILE *result = _wfopen(file, L"rb");
    free(file);
    return result;
#else
    return fopen(path, "rb");
#endif
}

FILE *md_host_open_text(const char *path) {
    FILE *file = md_host_open_input(path);
    if (!file) return NULL;
    int first = fgetc(file);
    if (first != 0xEF) {
        if (first != EOF) ungetc(first, file);
        return file;
    }
    if (fgetc(file) != 0xBB || fgetc(file) != 0xBF) rewind(file);
    return file;
}

static bool ensure_directory(const char *path, bool allow_existing) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) return false;
    bool ok = _wmkdir(name) == 0;
    if (!ok && allow_existing && errno == EEXIST) {
        DWORD attributes = GetFileAttributesW(name);
        if (attributes == INVALID_FILE_ATTRIBUTES) windows_error(GetLastError());
        else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) errno = ENOTDIR;
        else ok = true;
    }
    int error = errno;
    free(name);
    errno = error;
    return ok;
#else
    if (mkdir(path, 0777) == 0) return true;
    if (!allow_existing || errno != EEXIST) return false;
    struct stat status;
    if (stat(path, &status) != 0) return false;
    if (S_ISDIR(status.st_mode)) return true;
    errno = ENOTDIR;
    return false;
#endif
}

static bool path_separator(char c) {
#if defined(_WIN32)
    if (c == '\\') return true;
#endif
    return c == '/';
}

static char *first_path_component(char *path) {
#if defined(_WIN32)
    if (path[0] && path[1] == ':') {
        path += 2;
    } else if (path_separator(path[0]) && path_separator(path[1])) {
        /* Skip the server and share in a UNC root. */
        for (int i = 0; i < 2; ++i) {
            while (path_separator(*path)) ++path;
            while (*path && !path_separator(*path)) ++path;
        }
    }
#endif
    while (path_separator(*path)) ++path;
    return path;
}

static bool make_directories(const char *path, bool allow_existing) {
    if (ensure_directory(path, allow_existing)) return true;
    if (errno != ENOENT) return false;

    size_t size = strlen(path) + 1;
    char *prefix = malloc(size);
    if (!prefix) {
        errno = ENOMEM;
        return false;
    }
    memcpy(prefix, path, size);
    char *start = first_path_component(prefix);
    bool ok = true;
    for (char *p = start; *p; ++p) {
        if (!path_separator(*p) || p == start || path_separator(p[-1])) continue;
        const char *next = p + 1;
        while (path_separator(*next)) ++next;
        if (!*next) break;
        char separator = *p;
        *p = '\0';
        ok = ensure_directory(prefix, true);
        *p = separator;
        if (!ok) break;
    }
    int error = errno;
    free(prefix);
    if (ok) return ensure_directory(path, allow_existing);
    errno = error;
    return false;
}

bool md_host_directory(const char *path) {
    return make_directories(path, true);
}

bool md_host_new_directory(const char *path) {
    return make_directories(path, false);
}

MdPathKind md_host_path_kind(const char *path) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) return MD_PATH_ERROR;
    DWORD attributes = GetFileAttributesW(name);
    DWORD error = GetLastError();
    free(name);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        windows_error(error);
        return MD_PATH_ERROR;
    }
    if (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) return MD_PATH_OTHER;
    return attributes & FILE_ATTRIBUTE_DIRECTORY ? MD_PATH_DIRECTORY : MD_PATH_FILE;
#else
    struct stat status;
    if (lstat(path, &status) != 0) return MD_PATH_ERROR;
    if (S_ISDIR(status.st_mode)) return MD_PATH_DIRECTORY;
    return S_ISREG(status.st_mode) ? MD_PATH_FILE : MD_PATH_OTHER;
#endif
}

bool md_host_regular_file(const char *path) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) return false;
    struct _stat64 status;
    bool regular = _wstat64(name, &status) == 0 && (status.st_mode & _S_IFMT) == _S_IFREG;
    free(name);
    return regular;
#else
    struct stat status;
    return stat(path, &status) == 0 && S_ISREG(status.st_mode);
#endif
}

FILE *md_host_stage(char *path_template) {
#if defined(_WIN32)
    wchar_t *path = wide(path_template);
    if (!path) return NULL;
    int result = _wmktemp_s(path, wcslen(path) + 1);
    if (result) {
        free(path);
        errno = result;
        return NULL;
    }
    char *name = md_host_utf8(path);
    if (!name) {
        free(path);
        return NULL;
    }
    int fd = _wopen(path, _O_BINARY | _O_RDWR | _O_CREAT | _O_EXCL, _S_IREAD | _S_IWRITE);
    free(path);
    if (fd < 0) {
        free(name);
        return NULL;
    }
    /* _wmktemp_s changes only the six trailing ASCII characters. */
    memcpy(path_template, name, strlen(name) + 1);
    free(name);
    FILE *file = _fdopen(fd, "w+b");
    if (!file) {
        int error = errno;
        _close(fd);
        md_host_discard(path_template);
        errno = error;
    }
    return file;
#else
    int fd = mkstemp(path_template);
    if (fd < 0) return NULL;
    FILE *file = fdopen(fd, "w+b");
    if (!file) {
        int error = errno;
        close(fd);
        md_host_discard(path_template);
        errno = error;
    }
    return file;
#endif
}

bool md_host_replace(const char *source, const char *destination) {
#if defined(_WIN32)
    wchar_t *from = wide(source);
    if (!from) return false;
    wchar_t *to = wide(destination);
    if (!to) {
        free(from);
        return false;
    }
    bool moved = MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    DWORD error = GetLastError();
    free(from);
    free(to);
    if (!moved) windows_error(error);
    return moved;
#else
    return rename(source, destination) == 0;
#endif
}

void md_host_discard(const char *path) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (name) {
        _wunlink(name);
        free(name);
    }
#else
    unlink(path);
#endif
}

bool md_host_list(const char *directory, void (*visit)(const char *name, void *data), void *data) {
#if defined(_WIN32)
    wchar_t *path = wide(directory);
    if (!path) return false;
    size_t length = wcslen(path);
    static const wchar_t suffix[] = L"\\*";
    wchar_t *pattern = realloc(path, (length + sizeof(suffix) / sizeof(*suffix)) * sizeof(*pattern));
    if (!pattern) {
        free(path);
        errno = ENOMEM;
        return false;
    }
    memcpy(pattern + length, suffix, sizeof(suffix));
    WIN32_FIND_DATAW entry;
    HANDLE iterator = FindFirstFileW(pattern, &entry);
    DWORD error = GetLastError();
    free(pattern);
    if (iterator == INVALID_HANDLE_VALUE) {
        if (error == ERROR_FILE_NOT_FOUND) return true;
        windows_error(error);
        return false;
    }
    bool ok = true;
    do {
        char *name = md_host_utf8(entry.cFileName);
        if (!name) {
            ok = false;
            break;
        }
        visit(name, data);
        free(name);
    } while (FindNextFileW(iterator, &entry));
    error = GetLastError();
    FindClose(iterator);
    if (!ok) {
        errno = EILSEQ;
        return false;
    }
    if (error != ERROR_NO_MORE_FILES) {
        windows_error(error);
        return false;
    }
#else
    struct dirent **entries;
    int count = scandir(directory, &entries, NULL, alphasort);
    if (count < 0) return false;
    for (int i = 0; i < count; ++i) {
        visit(entries[i]->d_name, data);
        free(entries[i]);
    }
    free(entries);
#endif
    return true;
}

void *md_host_library(const char *path, char *error, size_t capacity) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) {
        snprintf(error, capacity, "%s", strerror(errno));
        return NULL;
    }
    HMODULE library = LoadLibraryW(name);
    DWORD code = GetLastError();
    free(name);
    if (!library) snprintf(error, capacity, "Windows loader error %lu", (unsigned long)code);
    return library;
#else
    int flags = RTLD_NOW | RTLD_LOCAL;
#ifdef ALGODOWN_KEEP_IMAGES
    /* Darwin ASan can leave global redzones mapped in shadow memory after
     * dlclose. Keep instrumented images mapped so the next pack cannot reuse
     * those addresses. We still balance every dlopen with a dlclose. */
    flags |= RTLD_NODELETE;
#endif
    void *library = dlopen(path, flags);
    if (!library) snprintf(error, capacity, "%s", dlerror());
    return library;
#endif
}

MdLoadGenerator md_host_generator(void *library) {
#if defined(_WIN32)
    FARPROC entry = GetProcAddress(library, ALGODOWN_GENERATOR_ENTRY);
#else
    void *entry = dlsym(library, ALGODOWN_GENERATOR_ENTRY);
#endif
    MdLoadGenerator function = NULL;
    _Static_assert(sizeof(entry) == sizeof(function), "unsupported dynamic loader ABI");
    if (entry) memcpy(&function, &entry, sizeof(function));
    return function;
}

MdEmitSource md_host_source_emitter(void *library) {
#if defined(_WIN32)
    FARPROC entry = GetProcAddress(library, ALGODOWN_SOURCE_ENTRY);
#else
    void *entry = dlsym(library, ALGODOWN_SOURCE_ENTRY);
#endif
    MdEmitSource function = NULL;
    _Static_assert(sizeof(entry) == sizeof(function), "unsupported dynamic loader ABI");
    if (entry) memcpy(&function, &entry, sizeof(function));
    return function;
}

MdEmitLibrary md_host_library_emitter(void *library) {
#if defined(_WIN32)
    FARPROC entry = GetProcAddress(library, ALGODOWN_LIBRARY_ENTRY);
#else
    void *entry = dlsym(library, ALGODOWN_LIBRARY_ENTRY);
#endif
    MdEmitLibrary function = NULL;
    _Static_assert(sizeof(entry) == sizeof(function), "unsupported dynamic loader ABI");
    if (entry) memcpy(&function, &entry, sizeof(function));
    return function;
}

MdLoadBackend md_host_backend(void *library) {
#if defined(_WIN32)
    FARPROC entry = GetProcAddress(library, ALGODOWN_BACKEND_ENTRY);
#else
    void *entry = dlsym(library, ALGODOWN_BACKEND_ENTRY);
#endif
    MdLoadBackend function = NULL;
    _Static_assert(sizeof(entry) == sizeof(function), "unsupported dynamic loader ABI");
    if (entry) memcpy(&function, &entry, sizeof(function));
    return function;
}

static char *concat3(const char *a, const char *b, const char *c) {
    size_t x = strlen(a), y = strlen(b), z = strlen(c);
    char *out = malloc(x + y + z + 1);
    if (!out) return NULL;
    memcpy(out, a, x);
    memcpy(out + x, b, y);
    memcpy(out + x + y, c, z + 1);
    return out;
}

#if defined(_WIN32)
/* A PATH entry Windows can start: a regular file, or an App Execution Alias (the zero-byte reparse points in
 * WindowsApps that the Microsoft Store and winget install for python, python3 and others). _wstat64 cannot
 * follow an alias, but CreateProcessW starts one, so any existing non-directory counts, as it does for where. */
static bool program_file(const char *path) {
    wchar_t *name = wide(path);
    if (!name) return false;
    DWORD attributes = GetFileAttributesW(name);
    free(name);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}
#endif

char *md_host_find_program(const char *name) {
    if (!name || !*name) return NULL;
#if defined(_WIN32)
    if (strchr(name, '/') || strchr(name, '\\')) return md_host_regular_file(name) ? concat3(name, "", "") : NULL;
    char *path = md_host_environment("PATH");
    if (!path) return NULL;
    static const char *const extensions[] = {".exe", ".cmd", ".bat", ""};
    char *result = NULL;
    for (char *dir = path; !result && dir && *dir;) {
        char *end = strchr(dir, ';');
        if (end) *end = '\0';
        for (size_t i = 0; !result && i < sizeof extensions / sizeof *extensions; ++i) {
            char *file = concat3(name, extensions[i], "");
            char *candidate = file ? concat3(dir, "\\", file) : NULL;
            free(file);
            if (candidate && program_file(candidate)) result = candidate;
            else free(candidate);
        }
        dir = end ? end + 1 : NULL;
    }
    free(path);
    return result;
#else
    if (strchr(name, '/')) return access(name, X_OK) == 0 ? concat3(name, "", "") : NULL;
    char *path = md_host_environment("PATH");
    if (!path) return NULL;
    char *result = NULL;
    for (char *dir = path; !result && dir;) {
        char *end = strchr(dir, ':');
        if (end) *end = '\0';
        char *candidate = concat3(*dir ? dir : ".", "/", name);
        if (candidate && access(candidate, X_OK) == 0 && md_host_regular_file(candidate)) result = candidate;
        else free(candidate);
        dir = end ? end + 1 : NULL;
    }
    free(path);
    return result;
#endif
}

char *md_host_absolute(const char *path) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) return NULL;
    wchar_t *full = _wfullpath(NULL, name, 0);
    free(name);
    if (!full) return NULL;
    char *out = md_host_utf8(full);
    free(full);
    return out;
#else
    if (path[0] == '/') return concat3(path, "", "");
    char *cwd = getcwd(NULL, 0);
    if (!cwd) return NULL;
    char *out = concat3(cwd, "/", path);
    free(cwd);
    return out;
#endif
}

/* The path of an existing file or folder with every link followed (malloc), or NULL. */
static char *resolved_path(const char *path) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) return NULL;
    /* Backup semantics let it open a folder. No access rights are needed to ask for the name. */
    HANDLE file = CreateFileW(name, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(name);
    if (file == INVALID_HANDLE_VALUE) {
        windows_error(GetLastError());
        return NULL;
    }
    char *out = NULL;
    DWORD capacity = GetFinalPathNameByHandleW(file, NULL, 0, FILE_NAME_NORMALIZED);
    wchar_t *full = capacity ? malloc(((size_t)capacity + 1) * sizeof(*full)) : NULL;
    if (full) {
        DWORD length = GetFinalPathNameByHandleW(file, full, capacity + 1, FILE_NAME_NORMALIZED);
        if (length && length <= capacity) out = md_host_utf8(full);
    }
    free(full);
    CloseHandle(file);
    return out;
#else
    return realpath(path, NULL);
#endif
}

bool md_host_same_file(const char *a, const char *b) {
#if defined(_WIN32)
    char *first = resolved_path(a), *second = first ? resolved_path(b) : NULL;
    bool same = second && strcmp(first, second) == 0;
    free(first);
    free(second);
    return same;
#else
    struct stat first, second;
    return stat(a, &first) == 0 && stat(b, &second) == 0 && first.st_dev == second.st_dev && first.st_ino == second.st_ino;
#endif
}

char *md_host_resolve_inside(const char *directory, const char *name, bool *outside) {
    *outside = false;
    /* The separator matters for a root: "" and "C:" stand for "/" and "C:/". */
    char *folder = concat3(directory, "/", ""), *path = concat3(directory, "/", name);
    char *root = folder ? resolved_path(folder) : NULL;
    char *file = root && path ? resolved_path(path) : NULL;
    free(folder);
    free(path);
    if (file) {
        size_t n = strlen(root);
        while (n && path_separator(root[n - 1])) --n;
        *outside = strncmp(file, root, n) != 0 || (file[n] && !path_separator(file[n]));
    }
    free(root);
    if (*outside) {
        free(file);
        return NULL;
    }
    return file;
}

#if defined(_WIN32)
/* One argument as CommandLineToArgvW reads it back. Only plain ASCII goes unquoted: the java launcher expands an
 * unquoted * or ? as a file pattern, after its conversion to the ANSI code page has turned any character outside
 * that page into ?. */
static void quote_argument(wchar_t **buffer, size_t *length, size_t *capacity, const wchar_t *arg) {
    size_t need = *length + wcslen(arg) * 2 + 4;
    if (need > *capacity) {
        *capacity = need * 2;
        *buffer = realloc(*buffer, *capacity * sizeof(**buffer));
    }
    wchar_t *out = *buffer + *length;
    bool plain = *arg != 0;
    for (const wchar_t *p = arg; plain && *p; ++p) plain = *p < 0x80 && !wcschr(L" \t\n\v\"*?", *p);
    if (plain) {
        size_t n = wcslen(arg);
        memcpy(out, arg, n * sizeof(*out));
        *length += n;
        return;
    }
    size_t k = 0;
    out[k++] = L'"';
    for (const wchar_t *p = arg;; ++p) {
        size_t slashes = 0;
        while (*p == L'\\') {
            ++p;
            ++slashes;
        }
        if (!*p) {
            for (size_t i = 0; i < slashes * 2; ++i) out[k++] = L'\\';
            break;
        }
        if (*p == L'"') {
            for (size_t i = 0; i < slashes * 2 + 1; ++i) out[k++] = L'\\';
        } else {
            for (size_t i = 0; i < slashes; ++i) out[k++] = L'\\';
        }
        out[k++] = *p;
    }
    out[k++] = L'"';
    *length += k;
}
#endif

/* md_host_run, with stdout and stderr sent to `out` and `err` where they are not NULL */
static int run_process(const char *const *argv, const char *directory, const char *const *env, FILE *out, FILE *err) {
    fflush(stdout);
    fflush(stderr);
#if defined(_WIN32)
    for (size_t i = 0; env && env[i]; ++i) {
        const char *eq = strchr(env[i], '=');
        if (!eq) continue;
        char *name = malloc((size_t)(eq - env[i]) + 1);
        if (!name) return -1;
        memcpy(name, env[i], (size_t)(eq - env[i]));
        name[eq - env[i]] = '\0';
        wchar_t *key = wide(name), *value = wide(eq + 1);
        if (key && value) SetEnvironmentVariableW(key, value);
        free(name);
        free(key);
        free(value);
    }
    char *program = md_host_find_program(argv[0]);
    wchar_t *buffer = NULL;
    size_t length = 0, capacity = 0;
    for (size_t i = 0; argv[i]; ++i) {
        wchar_t *arg = wide(i == 0 && program ? program : argv[i]);
        if (!arg) {
            free(buffer);
            free(program);
            return -1;
        }
        if (i) {
            if (length + 2 > capacity) {
                capacity = (length + 2) * 2;
                buffer = realloc(buffer, capacity * sizeof(*buffer));
            }
            buffer[length++] = L' ';
        }
        quote_argument(&buffer, &length, &capacity, arg);
        free(arg);
    }
    if (length + 1 > capacity) buffer = realloc(buffer, (length + 1) * sizeof(*buffer));
    buffer[length] = L'\0';
    wchar_t *cwd = directory ? wide(directory) : NULL;
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    if (out || err) {
        HANDLE out_handle = out ? (HANDLE)_get_osfhandle(_fileno(out)) : GetStdHandle(STD_OUTPUT_HANDLE);
        HANDLE err_handle = err ? (HANDLE)_get_osfhandle(_fileno(err)) : GetStdHandle(STD_ERROR_HANDLE);
        if (out) SetHandleInformation(out_handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        if (err) SetHandleInformation(err_handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = out_handle;
        startup.hStdError = err_handle;
    }
    bool started = CreateProcessW(NULL, buffer, NULL, NULL, TRUE, 0, NULL, cwd, &startup, &process) != 0;
    free(buffer);
    free(cwd);
    free(program);
    if (!started) {
        windows_error(GetLastError());
        return -1;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    /* A program stopped by an exception ends with its status, such as 0xC000013A after Ctrl+C or 0xC00000FD for a
     * stack overflow: as an int that is negative, which callers read as "could not start". Other statuses past
     * INT_MAX are negative exit codes the program chose, such as -1 or the .NET host's 0x8000809B. */
    if (code > INT_MAX) {
        if (code == 0xC000013AUL) return 130;   /* Ctrl+C: 128 + SIGINT, as a POSIX shell reports it */
        bool exception = (code & 0xF0000000UL) == 0xC0000000UL || (code >= 0x80000001UL && code <= 0x800000FFUL);
        if (exception) fprintf(stderr, "error: %s stopped with exception 0x%08lX\n", argv[0], (unsigned long)code);
        else fprintf(stderr, "error: %s exited with status %lld (0x%08lX)\n", argv[0],
                     -(long long)(0xFFFFFFFFUL - code) - 1, (unsigned long)code);
        return 1;
    }
    return (int)code;
#else
    pid_t child = fork();
    if (child < 0) return -1;
    if (child == 0) {
        if (directory && chdir(directory) != 0) _exit(127);
        if (out) dup2(fileno(out), 1);
        if (err) dup2(fileno(err), 2);
        for (size_t i = 0; env && env[i]; ++i) putenv((char *)env[i]);
        execvp(argv[0], (char *const *)argv);
        fprintf(stderr, "error: could not run %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
#endif
}

int md_host_run(const char *const *argv, const char *directory, const char *const *env) {
    return run_process(argv, directory, env, NULL, NULL);
}

#if defined(_WIN32)
static BOOL WINAPI let_the_program_stop(DWORD event) {
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;   /* the program gets the event too and ends */
}
#endif

int md_host_run_program(const char *const *argv, const char *directory, const char *const *env, FILE *out, FILE *err) {
#if defined(_WIN32)
    UINT input = GetConsoleCP(), output = GetConsoleOutputCP();   /* 0 without a console */
    bool console = input && output;
    if (console) {
        SetConsoleCtrlHandler(let_the_program_stop, TRUE);
        SetConsoleCP(CP_UTF8);
        SetConsoleOutputCP(CP_UTF8);
    }
    int code = run_process(argv, directory, env, out, err);
    if (console) {
        SetConsoleCP(input);
        SetConsoleOutputCP(output);
        SetConsoleCtrlHandler(let_the_program_stop, FALSE);
    }
    return code;
#else
    return run_process(argv, directory, env, out, err);
#endif
}

int md_host_run_to(const char *const *argv, const char *directory, const char *const *env, FILE *out, FILE *err) {
    return run_process(argv, directory, env, out, err);
}

char *md_host_capture(const char *const *argv) {
    fflush(stdout);
    fflush(stderr);
    MdBuf out = {0};
#if defined(_WIN32)
    SECURITY_ATTRIBUTES inherit = {sizeof inherit, NULL, TRUE};
    HANDLE read_end, write_end;
    if (!CreatePipe(&read_end, &write_end, &inherit, 0)) return NULL;
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    HANDLE null_device = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, NULL);
    char *program = md_host_find_program(argv[0]);
    wchar_t *buffer = NULL;
    size_t length = 0, capacity = 0;
    for (size_t i = 0; argv[i]; ++i) {
        wchar_t *arg = wide(i == 0 && program ? program : argv[i]);
        if (!arg) break;
        if (i) {
            if (length + 2 > capacity) {
                capacity = (length + 2) * 2;
                buffer = realloc(buffer, capacity * sizeof(*buffer));
            }
            buffer[length++] = L' ';
        }
        quote_argument(&buffer, &length, &capacity, arg);
        free(arg);
    }
    free(program);
    if (!buffer) {
        CloseHandle(read_end);
        CloseHandle(write_end);
        if (null_device != INVALID_HANDLE_VALUE) CloseHandle(null_device);
        return NULL;
    }
    if (length + 1 > capacity) buffer = realloc(buffer, (length + 1) * sizeof(*buffer));
    buffer[length] = L'\0';
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = write_end;
    startup.hStdError = null_device;
    bool started = CreateProcessW(NULL, buffer, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &startup, &process) != 0;
    free(buffer);
    CloseHandle(write_end);
    if (null_device != INVALID_HANDLE_VALUE) CloseHandle(null_device);
    if (!started) {
        CloseHandle(read_end);
        return NULL;
    }
    char chunk[4096];
    DWORD got;
    while (ReadFile(read_end, chunk, sizeof chunk, &got, NULL) && got) md_buf_putn(&out, chunk, got);
    CloseHandle(read_end);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    if (code != 0) {
        md_buf_free(&out);
        return NULL;
    }
#else
    int pipe_ends[2];
    if (pipe(pipe_ends) != 0) return NULL;
    pid_t child = fork();
    if (child < 0) {
        close(pipe_ends[0]);
        close(pipe_ends[1]);
        return NULL;
    }
    if (child == 0) {
        dup2(pipe_ends[1], 1);
        close(pipe_ends[0]);
        close(pipe_ends[1]);
        int null_fd = open("/dev/null", O_WRONLY);
        if (null_fd >= 0) dup2(null_fd, 2);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(pipe_ends[1]);
    char chunk[4096];
    ssize_t got;
    while ((got = read(pipe_ends[0], chunk, sizeof chunk)) != 0) {
        if (got < 0) {
            if (errno == EINTR) continue;
            break;
        }
        md_buf_putn(&out, chunk, (size_t)got);
    }
    close(pipe_ends[0]);
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            md_buf_free(&out);
            return NULL;
        }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        md_buf_free(&out);
        return NULL;
    }
#endif
    if (!out.data) md_buf_put(&out, "");
    return md_buf_detach(&out);
}

void md_host_close(void *library) {
#if defined(_WIN32)
    FreeLibrary(library);
#else
    dlclose(library);
#endif
}

/* ------------------------------------------------------------------------------------------------ scratch work
 * What a backend may do while it generates (MdHost): a pack that writes its program through another tool (the
 * Assembly pack runs `cc -S` on the C pack's program) works in a scratch folder of its own. */

static char *read_all(FILE *file, size_t *size) {
    MdBuf buf = {0};
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof chunk, file)) > 0) md_buf_putn(&buf, chunk, got);
    if (size) *size = buf.length;
    md_buf_putc(&buf, '\0');
    return md_buf_detach(&buf);
}

char *md_host_temp_directory(void) {
#if defined(_WIN32)
    wchar_t base[MAX_PATH + 1];
    DWORD length = GetTempPathW(MAX_PATH + 1, base);
    if (!length || length > MAX_PATH) return NULL;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        wchar_t path[MAX_PATH + 40];
        swprintf(path, sizeof path / sizeof *path, L"%lsalgodown-%lu-%lu-%u", base, (unsigned long)GetCurrentProcessId(),
                 (unsigned long)GetTickCount(), attempt);
        if (CreateDirectoryW(path, NULL)) return md_host_utf8(path);
        if (GetLastError() != ERROR_ALREADY_EXISTS) return NULL;
    }
    return NULL;
#else
    const char *base = getenv("TMPDIR");
    if (!base || !*base) base = "/tmp";
    size_t length = strlen(base);
    while (length > 1 && base[length - 1] == '/') --length;
    static unsigned made;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        MdBuf name = {0};
        md_buf_printf(&name, "%.*s/algodown-%ld-%u", (int)length, base, (long)getpid(), made++);
        char *path = md_buf_detach(&name);
        if (!path) return NULL;
        if (mkdir(path, 0700) == 0) return path;
        int error = errno;
        free(path);
        if (error != EEXIST) return NULL;
    }
    return NULL;
#endif
}

bool md_host_write_file(const char *path, const char *text, size_t size) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) return false;
    FILE *file = _wfopen(name, L"wb");
    free(name);
#else
    FILE *file = fopen(path, "wb");
#endif
    if (!file) return false;
    bool ok = fwrite(text, 1, size, file) == size;
    if (fclose(file) != 0) ok = false;
    return ok;
}

char *md_host_read_file(const char *path, size_t *size) {
    FILE *file = md_host_open_input(path);
    if (!file) return NULL;
    char *text = read_all(file, size);
    fclose(file);
    return text;
}

void md_host_remove(const char *path) {
#if defined(_WIN32)
    wchar_t *name = wide(path);
    if (!name) return;
    DWORD attributes = GetFileAttributesW(name);
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)) RemoveDirectoryW(name);
    else DeleteFileW(name);
    free(name);
#else
    remove(path);
#endif
}

int md_host_run_in(const char *const *argv, const char *directory, char **errors) {
    FILE *out = tmpfile(), *err = tmpfile();
    int code = run_process(argv, directory, NULL, out, err);
    if (errors) {
        *errors = NULL;
        if (err) {
            fflush(err);
            rewind(err);
            *errors = read_all(err, NULL);
        }
    }
    if (out) fclose(out);
    if (err) fclose(err);
    return code;
}
