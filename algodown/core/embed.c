/* Turn a runtime source file into a C string array without a scripting runtime. */
#include <stdio.h>

static int name_char(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
}

int main(int argc, char **argv) {
    if (argc != 3 || !name_char(argv[1][0])) {
        fputs("Usage: embed ARRAY_NAME RUNTIME_SOURCE\n", stderr);
        return 2;
    }
    for (const char *name = argv[1] + 1; *name; ++name) {
        if (!name_char(*name) && (*name < '0' || *name > '9')) {
            fputs("Invalid array name\n", stderr);
            return 2;
        }
    }
    FILE *source = fopen(argv[2], "rb");
    if (!source) {
        perror(argv[2]);
        return 1;
    }
    printf("static const char %s[] = {\n", argv[1]);
    unsigned column = 0;
    int byte;
    while ((byte = fgetc(source)) != EOF) {
        /* An octal character escape preserves the byte with either signedness of char. */
        printf("'\\%03o',", (unsigned)byte);
        if (++column == 8) {
            putchar('\n');
            column = 0;
        }
    }
    puts("0\n};");
    int failed = ferror(source);
    if (fclose(source) != 0) failed = 1;
    if (fflush(stdout) != 0) failed = 1;
    return failed ? 1 : 0;
}
