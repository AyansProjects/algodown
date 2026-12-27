/* asm: the program as assembly for the machine that builds this generator: arm64 or x86-64 for macOS (Mach-O),
 * Linux (ELF) and Windows (COFF). Build the output with the C toolchain, which assembles it and links it against
 * the C library: `cc <project>.s -lm -o <project>`, or on Windows, in a Visual Studio developer prompt,
 * `armasm64 <project>.asm <project>.obj && link <project>.obj` on arm64 and
 * `ml64 /c <project>.asm && link <project>.obj` on x64.
 *
 * The code keeps every value in one 64-bit integer register (x0 on arm64, %rax on x86-64): ints, bools (0 or 1),
 * text (a pointer to UTF-8 bytes ending in a zero) and floats (their IEEE-754 bits, moved to a floating-point
 * register only to compute). Each function keeps its variables and intermediate values in stack slots at fixed
 * offsets from the stack pointer, so the stack stays aligned for every call. Functions take their first
 * arguments in the platform's argument registers and the rest on the stack, as C does.
 *
 * The runtime after the program is written by hand for each architecture. It calls the C library for memory,
 * text and number formatting, and writes standard output through its own buffer with write().
 *
 * x86-64 Windows has its own calling convention, so its runtime is written separately and the program's calls
 * follow it: arguments in %rcx, %rdx, %r8 and %r9, and 32 bytes of shadow space below the stack arguments.
 *
 * The output is written as GNU assembly. For Windows it is then translated line by line into the dialect of
 * Microsoft's armasm64 or ml64 (MASM), the assemblers every Visual Studio install has.
 *
 * Test builds can choose the output with ALGODOWN_ASM_ARM64 or ALGODOWN_ASM_X86_64, and ALGODOWN_ASM_MACHO,
 * ALGODOWN_ASM_ELF or ALGODOWN_ASM_COFF. */
#include "../../core/pack.h"

#include <errno.h>

#if defined(ALGODOWN_ASM_X86_64)
#define ASM_ARCH 2
#elif defined(ALGODOWN_ASM_ARM64)
#define ASM_ARCH 1
#elif defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
#define ASM_ARCH 1
#elif defined(__x86_64__) || defined(_M_X64)
#define ASM_ARCH 2
#else
#define ASM_ARCH 0
#endif

#if defined(ALGODOWN_ASM_MACHO)
#define ASM_FORMAT 1
#elif defined(ALGODOWN_ASM_ELF)
#define ASM_FORMAT 2
#elif defined(ALGODOWN_ASM_COFF)
#define ASM_FORMAT 3
#elif defined(__APPLE__)
#define ASM_FORMAT 1
#elif defined(_WIN32)
#define ASM_FORMAT 3
#else
#define ASM_FORMAT 2
#endif

/* ---------------------------------------------------------------- the runtime */

typedef enum {
    P_FLUSH, P_PRINT_CHAR, P_PRINT_TEXT, P_FAILURE, P_ALLOCATE, P_INT_TEXT, P_PRINT_INT, P_BOOL_TEXT,
    P_PRINT_BOOL, P_FORMAT, P_FLOAT_TEXT, P_PRINT_FLOAT, P_ROUND_TO, P_LENGTH, P_CONCAT, P_REPEAT,
    P_FLOOR_DIVIDE, P_MODULO, P_POWER, P_FLOAT_DIVIDE, P_FLOAT_FLOOR, P_FLOAT_MODULO, P_ROUND_INT,
    P_RANGE_STEP, P_UTF8_BYTE, P_UTF8_CHAR, P_NUDGE_DIGIT, P_COUNT
} Piece;

/* Each piece: its arm64 code, its x86-64 code, its data, and the pieces it calls. In the code, `{name}` is a C
 * library function, a line `ADDRESS reg, label` loads an address, and lines TEXT, RODATA and DATA pick sections. */
typedef struct {
    const char *arm64, *x86, *data;
    Piece needs[3];
    size_t need_count;
} PieceText;

/* Encode the code point held in rbx into the buffer in rax. */
#define UTF8_CHAR_X86 \
    "\tmovl\t$1, %ecx\n" \
    "\txorl\t%edx, %edx\n" \
    "\ttestq\t%rbx, %rbx\n" \
    "\tjle\t7f\n" \
    "\tcmpq\t$0x10ffff, %rbx\n" \
    "\tja\t7f\n" \
    "\tcmpq\t$0xd800, %rbx\n" \
    "\tjb\t1f\n" \
    "\tcmpq\t$0xdfff, %rbx\n" \
    "\tjbe\t7f\n" \
    "1:\tcmpq\t$0x80, %rbx\n" \
    "\tjb\t4f\n" \
    "\tmovl\t$2, %ecx\n" \
    "\tmovl\t$0xc0, %edx\n" \
    "\tcmpq\t$0x800, %rbx\n" \
    "\tjb\t4f\n" \
    "\tmovl\t$3, %ecx\n" \
    "\tmovl\t$0xe0, %edx\n" \
    "\tcmpq\t$0x10000, %rbx\n" \
    "\tjb\t4f\n" \
    "\tmovl\t$4, %ecx\n" \
    "\tmovl\t$0xf0, %edx\n" \
    "4:\tmovb\t$0, (%rax,%rcx)\n" \
    "5:\tdecq\t%rcx\n" \
    "\tjz\t6f\n" \
    "\tmovl\t%ebx, %r8d\n" \
    "\tandl\t$63, %r8d\n" \
    "\torl\t$128, %r8d\n" \
    "\tmovb\t%r8b, (%rax,%rcx)\n" \
    "\tshrl\t$6, %ebx\n" \
    "\tjmp\t5b\n" \
    "6:\torl\t%edx, %ebx\n" \
    "\tmovb\t%bl, (%rax)\n" \
    "\tjmp\t8f\n" \
    "7:\tmovb\t$0, (%rax)\n" \
    "8:\n"

static const PieceText PIECES[P_COUNT] = {
    [P_FLUSH] = {
        "// md_flush: write the buffered bytes to standard output\n"
        "md_flush:\n"
        "\tstp\tx29, x30, [sp, #-32]!\n"
        "\tmov\tx29, sp\n"
        "\tstp\tx19, x20, [sp, #16]\n"
        "\tADDRESS\tx19, md_output\n"
        "\tmov\tx20, #0                 // bytes written so far\n"
        "1:\tldr\tx2, [x19]\n"
        "\tsubs\tx2, x2, x20\n"
        "\tb.le\t2f\n"
        "\tmov\tx0, #1\n"
        "\tadd\tx1, x19, #8\n"
        "\tadd\tx1, x1, x20\n"
        "\tbl\t{write}\n"
        "\tsxtw\tx0, w0                 // a count of at most 4096 bytes, or -1\n"
        "\tcmp\tx0, #0\n"
        "\tb.le\t2f                     // standard output is closed: drop the rest\n"
        "\tadd\tx20, x20, x0\n"
        "\tb\t1b\n"
        "2:\tstr\txzr, [x19]\n"
        "\tldp\tx19, x20, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #32\n"
        "\tret\n",
        "# md_flush: write the buffered bytes to standard output\n"
        "md_flush:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tpushq\t%r12\n"
        "\txorl\t%r12d, %r12d             # bytes written so far\n"
        "1:\tleaq\tmd_output(%rip), %rbx\n"
        "\tmovq\t(%rbx), %rdx\n"
        "\tsubq\t%r12, %rdx\n"
        "\tjle\t2f\n"
        "\tmovl\t$1, %edi\n"
        "\tleaq\t8(%rbx,%r12), %rsi\n"
        "\tcall\t{write}\n"
        "\ttestq\t%rax, %rax\n"
        "\tjle\t2f                       # standard output is closed: drop the rest\n"
        "\taddq\t%rax, %r12\n"
        "\tjmp\t1b\n"
        "2:\tleaq\tmd_output(%rip), %rbx\n"
        "\tmovq\t$0, (%rbx)\n"
        "\tpopq\t%r12\n"
        "\tpopq\t%rbx\n"
        "\tpopq\t%rbp\n"
        "\tret\n",
        "DATA\n"
        "\t.p2align\t3\n"
        "md_output:                      // the number of bytes waiting, then the bytes\n"
        "\t.quad\t0\n"
        "\t.space\t4096\n",
        {P_COUNT}, 0},
    [P_PRINT_CHAR] = {
        "// md_print_char(x0 = byte): add a byte to standard output's buffer, writing the buffer out when full\n"
        "md_print_char:\n"
        "\tstp\tx29, x30, [sp, #-32]!\n"
        "\tmov\tx29, sp\n"
        "\tstr\tx0, [sp, #16]\n"
        "\tADDRESS\tx1, md_output\n"
        "\tldr\tx2, [x1]\n"
        "\tcmp\tx2, #1, lsl #12        // 4096: the buffer is full\n"
        "\tb.lo\t1f\n"
        "\tbl\tmd_flush\n"
        "\tADDRESS\tx1, md_output\n"
        "\tmov\tx2, #0\n"
        "1:\tadd\tx3, x1, #8\n"
        "\tldr\tx0, [sp, #16]\n"
        "\tstrb\tw0, [x3, x2]\n"
        "\tadd\tx2, x2, #1\n"
        "\tstr\tx2, [x1]\n"
        "\tldp\tx29, x30, [sp], #32\n"
        "\tret\n",
        "# md_print_char(%rdi = byte): add a byte to standard output's buffer, writing the buffer out when full\n"
        "md_print_char:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$8, %rsp\n"
        "\tmovl\t%edi, %ebx\n"
        "\tmovq\tmd_output(%rip), %rax\n"
        "\tcmpq\t$4096, %rax\n"
        "\tjb\t1f\n"
        "\tcall\tmd_flush\n"
        "\txorl\t%eax, %eax\n"
        "1:\tleaq\tmd_output(%rip), %rcx\n"
        "\tmovb\t%bl, 8(%rcx,%rax)\n"
        "\tincq\t%rax\n"
        "\tmovq\t%rax, (%rcx)\n"
        "\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n",
        NULL, {P_FLUSH}, 1},
    [P_PRINT_TEXT] = {
        "// md_print_text(x0 = text): print text without a newline\n"
        "md_print_text:\n"
        "\tstp\tx29, x30, [sp, #-32]!\n"
        "\tmov\tx29, sp\n"
        "\tstr\tx19, [sp, #16]\n"
        "\tmov\tx19, x0\n"
        "1:\tldrb\tw0, [x19], #1\n"
        "\tcbz\tw0, 2f\n"
        "\tbl\tmd_print_char\n"
        "\tb\t1b\n"
        "2:\tldr\tx19, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #32\n"
        "\tret\n",
        "# md_print_text(%rdi = text): print text without a newline\n"
        "md_print_text:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$8, %rsp\n"
        "\tmovq\t%rdi, %rbx\n"
        "1:\tmovzbl\t(%rbx), %edi\n"
        "\ttestl\t%edi, %edi\n"
        "\tjz\t2f\n"
        "\tcall\tmd_print_char\n"
        "\tincq\t%rbx\n"
        "\tjmp\t1b\n"
        "2:\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n",
        NULL, {P_PRINT_CHAR}, 1},
    [P_FAILURE] = {
        "// md_failure(x0 = message): print what has been printed, then \"error: message\" on standard error, and\n"
        "// exit with status 1\n"
        "md_failure:\n"
        "\tstp\tx29, x30, [sp, #-32]!\n"
        "\tmov\tx29, sp\n"
        "\tstr\tx19, [sp, #16]\n"
        "\tmov\tx19, x0\n"
        "\tbl\tmd_flush\n"
        "\tmov\tx0, #2\n"
        "\tADDRESS\tx1, md_error_prefix\n"
        "\tmov\tx2, #7\n"
        "\tbl\t{write}\n"
        "\tmov\tx0, x19\n"
        "\tbl\t{strlen}\n"
        "\tmov\tx2, x0\n"
        "\tmov\tx0, #2\n"
        "\tmov\tx1, x19\n"
        "\tbl\t{write}\n"
        "\tmov\tx0, #2\n"
        "\tADDRESS\tx1, md_error_end\n"
        "\tmov\tx2, #1\n"
        "\tbl\t{write}\n"
        "\tmov\tx0, #1\n"
        "\tbl\t{exit}\n",
        "# md_failure(%rdi = message): print what has been printed, then \"error: message\" on standard error, and\n"
        "# exit with status 1\n"
        "md_failure:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$8, %rsp\n"
        "\tmovq\t%rdi, %rbx\n"
        "\tcall\tmd_flush\n"
        "\tmovl\t$2, %edi\n"
        "\tleaq\tmd_error_prefix(%rip), %rsi\n"
        "\tmovl\t$7, %edx\n"
        "\tcall\t{write}\n"
        "\tmovq\t%rbx, %rdi\n"
        "\tcall\t{strlen}\n"
        "\tmovq\t%rax, %rdx\n"
        "\tmovl\t$2, %edi\n"
        "\tmovq\t%rbx, %rsi\n"
        "\tcall\t{write}\n"
        "\tmovl\t$2, %edi\n"
        "\tleaq\tmd_error_end(%rip), %rsi\n"
        "\tmovl\t$1, %edx\n"
        "\tcall\t{write}\n"
        "\tmovl\t$1, %edi\n"
        "\tcall\t{exit}\n",
        "RODATA\n"
        "md_error_prefix:\n"
        "\t.ascii\t\"error: \"\n"
        "md_error_end:\n"
        "\t.ascii\t\"\\n\"\n",
        {P_FLUSH}, 1},
    [P_ALLOCATE] = {
        "// md_allocate(x0 = size): memory for new text\n"
        "md_allocate:\n"
        "\tstp\tx29, x30, [sp, #-16]!\n"
        "\tmov\tx29, sp\n"
        "\tbl\t{malloc}\n"
        "\tcbz\tx0, 1f\n"
        "\tldp\tx29, x30, [sp], #16\n"
        "\tret\n"
        "1:\tADDRESS\tx0, md_message_memory\n"
        "\tbl\tmd_failure\n",
        "# md_allocate(%rdi = size): memory for new text\n"
        "md_allocate:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tcall\t{malloc}\n"
        "\ttestq\t%rax, %rax\n"
        "\tjz\t1f\n"
        "\tpopq\t%rbp\n"
        "\tret\n"
        "1:\tleaq\tmd_message_memory(%rip), %rdi\n"
        "\tcall\tmd_failure\n",
        "RODATA\n"
        "md_message_memory:\n"
        "\t.asciz\t\"out of memory\"\n",
        {P_FAILURE}, 1},
    [P_INT_TEXT] = {
        "// md_int_text(x0 = value): str() of an int, as new text. The digits are written backwards into the\n"
        "// stack frame, then copied.\n"
        "md_int_text:\n"
        "\tstp\tx29, x30, [sp, #-64]!\n"
        "\tmov\tx29, sp\n"
        "\tstr\tx19, [sp, #16]\n"
        "\tadd\tx1, sp, #63\n"
        "\tstrb\twzr, [x1]\n"
        "\tmov\tx2, x0\n"
        "\tmov\tx9, #10\n"
        "1:\tsdiv\tx3, x2, x9\n"
        "\tmsub\tx4, x3, x9, x2          // the last digit, negative for a negative value\n"
        "\tcmp\tx4, #0\n"
        "\tcneg\tx4, x4, lt\n"
        "\tadd\tx4, x4, #48             // '0'\n"
        "\tstrb\tw4, [x1, #-1]!\n"
        "\tmov\tx2, x3\n"
        "\tcbnz\tx2, 1b\n"
        "\ttbz\tx0, #63, 2f\n"
        "\tmov\tx4, #45                 // '-'\n"
        "\tstrb\tw4, [x1, #-1]!\n"
        "2:\tmov\tx19, x1\n"
        "\tmov\tx0, x1\n"
        "\tbl\t{strlen}\n"
        "\tadd\tx0, x0, #1\n"
        "\tbl\tmd_allocate\n"
        "\tmov\tx1, x19\n"
        "\tbl\t{strcpy}\n"
        "\tldr\tx19, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #64\n"
        "\tret\n",
        "# md_int_text(%rdi = value): str() of an int, as new text. The digits are written backwards into the\n"
        "# stack frame, then copied.\n"
        "md_int_text:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$40, %rsp\n"
        "\tleaq\t-9(%rbp), %rsi\n"
        "\tmovb\t$0, (%rsi)\n"
        "\tmovq\t%rdi, %rax\n"
        "\tmovl\t$10, %ecx\n"
        "1:\tcqto\n"
        "\tidivq\t%rcx                     # %rdx: the last digit, negative for a negative value\n"
        "\tmovq\t%rdx, %r8\n"
        "\tnegq\t%r8\n"
        "\tcmovsq\t%rdx, %r8\n"
        "\taddl\t$48, %r8d                 # '0'\n"
        "\tdecq\t%rsi\n"
        "\tmovb\t%r8b, (%rsi)\n"
        "\ttestq\t%rax, %rax\n"
        "\tjnz\t1b\n"
        "\ttestq\t%rdi, %rdi\n"
        "\tjns\t2f\n"
        "\tdecq\t%rsi\n"
        "\tmovb\t$45, (%rsi)               # '-'\n"
        "2:\tmovq\t%rsi, %rbx\n"
        "\tmovq\t%rsi, %rdi\n"
        "\tcall\t{strlen}\n"
        "\tleaq\t1(%rax), %rdi\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %rdi\n"
        "\tmovq\t%rbx, %rsi\n"
        "\tcall\t{strcpy}\n"
        "\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n",
        NULL, {P_ALLOCATE}, 1},
    [P_PRINT_INT] = {
        "// md_print_int(x0 = value)\n"
        "md_print_int:\n"
        "\tstp\tx29, x30, [sp, #-16]!\n"
        "\tmov\tx29, sp\n"
        "\tbl\tmd_int_text\n"
        "\tldp\tx29, x30, [sp], #16\n"
        "\tb\tmd_print_text\n",
        "# md_print_int(%rdi = value)\n"
        "md_print_int:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tcall\tmd_int_text\n"
        "\tmovq\t%rax, %rdi\n"
        "\tpopq\t%rbp\n"
        "\tjmp\tmd_print_text\n",
        NULL, {P_INT_TEXT, P_PRINT_TEXT}, 2},
    [P_BOOL_TEXT] = {
        "// md_bool_text(x0 = value): \"True\" or \"False\"\n"
        "md_bool_text:\n"
        "\tcbz\tx0, 1f\n"
        "\tADDRESS\tx0, md_text_true\n"
        "\tret\n"
        "1:\tADDRESS\tx0, md_text_false\n"
        "\tret\n",
        "# md_bool_text(%rdi = value): \"True\" or \"False\"\n"
        "md_bool_text:\n"
        "\tleaq\tmd_text_true(%rip), %rax\n"
        "\ttestq\t%rdi, %rdi\n"
        "\tjnz\t1f\n"
        "\tleaq\tmd_text_false(%rip), %rax\n"
        "1:\tret\n",
        "RODATA\n"
        "md_text_true:\n"
        "\t.asciz\t\"True\"\n"
        "md_text_false:\n"
        "\t.asciz\t\"False\"\n",
        {P_COUNT}, 0},
    [P_PRINT_BOOL] = {
        "// md_print_bool(x0 = value)\n"
        "md_print_bool:\n"
        "\tstp\tx29, x30, [sp, #-16]!\n"
        "\tmov\tx29, sp\n"
        "\tbl\tmd_bool_text\n"
        "\tldp\tx29, x30, [sp], #16\n"
        "\tb\tmd_print_text\n",
        "# md_print_bool(%rdi = value)\n"
        "md_print_bool:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tcall\tmd_bool_text\n"
        "\tmovq\t%rax, %rdi\n"
        "\tpopq\t%rbp\n"
        "\tjmp\tmd_print_text\n",
        NULL, {P_BOOL_TEXT, P_PRINT_TEXT}, 2},
    [P_FORMAT] = {
        "// md_format(x0 = buffer, x1 = its size, x2 = format, x3 = precision, x4 = value):\n"
        "// snprintf(buffer, size, format, precision, value). Apple's arm64 calling convention reads variadic\n"
        "// arguments from the stack and Linux's from registers, so both are set.\n"
        "md_format:\n"
        "\tsub\tsp, sp, #32\n"
        "\tstp\tx29, x30, [sp, #16]\n"
        "\tadd\tx29, sp, #16\n"
        "\tstr\tx3, [sp]\n"
        "\tstr\tx4, [sp, #8]\n"
        "\tfmov\td0, x4\n"
        "\tbl\t{snprintf}\n"
        "\tldp\tx29, x30, [sp, #16]\n"
        "\tadd\tsp, sp, #32\n"
        "\tret\n",
        "# md_format(%rdi = buffer, %rsi = its size, %rdx = format, %rcx = precision, %r8 = value):\n"
        "# snprintf(buffer, size, format, precision, value)\n"
        "md_format:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tmovq\t%r8, %xmm0\n"
        "\tmovl\t$1, %eax                  # one argument in a vector register\n"
        "\tcall\t{snprintf}\n"
        "\tpopq\t%rbp\n"
        "\tret\n",
        "RODATA\n"
        "md_format_exponent:\n"
        "\t.asciz\t\"%.*e\"\n"
        "md_format_fixed:\n"
        "\t.asciz\t\"%.*f\"\n",
        {P_COUNT}, 0},
    [P_FLOAT_TEXT] = {
        "// md_float_text(x0 = value): Python's repr of a float, as new text: the fewest digits of %.*e that read\n"
        "// back as the same double, written with %.*f instead when the exponent is from -4 to 15\n"
        "md_float_text:\n"
        "\tsub\tsp, sp, #64\n"
        "\tstp\tx29, x30, [sp, #48]\n"
        "\tadd\tx29, sp, #48\n"
        "\tstp\tx19, x20, [sp, #16]\n"
        "\tstr\tx21, [sp, #32]\n"
        "\tmov\tx19, x0                 // the value\n"
        "\tfmov\td0, x0\n"
        "\tfcmp\td0, d0\n"
        "\tb.vs\t5f                     // nan\n"
        "\tand\tx1, x0, #0x7fffffffffffffff\n"
        "\tmov\tx2, #0x7ff0000000000000\n"
        "\tcmp\tx1, x2\n"
        "\tb.eq\t6f                     // inf or -inf\n"
        "\tmov\tx0, #48\n"
        "\tbl\tmd_allocate\n"
        "\tmov\tx21, x0                 // the text\n"
        "\tmov\tx20, #0                 // digits after the point\n"
        "1:\tmov\tx0, x21\n"
        "\tmov\tx1, #48\n"
        "\tADDRESS\tx2, md_format_exponent\n"
        "\tmov\tx3, x20\n"
        "\tmov\tx4, x19\n"
        "\tbl\tmd_format\n"
        "\tmov\tx0, x21\n"
        "\tmov\tx1, #0\n"
        "\tbl\t{strtod}\n"
        "\tfmov\td1, x19\n"
        "\tfcmp\td0, d1\n"
        "\tb.eq\t2f                     // it reads back\n"
        "// Next to a power of two the correctly rounded digits can miss while their neighbour one unit away reads\n"
        "// back: try the digit above, then (formatted again) the digit below. Only the %.*e form needs this: no\n"
        "// power of two from 1e-4 to 1e16 does.\n"
        "\tmov\tx0, x21\n"
        "\tmov\tx1, #1\n"
        "\tbl\tmd_nudge_digit\n"
        "\tcbz\tx0, 8f\n"
        "\tmov\tx0, x21\n"
        "\tmov\tx1, #0\n"
        "\tbl\t{strtod}\n"
        "\tfmov\td1, x19\n"
        "\tfcmp\td0, d1\n"
        "\tb.eq\t2f                     // the digit above reads back\n"
        "8:\tmov\tx0, x21\n"
        "\tmov\tx1, #48\n"
        "\tADDRESS\tx2, md_format_exponent\n"
        "\tmov\tx3, x20\n"
        "\tmov\tx4, x19\n"
        "\tbl\tmd_format\n"
        "\tmov\tx0, x21\n"
        "\tmov\tx1, #-1\n"
        "\tbl\tmd_nudge_digit\n"
        "\tcbz\tx0, 9f\n"
        "\tmov\tx0, x21\n"
        "\tmov\tx1, #0\n"
        "\tbl\t{strtod}\n"
        "\tfmov\td1, x19\n"
        "\tfcmp\td0, d1\n"
        "\tb.eq\t2f                     // the digit below reads back\n"
        "9:\tadd\tx20, x20, #1\n"
        "\tcmp\tx20, #17\n"
        "\tb.lt\t1b\n"
        "2:\tmov\tx0, x21\n"
        "\tmov\tx1, #101                // 'e'\n"
        "\tbl\t{strchr}\n"
        "\tadd\tx0, x0, #1\n"
        "\tmov\tx1, #0\n"
        "\tmov\tx2, #10\n"
        "\tbl\t{strtol}                 // the decimal exponent\n"
        "\tsxtw\tx0, w0                 // a long, which has 32 bits on Windows\n"
        "\tcmp\tx0, #-4\n"
        "\tb.lt\t4f\n"
        "\tcmp\tx0, #16\n"
        "\tb.ge\t4f\n"
        "\tsubs\tx20, x20, x0           // the same digits, as decimals\n"
        "\tcsel\tx20, x20, xzr, gt\n"
        "\tmov\tx0, x21\n"
        "\tmov\tx1, #48\n"
        "\tADDRESS\tx2, md_format_fixed\n"
        "\tmov\tx3, x20\n"
        "\tmov\tx4, x19\n"
        "\tbl\tmd_format\n"
        "\tcbnz\tx20, 4f\n"
        "\tmov\tx0, x21                 // a whole number ends in \".0\"\n"
        "\tbl\t{strlen}\n"
        "\tadd\tx0, x21, x0\n"
        "\tmov\tw1, #0x302e             // \".0\"\n"
        "\tstrh\tw1, [x0]\n"
        "\tstrb\twzr, [x0, #2]\n"
        "4:\tmov\tx0, x21\n"
        "\tb\t7f\n"
        "5:\tADDRESS\tx0, md_text_nan\n"
        "\tb\t7f\n"
        "6:\tADDRESS\tx0, md_text_inf\n"
        "\ttbz\tx19, #63, 7f\n"
        "\tADDRESS\tx0, md_text_negative_inf\n"
        "7:\tldr\tx21, [sp, #32]\n"
        "\tldp\tx19, x20, [sp, #16]\n"
        "\tldp\tx29, x30, [sp, #48]\n"
        "\tadd\tsp, sp, #64\n"
        "\tret\n",
        "# md_float_text(%rdi = value): Python's repr of a float, as new text: the fewest digits of %.*e that read\n"
        "# back as the same double, written with %.*f instead when the exponent is from -4 to 15\n"
        "md_float_text:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx                     # the value\n"
        "\tpushq\t%r12                     # digits after the point\n"
        "\tpushq\t%r13                     # the text\n"
        "\tsubq\t$8, %rsp\n"
        "\tmovq\t%rdi, %rbx\n"
        "\tmovq\t%rdi, %xmm0\n"
        "\tucomisd\t%xmm0, %xmm0\n"
        "\tjp\t5f                         # nan\n"
        "\tmovq\t%rdi, %rax\n"
        "\tbtrq\t$63, %rax\n"
        "\tmovabsq\t$0x7ff0000000000000, %rcx\n"
        "\tcmpq\t%rcx, %rax\n"
        "\tje\t6f                         # inf or -inf\n"
        "\tmovl\t$48, %edi\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %r13\n"
        "\txorl\t%r12d, %r12d\n"
        "1:\tmovq\t%r13, %rdi\n"
        "\tmovl\t$48, %esi\n"
        "\tleaq\tmd_format_exponent(%rip), %rdx\n"
        "\tmovq\t%r12, %rcx\n"
        "\tmovq\t%rbx, %r8\n"
        "\tcall\tmd_format\n"
        "\tmovq\t%r13, %rdi\n"
        "\txorl\t%esi, %esi\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tucomisd\t%xmm1, %xmm0\n"
        "\tje\t2f                         # it reads back\n"
        "# Next to a power of two the correctly rounded digits can miss while their neighbour one unit away reads\n"
        "# back: try the digit above, then (formatted again) the digit below. Only the %.*e form needs this.\n"
        "\tmovq\t%r13, %rdi\n"
        "\tmovl\t$1, %esi\n"
        "\tcall\tmd_nudge_digit\n"
        "\ttestq\t%rax, %rax\n"
        "\tje\t8f\n"
        "\tmovq\t%r13, %rdi\n"
        "\txorl\t%esi, %esi\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tucomisd\t%xmm1, %xmm0\n"
        "\tje\t2f                         # the digit above reads back\n"
        "8:\tmovq\t%r13, %rdi\n"
        "\tmovl\t$48, %esi\n"
        "\tleaq\tmd_format_exponent(%rip), %rdx\n"
        "\tmovq\t%r12, %rcx\n"
        "\tmovq\t%rbx, %r8\n"
        "\tcall\tmd_format\n"
        "\tmovq\t%r13, %rdi\n"
        "\tmovl\t$-1, %esi\n"
        "\tcall\tmd_nudge_digit\n"
        "\ttestq\t%rax, %rax\n"
        "\tje\t9f\n"
        "\tmovq\t%r13, %rdi\n"
        "\txorl\t%esi, %esi\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tucomisd\t%xmm1, %xmm0\n"
        "\tje\t2f                         # the digit below reads back\n"
        "9:\tincq\t%r12\n"
        "\tcmpq\t$17, %r12\n"
        "\tjl\t1b\n"
        "2:\tmovq\t%r13, %rdi\n"
        "\tmovl\t$101, %esi                # 'e'\n"
        "\tcall\t{strchr}\n"
        "\tleaq\t1(%rax), %rdi\n"
        "\txorl\t%esi, %esi\n"
        "\tmovl\t$10, %edx\n"
        "\tcall\t{strtol}                 # the decimal exponent\n"
        "\tcmpq\t$-4, %rax\n"
        "\tjl\t4f\n"
        "\tcmpq\t$16, %rax\n"
        "\tjge\t4f\n"
        "\tsubq\t%rax, %r12                # the same digits, as decimals\n"
        "\tmovl\t$0, %eax\n"
        "\tcmovsq\t%rax, %r12\n"
        "\tmovq\t%r13, %rdi\n"
        "\tmovl\t$48, %esi\n"
        "\tleaq\tmd_format_fixed(%rip), %rdx\n"
        "\tmovq\t%r12, %rcx\n"
        "\tmovq\t%rbx, %r8\n"
        "\tcall\tmd_format\n"
        "\ttestq\t%r12, %r12\n"
        "\tjnz\t4f\n"
        "\tmovq\t%r13, %rdi                # a whole number ends in \".0\"\n"
        "\tcall\t{strlen}\n"
        "\tmovw\t$0x302e, (%r13,%rax)      # \".0\"\n"
        "\tmovb\t$0, 2(%r13,%rax)\n"
        "4:\tmovq\t%r13, %rax\n"
        "\tjmp\t7f\n"
        "5:\tleaq\tmd_text_nan(%rip), %rax\n"
        "\tjmp\t7f\n"
        "6:\tleaq\tmd_text_inf(%rip), %rax\n"
        "\ttestq\t%rbx, %rbx\n"
        "\tjns\t7f\n"
        "\tleaq\tmd_text_negative_inf(%rip), %rax\n"
        "7:\tmovq\t-8(%rbp), %rbx\n"
        "\tmovq\t-16(%rbp), %r12\n"
        "\tmovq\t-24(%rbp), %r13\n"
        "\tleave\n"
        "\tret\n",
        "RODATA\n"
        "md_text_nan:\n"
        "\t.asciz\t\"nan\"\n"
        "md_text_inf:\n"
        "\t.asciz\t\"inf\"\n"
        "md_text_negative_inf:\n"
        "\t.asciz\t\"-inf\"\n",
        {P_ALLOCATE, P_FORMAT, P_NUDGE_DIGIT}, 3},
    [P_PRINT_FLOAT] = {
        "// md_print_float(x0 = value)\n"
        "md_print_float:\n"
        "\tstp\tx29, x30, [sp, #-16]!\n"
        "\tmov\tx29, sp\n"
        "\tbl\tmd_float_text\n"
        "\tldp\tx29, x30, [sp], #16\n"
        "\tb\tmd_print_text\n",
        "# md_print_float(%rdi = value)\n"
        "md_print_float:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tcall\tmd_float_text\n"
        "\tmovq\t%rax, %rdi\n"
        "\tpopq\t%rbp\n"
        "\tjmp\tmd_print_text\n",
        NULL, {P_FLOAT_TEXT, P_PRINT_TEXT}, 2},
    [P_ROUND_TO] = {
        "// md_round_to(x0 = value, x1 = digits): round(value, digits). printf rounds the exact binary value to the\n"
        "// decimals, ties to even, as Python does; strtod reads the result back.\n"
        "md_round_to:\n"
        "\tsub\tsp, sp, #448\n"
        "\tstp\tx29, x30, [sp, #432]\n"
        "\tadd\tx29, sp, #432\n"
        "\tstr\tx19, [sp, #416]\n"
        "\tcmp\tx1, #100\n"
        "\tb.hi\t2f                     // below 0 or above 100\n"
        "\tmov\tx19, x0\n"
        "\tand\tx2, x0, #0x7fffffffffffffff\n"
        "\tmov\tx3, #0x7ff0000000000000\n"
        "\tcmp\tx2, x3\n"
        "\tb.hs\t1f                     // inf and nan stay as they are\n"
        "\tmov\tx3, x1\n"
        "\tmov\tx4, x0\n"
        "\tmov\tx0, sp\n"
        "\tmov\tx1, #416\n"
        "\tADDRESS\tx2, md_format_fixed\n"
        "\tbl\tmd_format\n"
        "\tmov\tx0, sp\n"
        "\tmov\tx1, #0\n"
        "\tbl\t{strtod}\n"
        "\tfmov\tx19, d0\n"
        "1:\tmov\tx0, x19\n"
        "\tldr\tx19, [sp, #416]\n"
        "\tldp\tx29, x30, [sp, #432]\n"
        "\tadd\tsp, sp, #448\n"
        "\tret\n"
        "2:\tADDRESS\tx0, md_message_round\n"
        "\tbl\tmd_failure\n",
        "# md_round_to(%rdi = value, %rsi = digits): round(value, digits). printf rounds the exact binary value to\n"
        "# the decimals, ties to even, as Python does; strtod reads the result back.\n"
        "md_round_to:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$424, %rsp                # 416 bytes for the decimals\n"
        "\tcmpq\t$100, %rsi\n"
        "\tja\t2f                         # below 0 or above 100\n"
        "\tmovq\t%rdi, %rbx\n"
        "\tmovq\t%rdi, %rax\n"
        "\tbtrq\t$63, %rax\n"
        "\tmovabsq\t$0x7ff0000000000000, %rcx\n"
        "\tcmpq\t%rcx, %rax\n"
        "\tjae\t1f                        # inf and nan stay as they are\n"
        "\tmovq\t%rsi, %rcx\n"
        "\tmovq\t%rsp, %rdi\n"
        "\tmovl\t$416, %esi\n"
        "\tleaq\tmd_format_fixed(%rip), %rdx\n"
        "\tmovq\t%rbx, %r8\n"
        "\tcall\tmd_format\n"
        "\tmovq\t%rsp, %rdi\n"
        "\txorl\t%esi, %esi\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%xmm0, %rbx\n"
        "1:\tmovq\t%rbx, %rax\n"
        "\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n"
        "2:\tleaq\tmd_message_round(%rip), %rdi\n"
        "\tcall\tmd_failure\n",
        "RODATA\n"
        "md_message_round:\n"
        "\t.asciz\t\"round precision must be between 0 and 100\"\n",
        {P_FORMAT, P_FAILURE}, 2},
    [P_LENGTH] = {
        "// md_length(x0 = text): len(), in code points: the bytes that don't continue a UTF-8 sequence\n"
        "md_length:\n"
        "\tmov\tx1, #0\n"
        "1:\tldrb\tw2, [x0], #1\n"
        "\tcbz\tw2, 2f\n"
        "\tand\tw2, w2, #0xc0\n"
        "\tcmp\tw2, #0x80\n"
        "\tcinc\tx1, x1, ne\n"
        "\tb\t1b\n"
        "2:\tmov\tx0, x1\n"
        "\tret\n",
        "# md_length(%rdi = text): len(), in code points: the bytes that don't continue a UTF-8 sequence\n"
        "md_length:\n"
        "\txorl\t%eax, %eax\n"
        "1:\tmovzbl\t(%rdi), %ecx\n"
        "\ttestl\t%ecx, %ecx\n"
        "\tjz\t3f\n"
        "\tandl\t$0xc0, %ecx\n"
        "\tcmpl\t$0x80, %ecx\n"
        "\tje\t2f\n"
        "\tincq\t%rax\n"
        "2:\tincq\t%rdi\n"
        "\tjmp\t1b\n"
        "3:\tret\n",
        NULL, {P_COUNT}, 0},
    [P_UTF8_BYTE] = {
        "md_utf8_byte:\n"
        "\tcmp\tx1, #0\n"
        "\tb.lt\t2f\n"
        "1:\tldrb\tw2, [x0], #1\n"
        "\tcbz\tw2, 2f\n"
        "\tcbz\tx1, 3f\n"
        "\tsub\tx1, x1, #1\n"
        "\tb\t1b\n"
        "2:\tmov\tx0, #-1\n"
        "\tret\n"
        "3:\tmov\tw0, w2\n"
        "\tret\n",
        "md_utf8_byte:\n"
        "\ttestq\t%rsi, %rsi\n"
        "\tjs\t2f\n"
        "1:\tmovzbl\t(%rdi), %eax\n"
        "\ttestl\t%eax, %eax\n"
        "\tjz\t2f\n"
        "\ttestq\t%rsi, %rsi\n"
        "\tjz\t3f\n"
        "\tdecq\t%rsi\n"
        "\tincq\t%rdi\n"
        "\tjmp\t1b\n"
        "2:\tmovq\t$-1, %rax\n"
        "3:\tret\n",
        NULL, {P_COUNT}, 0},
    [P_UTF8_CHAR] = {
        "md_utf8_char:\n"
        "\tstp\tx29, x30, [sp, #-32]!\n"
        "\tmov\tx29, sp\n"
        "\tstr\tx19, [sp, #16]\n"
        "\tmov\tx19, x0\n"
        "\tmov\tx0, #5\n"
        "\tbl\tmd_allocate\n"
        "\tcmp\tx19, #0\n"
        "\tb.le\t7f\n"
        "\tmov\tx3, #0xffff\n"
        "\tmovk\tx3, #0x10, lsl #16\n"
        "\tcmp\tx19, x3\n"
        "\tb.hi\t7f\n"
        "\tmov\tx3, #0xd800\n"
        "\tcmp\tx19, x3\n"
        "\tb.lo\t1f\n"
        "\tmov\tx3, #0xdfff\n"
        "\tcmp\tx19, x3\n"
        "\tb.ls\t7f\n"
        "1:\tmov\tx2, #1\n"
        "\tmov\tw3, #0\n"
        "\tcmp\tx19, #128\n"
        "\tb.lo\t4f\n"
        "\tmov\tx2, #2\n"
        "\tmov\tw3, #0xc0\n"
        "\tcmp\tx19, #2048\n"
        "\tb.lo\t4f\n"
        "\tmov\tx2, #3\n"
        "\tmov\tw3, #0xe0\n"
        "\tcmp\tx19, #0x10000\n"
        "\tb.lo\t4f\n"
        "\tmov\tx2, #4\n"
        "\tmov\tw3, #0xf0\n"
        "4:\tstrb\twzr, [x0, x2]\n"
        "5:\tsubs\tx2, x2, #1\n"
        "\tb.eq\t6f\n"
        "\tand\tw4, w19, #63\n"
        "\torr\tw4, w4, #128\n"
        "\tstrb\tw4, [x0, x2]\n"
        "\tlsr\tx19, x19, #6\n"
        "\tb\t5b\n"
        "6:\torr\tw3, w3, w19\n"
        "\tstrb\tw3, [x0]\n"
        "\tb\t8f\n"
        "7:\tstrb\twzr, [x0]\n"
        "8:\tldr\tx19, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #32\n"
        "\tret\n",
        "md_utf8_char:\n"
        "\tpushq\t%rbx\n"
        "\tmovq\t%rdi, %rbx\n"
        "\tmovl\t$5, %edi\n"
        "\tcall\tmd_allocate\n"
        UTF8_CHAR_X86
        "\tpopq\t%rbx\n"
        "\tret\n",
        NULL, {P_ALLOCATE}, 1},
    [P_CONCAT] = {
        "// md_concat(x0 = left, x1 = right): left + right, as new text\n"
        "md_concat:\n"
        "\tstp\tx29, x30, [sp, #-48]!\n"
        "\tmov\tx29, sp\n"
        "\tstp\tx19, x20, [sp, #16]\n"
        "\tstp\tx21, x22, [sp, #32]\n"
        "\tmov\tx19, x0\n"
        "\tmov\tx20, x1\n"
        "\tbl\t{strlen}\n"
        "\tmov\tx21, x0\n"
        "\tmov\tx0, x20\n"
        "\tbl\t{strlen}\n"
        "\tadd\tx0, x21, x0\n"
        "\tadd\tx0, x0, #1\n"
        "\tbl\tmd_allocate\n"
        "\tmov\tx22, x0\n"
        "\tmov\tx1, x19\n"
        "\tbl\t{strcpy}\n"
        "\tadd\tx0, x22, x21\n"
        "\tmov\tx1, x20\n"
        "\tbl\t{strcpy}\n"
        "\tmov\tx0, x22\n"
        "\tldp\tx21, x22, [sp, #32]\n"
        "\tldp\tx19, x20, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #48\n"
        "\tret\n",
        "# md_concat(%rdi = left, %rsi = right): left + right, as new text\n"
        "md_concat:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tpushq\t%r12\n"
        "\tpushq\t%r13\n"
        "\tpushq\t%r14\n"
        "\tmovq\t%rdi, %rbx\n"
        "\tmovq\t%rsi, %r12\n"
        "\tcall\t{strlen}\n"
        "\tmovq\t%rax, %r13\n"
        "\tmovq\t%r12, %rdi\n"
        "\tcall\t{strlen}\n"
        "\tleaq\t1(%r13,%rax), %rdi\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %r14\n"
        "\tmovq\t%rax, %rdi\n"
        "\tmovq\t%rbx, %rsi\n"
        "\tcall\t{strcpy}\n"
        "\tleaq\t(%r14,%r13), %rdi\n"
        "\tmovq\t%r12, %rsi\n"
        "\tcall\t{strcpy}\n"
        "\tmovq\t%r14, %rax\n"
        "\tpopq\t%r14\n"
        "\tpopq\t%r13\n"
        "\tpopq\t%r12\n"
        "\tpopq\t%rbx\n"
        "\tpopq\t%rbp\n"
        "\tret\n",
        NULL, {P_ALLOCATE}, 1},
    [P_REPEAT] = {
        "// md_repeat(x0 = text, x1 = count): text * count, as new text; a count below 1 gives \"\"\n"
        "md_repeat:\n"
        "\tstp\tx29, x30, [sp, #-48]!\n"
        "\tmov\tx29, sp\n"
        "\tstp\tx19, x20, [sp, #16]\n"
        "\tstp\tx21, x22, [sp, #32]\n"
        "\tmov\tx19, x0\n"
        "\tcmp\tx1, #0\n"
        "\tcsel\tx20, x1, xzr, gt\n"
        "\tbl\t{strlen}\n"
        "\tmov\tx21, x0                 // bytes in one copy\n"
        "\tumulh\tx2, x21, x20\n"
        "\tcbnz\tx2, 3f\n"
        "\tmul\tx0, x21, x20\n"
        "\tadds\tx0, x0, #1\n"
        "\tb.cs\t3f\n"
        "\tbl\tmd_allocate\n"
        "\tmov\tx22, x0\n"
        "\tstrb\twzr, [x0]\n"
        "1:\tcbz\tx20, 2f\n"
        "\tmov\tx1, x19\n"
        "\tbl\t{strcpy}\n"
        "\tadd\tx0, x0, x21\n"
        "\tsub\tx20, x20, #1\n"
        "\tb\t1b\n"
        "2:\tmov\tx0, x22\n"
        "\tldp\tx21, x22, [sp, #32]\n"
        "\tldp\tx19, x20, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #48\n"
        "\tret\n"
        "3:\tADDRESS\tx0, md_message_long\n"
        "\tbl\tmd_failure\n",
        "# md_repeat(%rdi = text, %rsi = count): text * count, as new text; a count below 1 gives \"\"\n"
        "md_repeat:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tpushq\t%r12\n"
        "\tpushq\t%r13\n"
        "\tpushq\t%r14\n"
        "\tmovq\t%rdi, %rbx\n"
        "\txorl\t%eax, %eax\n"
        "\ttestq\t%rsi, %rsi\n"
        "\tcmovleq\t%rax, %rsi\n"
        "\tmovq\t%rsi, %r12\n"
        "\tcall\t{strlen}\n"
        "\tmovq\t%rax, %r13                # bytes in one copy\n"
        "\tmulq\t%r12\n"
        "\tjc\t3f\n"
        "\taddq\t$1, %rax\n"
        "\tjc\t3f\n"
        "\tmovq\t%rax, %rdi\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %r14\n"
        "\tmovb\t$0, (%rax)\n"
        "\tmovq\t%rax, %rdi\n"
        "1:\ttestq\t%r12, %r12\n"
        "\tjz\t2f\n"
        "\tmovq\t%rbx, %rsi\n"
        "\tcall\t{strcpy}\n"
        "\tleaq\t(%rax,%r13), %rdi\n"
        "\tdecq\t%r12\n"
        "\tjmp\t1b\n"
        "2:\tmovq\t%r14, %rax\n"
        "\tpopq\t%r14\n"
        "\tpopq\t%r13\n"
        "\tpopq\t%r12\n"
        "\tpopq\t%rbx\n"
        "\tpopq\t%rbp\n"
        "\tret\n"
        "3:\tleaq\tmd_message_long(%rip), %rdi\n"
        "\tcall\tmd_failure\n",
        "RODATA\n"
        "md_message_long:\n"
        "\t.asciz\t\"text is too long\"\n",
        {P_ALLOCATE, P_FAILURE}, 2},
    [P_FLOOR_DIVIDE] = {
        "// md_floor_divide(x0 = a, x1 = b): a // b, rounding down. sdiv rounds toward zero and gives the\n"
        "// smallest int for the smallest int // -1, as Python's wrapping int would.\n"
        "md_floor_divide:\n"
        "\tcbz\tx1, 2f\n"
        "\tsdiv\tx2, x0, x1\n"
        "\tmsub\tx3, x2, x1, x0          // the remainder, with the sign of a\n"
        "\tcbz\tx3, 1f\n"
        "\teor\tx3, x3, x1\n"
        "\ttbz\tx3, #63, 1f             // the remainder has the sign of b\n"
        "\tsub\tx2, x2, #1\n"
        "1:\tmov\tx0, x2\n"
        "\tret\n"
        "2:\tADDRESS\tx0, md_message_divide\n"
        "\tb\tmd_failure\n",
        "# md_floor_divide(%rdi = a, %rsi = b): a // b, rounding down\n"
        "md_floor_divide:\n"
        "\ttestq\t%rsi, %rsi\n"
        "\tjz\t3f\n"
        "\tcmpq\t$-1, %rsi\n"
        "\tje\t2f\n"
        "\tmovq\t%rdi, %rax\n"
        "\tcqto\n"
        "\tidivq\t%rsi                     # rounds toward zero; %rdx: the remainder, with the sign of a\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjz\t1f\n"
        "\txorq\t%rsi, %rdx\n"
        "\tjns\t1f                        # the remainder has the sign of b\n"
        "\tdecq\t%rax\n"
        "1:\tret\n"
        "2:\tmovq\t%rdi, %rax              # a // -1 is -a, which wraps for the smallest int\n"
        "\tnegq\t%rax\n"
        "\tret\n"
        "3:\tleaq\tmd_message_divide(%rip), %rdi\n"
        "\tjmp\tmd_failure\n",
        "RODATA\n"
        "md_message_divide:\n"
        "\t.asciz\t\"integer division by zero\"\n",
        {P_FAILURE}, 1},
    [P_MODULO] = {
        "// md_modulo(x0 = a, x1 = b): a % b, with the sign of b\n"
        "md_modulo:\n"
        "\tcbz\tx1, 2f\n"
        "\tsdiv\tx2, x0, x1\n"
        "\tmsub\tx0, x2, x1, x0          // the remainder, with the sign of a\n"
        "\tcbz\tx0, 1f\n"
        "\teor\tx3, x0, x1\n"
        "\ttbz\tx3, #63, 1f\n"
        "\tadd\tx0, x0, x1\n"
        "1:\tret\n"
        "2:\tADDRESS\tx0, md_message_modulo\n"
        "\tb\tmd_failure\n",
        "# md_modulo(%rdi = a, %rsi = b): a % b, with the sign of b\n"
        "md_modulo:\n"
        "\ttestq\t%rsi, %rsi\n"
        "\tjz\t3f\n"
        "\tcmpq\t$-1, %rsi\n"
        "\tje\t2f\n"
        "\tmovq\t%rdi, %rax\n"
        "\tcqto\n"
        "\tidivq\t%rsi                     # %rdx: the remainder, with the sign of a\n"
        "\tmovq\t%rdx, %rax\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjz\t1f\n"
        "\txorq\t%rsi, %rdx\n"
        "\tjns\t1f\n"
        "\taddq\t%rsi, %rax\n"
        "1:\tret\n"
        "2:\txorl\t%eax, %eax              # a % -1 is 0\n"
        "\tret\n"
        "3:\tleaq\tmd_message_modulo(%rip), %rdi\n"
        "\tjmp\tmd_failure\n",
        "RODATA\n"
        "md_message_modulo:\n"
        "\t.asciz\t\"integer modulo by zero\"\n",
        {P_FAILURE}, 1},
    [P_POWER] = {
        "// md_power(x0 = base, x1 = exponent): base ** exponent by repeated squaring, wrapping as ints do\n"
        "md_power:\n"
        "\ttbnz\tx1, #63, 3f\n"
        "\tmov\tx2, #1\n"
        "1:\tcbz\tx1, 2f\n"
        "\ttbz\tx1, #0, 4f\n"
        "\tmul\tx2, x2, x0\n"
        "4:\tlsr\tx1, x1, #1\n"
        "\tmul\tx0, x0, x0\n"
        "\tb\t1b\n"
        "2:\tmov\tx0, x2\n"
        "\tret\n"
        "3:\tADDRESS\tx0, md_message_power\n"
        "\tb\tmd_failure\n",
        "# md_power(%rdi = base, %rsi = exponent): base ** exponent by repeated squaring, wrapping as ints do\n"
        "md_power:\n"
        "\ttestq\t%rsi, %rsi\n"
        "\tjs\t3f\n"
        "\tmovl\t$1, %eax\n"
        "1:\ttestq\t%rsi, %rsi\n"
        "\tjz\t2f\n"
        "\ttestq\t$1, %rsi\n"
        "\tjz\t4f\n"
        "\timulq\t%rdi, %rax\n"
        "4:\tshrq\t$1, %rsi\n"
        "\timulq\t%rdi, %rdi\n"
        "\tjmp\t1b\n"
        "2:\tret\n"
        "3:\tleaq\tmd_message_power(%rip), %rdi\n"
        "\tjmp\tmd_failure\n",
        "RODATA\n"
        "md_message_power:\n"
        "\t.asciz\t\"negative exponent for an int power\"\n",
        {P_FAILURE}, 1},
    [P_FLOAT_DIVIDE] = {
        "// md_float_divide(x0 = a, x1 = b): a / b\n"
        "md_float_divide:\n"
        "\tfmov\td1, x1\n"
        "\tfcmp\td1, #0.0\n"
        "\tb.eq\t1f\n"
        "\tfmov\td0, x0\n"
        "\tfdiv\td0, d0, d1\n"
        "\tfmov\tx0, d0\n"
        "\tret\n"
        "1:\tADDRESS\tx0, md_message_float_divide\n"
        "\tb\tmd_failure\n",
        "# md_float_divide(%rdi = a, %rsi = b): a / b\n"
        "md_float_divide:\n"
        "\tmovq\t%rsi, %xmm1\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm1\n"
        "\tjp\t1f\n"
        "\tje\t2f\n"
        "1:\tmovq\t%rdi, %xmm0\n"
        "\tdivsd\t%xmm1, %xmm0\n"
        "\tmovq\t%xmm0, %rax\n"
        "\tret\n"
        "2:\tleaq\tmd_message_float_divide(%rip), %rdi\n"
        "\tjmp\tmd_failure\n",
        "RODATA\n"
        "md_message_float_divide:\n"
        "\t.asciz\t\"float division by zero\"\n",
        {P_FAILURE}, 1},
    [P_FLOAT_FLOOR] = {
        "// md_float_floor(x0 = a, x1 = b): a // b for floats, as Python computes it from fmod\n"
        "md_float_floor:\n"
        "\tstp\tx29, x30, [sp, #-32]!\n"
        "\tmov\tx29, sp\n"
        "\tstp\tx19, x20, [sp, #16]\n"
        "\tfmov\td1, x1\n"
        "\tfcmp\td1, #0.0\n"
        "\tb.eq\t4f\n"
        "\tmov\tx19, x0\n"
        "\tmov\tx20, x1\n"
        "\tfmov\td0, x0\n"
        "\tbl\t{fmod}                   // d0: the remainder\n"
        "\tfmov\td1, x19\n"
        "\tfmov\td2, x20\n"
        "\tfsub\td3, d1, d0\n"
        "\tfdiv\td3, d3, d2              // d3: the quotient\n"
        "\tfcmp\td0, #0.0\n"
        "\tb.eq\t1f\n"
        "\tfmov\tx0, d0\n"
        "\teor\tx0, x0, x20\n"
        "\ttbz\tx0, #63, 1f             // the remainder has the sign of b\n"
        "\tfmov\td4, #1.0\n"
        "\tfsub\td3, d3, d4\n"
        "1:\tfcmp\td3, #0.0\n"
        "\tb.ne\t2f\n"
        "\tfdiv\td0, d1, d2              // a zero quotient takes the sign of a / b\n"
        "\tfmov\tx0, d0\n"
        "\tand\tx0, x0, #0x8000000000000000\n"
        "\tb\t3f\n"
        "2:\tfrintm\td0, d3                // floor\n"
        "\tfsub\td4, d3, d0\n"
        "\tfmov\td5, #0.5\n"
        "\tfcmp\td4, d5\n"
        "\tb.le\t5f\n"
        "\tfmov\td5, #1.0\n"
        "\tfadd\td0, d0, d5\n"
        "5:\tfmov\tx0, d0\n"
        "3:\tldp\tx19, x20, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #32\n"
        "\tret\n"
        "4:\tADDRESS\tx0, md_message_float_floor\n"
        "\tbl\tmd_failure\n",
        "# md_float_floor(%rdi = a, %rsi = b): a // b for floats, as Python computes it from fmod\n"
        "md_float_floor:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx                     # a\n"
        "\tpushq\t%r12                     # b\n"
        "\tsubq\t$16, %rsp                 # -24(%rbp): the quotient\n"
        "\tmovq\t%rsi, %xmm1\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm1\n"
        "\tjp\t1f\n"
        "\tje\t6f\n"
        "1:\tmovq\t%rdi, %rbx\n"
        "\tmovq\t%rsi, %r12\n"
        "\tmovq\t%rdi, %xmm0\n"
        "\tcall\t{fmod}                   # %xmm0: the remainder\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tsubsd\t%xmm0, %xmm1\n"
        "\tmovq\t%r12, %xmm2\n"
        "\tdivsd\t%xmm2, %xmm1             # %xmm1: the quotient\n"
        "\txorpd\t%xmm3, %xmm3\n"
        "\tucomisd\t%xmm3, %xmm0\n"
        "\tjp\t7f\n"
        "\tje\t2f\n"
        "7:\tmovq\t%xmm0, %rax\n"
        "\txorq\t%r12, %rax\n"
        "\tjns\t2f                        # the remainder has the sign of b\n"
        "\tsubsd\tmd_float_one(%rip), %xmm1\n"
        "2:\tucomisd\t%xmm3, %xmm1\n"
        "\tjp\t3f\n"
        "\tjne\t3f\n"
        "\tmovq\t%rbx, %xmm0               # a zero quotient takes the sign of a / b\n"
        "\tdivsd\t%xmm2, %xmm0\n"
        "\tmovq\t%xmm0, %rax\n"
        "\tmovabsq\t$0x8000000000000000, %rcx\n"
        "\tandq\t%rcx, %rax\n"
        "\tjmp\t5f\n"
        "3:\tmovsd\t%xmm1, -24(%rbp)\n"
        "\tmovapd\t%xmm1, %xmm0\n"
        "\tcall\t{floor}\n"
        "\tmovsd\t-24(%rbp), %xmm1\n"
        "\tsubsd\t%xmm0, %xmm1\n"
        "\tucomisd\tmd_float_half(%rip), %xmm1\n"
        "\tjbe\t4f\n"
        "\taddsd\tmd_float_one(%rip), %xmm0\n"
        "4:\tmovq\t%xmm0, %rax\n"
        "5:\tmovq\t-8(%rbp), %rbx\n"
        "\tmovq\t-16(%rbp), %r12\n"
        "\tleave\n"
        "\tret\n"
        "6:\tleaq\tmd_message_float_floor(%rip), %rdi\n"
        "\tcall\tmd_failure\n",
        "RODATA\n"
        "\t.p2align\t3\n"
        "md_float_one:\n"
        "\t.quad\t0x3ff0000000000000        // 1.0\n"
        "md_float_half:\n"
        "\t.quad\t0x3fe0000000000000        // 0.5\n"
        "md_message_float_floor:\n"
        "\t.asciz\t\"float floor division by zero\"\n",
        {P_FAILURE}, 1},
    [P_FLOAT_MODULO] = {
        "// md_float_modulo(x0 = a, x1 = b): a % b for floats, with the sign of b\n"
        "md_float_modulo:\n"
        "\tstp\tx29, x30, [sp, #-32]!\n"
        "\tmov\tx29, sp\n"
        "\tstr\tx19, [sp, #16]\n"
        "\tfmov\td1, x1\n"
        "\tfcmp\td1, #0.0\n"
        "\tb.eq\t3f\n"
        "\tmov\tx19, x1\n"
        "\tfmov\td0, x0\n"
        "\tbl\t{fmod}\n"
        "\tfmov\tx0, d0\n"
        "\tfcmp\td0, #0.0\n"
        "\tb.ne\t1f\n"
        "\tand\tx0, x19, #0x8000000000000000   // a zero takes the sign of b\n"
        "\tb\t2f\n"
        "1:\teor\tx1, x0, x19\n"
        "\ttbz\tx1, #63, 2f             // the remainder has the sign of b\n"
        "\tfmov\td1, x19\n"
        "\tfadd\td0, d0, d1\n"
        "\tfmov\tx0, d0\n"
        "2:\tldr\tx19, [sp, #16]\n"
        "\tldp\tx29, x30, [sp], #32\n"
        "\tret\n"
        "3:\tADDRESS\tx0, md_message_float_modulo\n"
        "\tbl\tmd_failure\n",
        "# md_float_modulo(%rdi = a, %rsi = b): a % b for floats, with the sign of b\n"
        "md_float_modulo:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$8, %rsp\n"
        "\tmovq\t%rsi, %xmm1\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm1\n"
        "\tjp\t1f\n"
        "\tje\t4f\n"
        "1:\tmovq\t%rsi, %rbx\n"
        "\tmovq\t%rdi, %xmm0\n"
        "\tcall\t{fmod}\n"
        "\tmovq\t%xmm0, %rax\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm0\n"
        "\tjp\t2f\n"
        "\tjne\t2f\n"
        "\tmovabsq\t$0x8000000000000000, %rax  # a zero takes the sign of b\n"
        "\tandq\t%rbx, %rax\n"
        "\tjmp\t3f\n"
        "2:\tmovq\t%rax, %rcx\n"
        "\txorq\t%rbx, %rcx\n"
        "\tjns\t3f                        # the remainder has the sign of b\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\taddsd\t%xmm1, %xmm0\n"
        "\tmovq\t%xmm0, %rax\n"
        "3:\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n"
        "4:\tleaq\tmd_message_float_modulo(%rip), %rdi\n"
        "\tcall\tmd_failure\n",
        "RODATA\n"
        "md_message_float_modulo:\n"
        "\t.asciz\t\"float modulo by zero\"\n",
        {P_FAILURE}, 1},
    [P_ROUND_INT] = {
        "// md_round_int(x0 = value): round(): the nearest int, ties to even; nan and values outside the int\n"
        "// range fail\n"
        "md_round_int:\n"
        "\tfmov\td0, x0\n"
        "\tfrintn\td0, d0\n"
        "\tmov\tx1, #0xc3e0000000000000  // -2**63\n"
        "\tfmov\td1, x1\n"
        "\tfcmp\td0, d1\n"
        "\tb.lt\t1f                     // also nan\n"
        "\tfneg\td1, d1\n"
        "\tfcmp\td0, d1\n"
        "\tb.ge\t1f\n"
        "\tfcvtzs\tx0, d0\n"
        "\tret\n"
        "1:\tADDRESS\tx0, md_message_round_int\n"
        "\tb\tmd_failure\n",
        "# md_round_int(%rdi = value): round(): the nearest int, ties to even; nan and values outside the int\n"
        "# range fail\n"
        "md_round_int:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tmovq\t%rdi, %xmm0\n"
        "\tcall\t{nearbyint}              # ties to even in the default rounding mode\n"
        "\tucomisd\tmd_float_lowest_int(%rip), %xmm0\n"
        "\tjb\t1f                         # also nan\n"
        "\tucomisd\tmd_float_int_limit(%rip), %xmm0\n"
        "\tjae\t1f\n"
        "\tcvttsd2siq\t%xmm0, %rax\n"
        "\tpopq\t%rbp\n"
        "\tret\n"
        "1:\tleaq\tmd_message_round_int(%rip), %rdi\n"
        "\tcall\tmd_failure\n",
        "RODATA\n"
        "\t.p2align\t3\n"
        "md_float_lowest_int:\n"
        "\t.quad\t0xc3e0000000000000        // -2**63\n"
        "md_float_int_limit:\n"
        "\t.quad\t0x43e0000000000000        // 2**63\n"
        "md_message_round_int:\n"
        "\t.asciz\t\"cannot convert float to int\"\n",
        {P_FAILURE}, 1},
    [P_RANGE_STEP] = {
        "// md_range_step(x0 = step): a range's step, which can't be zero\n"
        "md_range_step:\n"
        "\tcbz\tx0, 1f\n"
        "\tret\n"
        "1:\tADDRESS\tx0, md_message_range\n"
        "\tb\tmd_failure\n",
        "# md_range_step(%rdi = step): a range's step, which can't be zero\n"
        "md_range_step:\n"
        "\ttestq\t%rdi, %rdi\n"
        "\tjz\t1f\n"
        "\tmovq\t%rdi, %rax\n"
        "\tret\n"
        "1:\tleaq\tmd_message_range(%rip), %rdi\n"
        "\tjmp\tmd_failure\n",
        "RODATA\n"
        "md_message_range:\n"
        "\t.asciz\t\"range() step must not be zero\"\n",
        {P_FAILURE}, 1},
    [P_NUDGE_DIGIT] = {
        "// md_nudge_digit(x0 = %.*e text, x1 = step, 1 or -1): moves the text's last digit by the step, carrying,\n"
        "// and returns x0 = 1, or 0 when that leaves the form (a carry out of the first digit, or a leading zero)\n"
        "md_nudge_digit:\n"
        "\tmov\tx2, x0                  // the first digit: after a sign\n"
        "\tldrb\tw3, [x2]\n"
        "\tcmp\tw3, #45                 // '-'\n"
        "\tb.ne\t1f\n"
        "\tadd\tx2, x2, #1\n"
        "1:\tmov\tx3, x2                  // find the 'e'\n"
        "2:\tldrb\tw4, [x3]\n"
        "\tcmp\tw4, #101                // 'e'\n"
        "\tb.eq\t3f\n"
        "\tadd\tx3, x3, #1\n"
        "\tb\t2b\n"
        "3:\tsub\tx3, x3, #1              // the digit to move\n"
        "\tcmp\tx3, x2\n"
        "\tb.lo\t6f                     // carried out of the first digit\n"
        "\tldrb\tw4, [x3]\n"
        "\tcmp\tw4, #46                 // '.'\n"
        "\tb.eq\t3b\n"
        "\tadd\tw4, w4, w1\n"
        "\tcmp\tw4, #48\n"
        "\tb.lt\t4f                     // below '0': '9', and borrow\n"
        "\tcmp\tw4, #58\n"
        "\tb.ge\t5f                     // above '9': '0', and carry\n"
        "\tstrb\tw4, [x3]\n"
        "\tldrb\tw4, [x2]\n"
        "\tcmp\tw4, #48                 // a leading zero leaves the form\n"
        "\tb.eq\t6f\n"
        "\tmov\tx0, #1\n"
        "\tret\n"
        "4:\tmov\tw4, #57\n"
        "\tstrb\tw4, [x3]\n"
        "\tb\t3b\n"
        "5:\tmov\tw4, #48\n"
        "\tstrb\tw4, [x3]\n"
        "\tb\t3b\n"
        "6:\tmov\tx0, #0\n"
        "\tret\n",
        "# md_nudge_digit(%rdi = %.*e text, %esi = step, 1 or -1): moves the text's last digit by the step,\n"
        "# carrying, and returns %rax = 1, or 0 when that leaves the form (a carry out of the first digit, or a\n"
        "# leading zero)\n"
        "md_nudge_digit:\n"
        "\tmovq\t%rdi, %r8                # the first digit: after a sign\n"
        "\tmovzbl\t(%r8), %eax\n"
        "\tcmpl\t$45, %eax                # '-'\n"
        "\tjne\t1f\n"
        "\tincq\t%r8\n"
        "1:\tmovq\t%r8, %r9                # find the 'e'\n"
        "2:\tmovzbl\t(%r9), %eax\n"
        "\tcmpl\t$101, %eax               # 'e'\n"
        "\tje\t3f\n"
        "\tincq\t%r9\n"
        "\tjmp\t2b\n"
        "3:\tdecq\t%r9                      # the digit to move\n"
        "\tcmpq\t%r8, %r9\n"
        "\tjb\t6f                         # carried out of the first digit\n"
        "\tmovzbl\t(%r9), %eax\n"
        "\tcmpl\t$46, %eax                # '.'\n"
        "\tje\t3b\n"
        "\taddl\t%esi, %eax\n"
        "\tcmpl\t$48, %eax\n"
        "\tjl\t4f                         # below '0': '9', and borrow\n"
        "\tcmpl\t$58, %eax\n"
        "\tjge\t5f                        # above '9': '0', and carry\n"
        "\tmovb\t%al, (%r9)\n"
        "\tmovzbl\t(%r8), %eax\n"
        "\tcmpl\t$48, %eax                # a leading zero leaves the form\n"
        "\tje\t6f\n"
        "\tmovl\t$1, %eax\n"
        "\tret\n"
        "4:\tmovb\t$57, (%r9)\n"
        "\tjmp\t3b\n"
        "5:\tmovb\t$48, (%r9)\n"
        "\tjmp\t3b\n"
        "6:\txorl\t%eax, %eax\n"
        "\tret\n",
        NULL, {0}, 0},
};

/* The x86-64 code for Windows, which has Microsoft's calling convention: arguments in %rcx, %rdx, %r8 and %r9,
 * the fifth and later on the stack above 32 bytes of shadow space that every caller reserves, and %rsi and %rdi
 * kept by the callee. A C long has 32 bits. Each piece uses the data and the pieces of PIECES. */
static const char *const WIN64_PIECES[P_COUNT] = {
    [P_FLUSH] =
        "# md_flush: write the buffered bytes to standard output\n"
        "md_flush:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tpushq\t%r12\n"
        "\tsubq\t$32, %rsp                 # shadow space for the calls\n"
        "\txorl\t%r12d, %r12d             # bytes written so far\n"
        "1:\tleaq\tmd_output(%rip), %rbx\n"
        "\tmovq\t(%rbx), %r8\n"
        "\tsubq\t%r12, %r8\n"
        "\tjle\t2f\n"
        "\tmovl\t$1, %ecx\n"
        "\tleaq\t8(%rbx,%r12), %rdx\n"
        "\tcall\t{write}\n"
        "\tmovslq\t%eax, %rax                # an int: a count of at most 4096 bytes, or -1\n"
        "\ttestq\t%rax, %rax\n"
        "\tjle\t2f                       # standard output is closed: drop the rest\n"
        "\taddq\t%rax, %r12\n"
        "\tjmp\t1b\n"
        "2:\tleaq\tmd_output(%rip), %rbx\n"
        "\tmovq\t$0, (%rbx)\n"
        "\taddq\t$32, %rsp\n"
        "\tpopq\t%r12\n"
        "\tpopq\t%rbx\n"
        "\tpopq\t%rbp\n"
        "\tret\n",
    [P_PRINT_CHAR] =
        "# md_print_char(%rcx = byte): add a byte to standard output's buffer, writing the buffer out when full\n"
        "md_print_char:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$40, %rsp                 # shadow space, and the stack stays 16-byte aligned\n"
        "\tmovl\t%ecx, %ebx\n"
        "\tmovq\tmd_output(%rip), %rax\n"
        "\tcmpq\t$4096, %rax\n"
        "\tjb\t1f\n"
        "\tcall\tmd_flush\n"
        "\txorl\t%eax, %eax\n"
        "1:\tleaq\tmd_output(%rip), %rcx\n"
        "\tmovb\t%bl, 8(%rcx,%rax)\n"
        "\tincq\t%rax\n"
        "\tmovq\t%rax, (%rcx)\n"
        "\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n",
    [P_PRINT_TEXT] =
        "# md_print_text(%rcx = text): print text without a newline\n"
        "md_print_text:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$40, %rsp\n"
        "\tmovq\t%rcx, %rbx\n"
        "1:\tmovzbl\t(%rbx), %ecx\n"
        "\ttestl\t%ecx, %ecx\n"
        "\tjz\t2f\n"
        "\tcall\tmd_print_char\n"
        "\tincq\t%rbx\n"
        "\tjmp\t1b\n"
        "2:\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n",
    [P_FAILURE] =
        "# md_failure(%rcx = message): print what has been printed, then \"error: message\" on standard error, and\n"
        "# exit with status 1\n"
        "md_failure:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$40, %rsp\n"
        "\tmovq\t%rcx, %rbx\n"
        "\tcall\tmd_flush\n"
        "\tmovl\t$2, %ecx\n"
        "\tleaq\tmd_error_prefix(%rip), %rdx\n"
        "\tmovl\t$7, %r8d\n"
        "\tcall\t{write}\n"
        "\tmovq\t%rbx, %rcx\n"
        "\tcall\t{strlen}\n"
        "\tmovq\t%rax, %r8\n"
        "\tmovl\t$2, %ecx\n"
        "\tmovq\t%rbx, %rdx\n"
        "\tcall\t{write}\n"
        "\tmovl\t$2, %ecx\n"
        "\tleaq\tmd_error_end(%rip), %rdx\n"
        "\tmovl\t$1, %r8d\n"
        "\tcall\t{write}\n"
        "\tmovl\t$1, %ecx\n"
        "\tcall\t{exit}\n",
    [P_ALLOCATE] =
        "# md_allocate(%rcx = size): memory for new text\n"
        "md_allocate:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tsubq\t$32, %rsp\n"
        "\tcall\t{malloc}\n"
        "\ttestq\t%rax, %rax\n"
        "\tjz\t1f\n"
        "\tleave\n"
        "\tret\n"
        "1:\tleaq\tmd_message_memory(%rip), %rcx\n"
        "\tcall\tmd_failure\n",
    [P_INT_TEXT] =
        "# md_int_text(%rcx = value): str() of an int, as new text. The digits are written backwards into the\n"
        "# stack frame, above the shadow space, then copied.\n"
        "md_int_text:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$56, %rsp\n"
        "\tleaq\t-9(%rbp), %r9\n"
        "\tmovb\t$0, (%r9)\n"
        "\tmovq\t%rcx, %r10                # the value\n"
        "\tmovq\t%rcx, %rax\n"
        "\tmovl\t$10, %r11d\n"
        "1:\tcqto\n"
        "\tidivq\t%r11                     # %rdx: the last digit, negative for a negative value\n"
        "\tmovq\t%rdx, %r8\n"
        "\tnegq\t%r8\n"
        "\tcmovsq\t%rdx, %r8\n"
        "\taddl\t$48, %r8d                 # '0'\n"
        "\tdecq\t%r9\n"
        "\tmovb\t%r8b, (%r9)\n"
        "\ttestq\t%rax, %rax\n"
        "\tjnz\t1b\n"
        "\ttestq\t%r10, %r10\n"
        "\tjns\t2f\n"
        "\tdecq\t%r9\n"
        "\tmovb\t$45, (%r9)               # '-'\n"
        "2:\tmovq\t%r9, %rbx\n"
        "\tmovq\t%r9, %rcx\n"
        "\tcall\t{strlen}\n"
        "\tleaq\t1(%rax), %rcx\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %rcx\n"
        "\tmovq\t%rbx, %rdx\n"
        "\tcall\t{strcpy}\n"
        "\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n",
    [P_PRINT_INT] =
        "# md_print_int(%rcx = value)\n"
        "md_print_int:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tsubq\t$32, %rsp\n"
        "\tcall\tmd_int_text\n"
        "\tmovq\t%rax, %rcx\n"
        "\tleave\n"
        "\tjmp\tmd_print_text\n",
    [P_BOOL_TEXT] =
        "# md_bool_text(%rcx = value): \"True\" or \"False\"\n"
        "md_bool_text:\n"
        "\tleaq\tmd_text_true(%rip), %rax\n"
        "\ttestq\t%rcx, %rcx\n"
        "\tjnz\t1f\n"
        "\tleaq\tmd_text_false(%rip), %rax\n"
        "1:\tret\n",
    [P_PRINT_BOOL] =
        "# md_print_bool(%rcx = value)\n"
        "md_print_bool:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tsubq\t$32, %rsp\n"
        "\tcall\tmd_bool_text\n"
        "\tmovq\t%rax, %rcx\n"
        "\tleave\n"
        "\tjmp\tmd_print_text\n",
    [P_FORMAT] =
        "# md_format(%rcx = buffer, %rdx = its size, %r8 = format, %r9 = precision, %r10 = value):\n"
        "# snprintf(buffer, size, format, precision, value). The value is the fifth argument, so it goes on the\n"
        "# stack above the shadow space; only the first four have registers to copy a variadic double to.\n"
        "md_format:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tsubq\t$48, %rsp\n"
        "\tmovq\t%r10, 32(%rsp)            # the fifth argument\n"
        "\tcall\t{snprintf}\n"
        "\tleave\n"
        "\tret\n",
    [P_FLOAT_TEXT] =
        "# md_float_text(%rcx = value): Python's repr of a float, as new text: the fewest digits of %.*e that read\n"
        "# back as the same double, written with %.*f instead when the exponent is from -4 to 15\n"
        "md_float_text:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx                     # the value\n"
        "\tpushq\t%r12                     # digits after the point\n"
        "\tpushq\t%r13                     # the text\n"
        "\tsubq\t$40, %rsp\n"
        "\tmovq\t%rcx, %rbx\n"
        "\tmovq\t%rcx, %xmm0\n"
        "\tucomisd\t%xmm0, %xmm0\n"
        "\tjp\t5f                         # nan\n"
        "\tmovq\t%rcx, %rax\n"
        "\tbtrq\t$63, %rax\n"
        "\tmovabsq\t$0x7ff0000000000000, %rcx\n"
        "\tcmpq\t%rcx, %rax\n"
        "\tje\t6f                         # inf or -inf\n"
        "\tmovl\t$48, %ecx\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %r13\n"
        "\txorl\t%r12d, %r12d\n"
        "1:\tmovq\t%r13, %rcx\n"
        "\tmovl\t$48, %edx\n"
        "\tleaq\tmd_format_exponent(%rip), %r8\n"
        "\tmovq\t%r12, %r9\n"
        "\tmovq\t%rbx, %r10\n"
        "\tcall\tmd_format\n"
        "\tmovq\t%r13, %rcx\n"
        "\txorl\t%edx, %edx\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tucomisd\t%xmm1, %xmm0\n"
        "\tje\t2f                         # it reads back\n"
        "# Next to a power of two the correctly rounded digits can miss while their neighbour one unit away reads\n"
        "# back: try the digit above, then (formatted again) the digit below. Only the %.*e form needs this.\n"
        "\tmovq\t%r13, %rcx\n"
        "\tmovl\t$1, %edx\n"
        "\tcall\tmd_nudge_digit\n"
        "\ttestq\t%rax, %rax\n"
        "\tje\t8f\n"
        "\tmovq\t%r13, %rcx\n"
        "\txorl\t%edx, %edx\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tucomisd\t%xmm1, %xmm0\n"
        "\tje\t2f                         # the digit above reads back\n"
        "8:\tmovq\t%r13, %rcx\n"
        "\tmovl\t$48, %edx\n"
        "\tleaq\tmd_format_exponent(%rip), %r8\n"
        "\tmovq\t%r12, %r9\n"
        "\tmovq\t%rbx, %r10\n"
        "\tcall\tmd_format\n"
        "\tmovq\t%r13, %rcx\n"
        "\tmovl\t$-1, %edx\n"
        "\tcall\tmd_nudge_digit\n"
        "\ttestq\t%rax, %rax\n"
        "\tje\t9f\n"
        "\tmovq\t%r13, %rcx\n"
        "\txorl\t%edx, %edx\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tucomisd\t%xmm1, %xmm0\n"
        "\tje\t2f                         # the digit below reads back\n"
        "9:\tincq\t%r12\n"
        "\tcmpq\t$17, %r12\n"
        "\tjl\t1b\n"
        "2:\tmovq\t%r13, %rcx\n"
        "\tmovl\t$101, %edx                # 'e'\n"
        "\tcall\t{strchr}\n"
        "\tleaq\t1(%rax), %rcx\n"
        "\txorl\t%edx, %edx\n"
        "\tmovl\t$10, %r8d\n"
        "\tcall\t{strtol}                 # the decimal exponent\n"
        "\tmovslq\t%eax, %rax                # a long, which has 32 bits on Windows\n"
        "\tcmpq\t$-4, %rax\n"
        "\tjl\t4f\n"
        "\tcmpq\t$16, %rax\n"
        "\tjge\t4f\n"
        "\tsubq\t%rax, %r12                # the same digits, as decimals\n"
        "\tmovl\t$0, %eax\n"
        "\tcmovsq\t%rax, %r12\n"
        "\tmovq\t%r13, %rcx\n"
        "\tmovl\t$48, %edx\n"
        "\tleaq\tmd_format_fixed(%rip), %r8\n"
        "\tmovq\t%r12, %r9\n"
        "\tmovq\t%rbx, %r10\n"
        "\tcall\tmd_format\n"
        "\ttestq\t%r12, %r12\n"
        "\tjnz\t4f\n"
        "\tmovq\t%r13, %rcx                # a whole number ends in \".0\"\n"
        "\tcall\t{strlen}\n"
        "\tmovw\t$0x302e, (%r13,%rax)      # \".0\"\n"
        "\tmovb\t$0, 2(%r13,%rax)\n"
        "4:\tmovq\t%r13, %rax\n"
        "\tjmp\t7f\n"
        "5:\tleaq\tmd_text_nan(%rip), %rax\n"
        "\tjmp\t7f\n"
        "6:\tleaq\tmd_text_inf(%rip), %rax\n"
        "\ttestq\t%rbx, %rbx\n"
        "\tjns\t7f\n"
        "\tleaq\tmd_text_negative_inf(%rip), %rax\n"
        "7:\tmovq\t-8(%rbp), %rbx\n"
        "\tmovq\t-16(%rbp), %r12\n"
        "\tmovq\t-24(%rbp), %r13\n"
        "\tleave\n"
        "\tret\n",
    [P_PRINT_FLOAT] =
        "# md_print_float(%rcx = value)\n"
        "md_print_float:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tsubq\t$32, %rsp\n"
        "\tcall\tmd_float_text\n"
        "\tmovq\t%rax, %rcx\n"
        "\tleave\n"
        "\tjmp\tmd_print_text\n",
    [P_ROUND_TO] =
        "# md_round_to(%rcx = value, %rdx = digits): round(value, digits). printf rounds the exact binary value to\n"
        "# the decimals, ties to even, as Python does; strtod reads the result back.\n"
        "md_round_to:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$456, %rsp                # 416 bytes for the decimals, above the shadow space\n"
        "\tcmpq\t$100, %rdx\n"
        "\tja\t2f                         # below 0 or above 100\n"
        "\tmovq\t%rcx, %rbx\n"
        "\tmovq\t%rcx, %rax\n"
        "\tbtrq\t$63, %rax\n"
        "\tmovabsq\t$0x7ff0000000000000, %r8\n"
        "\tcmpq\t%r8, %rax\n"
        "\tjae\t1f                        # inf and nan stay as they are\n"
        "\tmovq\t%rdx, %r9\n"
        "\tleaq\t32(%rsp), %rcx\n"
        "\tmovl\t$416, %edx\n"
        "\tleaq\tmd_format_fixed(%rip), %r8\n"
        "\tmovq\t%rbx, %r10\n"
        "\tcall\tmd_format\n"
        "\tleaq\t32(%rsp), %rcx\n"
        "\txorl\t%edx, %edx\n"
        "\tcall\t{strtod}\n"
        "\tmovq\t%xmm0, %rbx\n"
        "1:\tmovq\t%rbx, %rax\n"
        "\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n"
        "2:\tleaq\tmd_message_round(%rip), %rcx\n"
        "\tcall\tmd_failure\n",
    [P_LENGTH] =
        "# md_length(%rcx = text): len(), in code points: the bytes that don't continue a UTF-8 sequence\n"
        "md_length:\n"
        "\txorl\t%eax, %eax\n"
        "1:\tmovzbl\t(%rcx), %edx\n"
        "\ttestl\t%edx, %edx\n"
        "\tjz\t3f\n"
        "\tandl\t$0xc0, %edx\n"
        "\tcmpl\t$0x80, %edx\n"
        "\tje\t2f\n"
        "\tincq\t%rax\n"
        "2:\tincq\t%rcx\n"
        "\tjmp\t1b\n"
        "3:\tret\n",
    [P_UTF8_BYTE] =
        "md_utf8_byte:\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjs\t2f\n"
        "1:\tmovzbl\t(%rcx), %eax\n"
        "\ttestl\t%eax, %eax\n"
        "\tjz\t2f\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjz\t3f\n"
        "\tdecq\t%rdx\n"
        "\tincq\t%rcx\n"
        "\tjmp\t1b\n"
        "2:\tmovq\t$-1, %rax\n"
        "3:\tret\n",
    [P_UTF8_CHAR] =
        "md_utf8_char:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$40, %rsp\n"
        "\tmovq\t%rcx, %rbx\n"
        "\tmovl\t$5, %ecx\n"
        "\tcall\tmd_allocate\n"
        UTF8_CHAR_X86
        "\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n",
    [P_CONCAT] =
        "# md_concat(%rcx = left, %rdx = right): left + right, as new text\n"
        "md_concat:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tpushq\t%r12\n"
        "\tpushq\t%r13\n"
        "\tpushq\t%r14\n"
        "\tsubq\t$32, %rsp\n"
        "\tmovq\t%rcx, %rbx\n"
        "\tmovq\t%rdx, %r12\n"
        "\tcall\t{strlen}\n"
        "\tmovq\t%rax, %r13\n"
        "\tmovq\t%r12, %rcx\n"
        "\tcall\t{strlen}\n"
        "\tleaq\t1(%r13,%rax), %rcx\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %r14\n"
        "\tmovq\t%rax, %rcx\n"
        "\tmovq\t%rbx, %rdx\n"
        "\tcall\t{strcpy}\n"
        "\tleaq\t(%r14,%r13), %rcx\n"
        "\tmovq\t%r12, %rdx\n"
        "\tcall\t{strcpy}\n"
        "\tmovq\t%r14, %rax\n"
        "\taddq\t$32, %rsp\n"
        "\tpopq\t%r14\n"
        "\tpopq\t%r13\n"
        "\tpopq\t%r12\n"
        "\tpopq\t%rbx\n"
        "\tpopq\t%rbp\n"
        "\tret\n",
    [P_REPEAT] =
        "# md_repeat(%rcx = text, %rdx = count): text * count, as new text; a count below 1 gives \"\"\n"
        "md_repeat:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tpushq\t%r12\n"
        "\tpushq\t%r13\n"
        "\tpushq\t%r14\n"
        "\tsubq\t$32, %rsp\n"
        "\tmovq\t%rcx, %rbx\n"
        "\txorl\t%eax, %eax\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tcmovleq\t%rax, %rdx\n"
        "\tmovq\t%rdx, %r12\n"
        "\tcall\t{strlen}\n"
        "\tmovq\t%rax, %r13                # bytes in one copy\n"
        "\tmulq\t%r12\n"
        "\tjc\t3f\n"
        "\taddq\t$1, %rax\n"
        "\tjc\t3f\n"
        "\tmovq\t%rax, %rcx\n"
        "\tcall\tmd_allocate\n"
        "\tmovq\t%rax, %r14\n"
        "\tmovb\t$0, (%rax)\n"
        "\tmovq\t%rax, %rcx\n"
        "1:\ttestq\t%r12, %r12\n"
        "\tjz\t2f\n"
        "\tmovq\t%rbx, %rdx\n"
        "\tcall\t{strcpy}\n"
        "\tleaq\t(%rax,%r13), %rcx\n"
        "\tdecq\t%r12\n"
        "\tjmp\t1b\n"
        "2:\tmovq\t%r14, %rax\n"
        "\taddq\t$32, %rsp\n"
        "\tpopq\t%r14\n"
        "\tpopq\t%r13\n"
        "\tpopq\t%r12\n"
        "\tpopq\t%rbx\n"
        "\tpopq\t%rbp\n"
        "\tret\n"
        "3:\tleaq\tmd_message_long(%rip), %rcx\n"
        "\tcall\tmd_failure\n",
    [P_FLOOR_DIVIDE] =
        "# md_floor_divide(%rcx = a, %rdx = b): a // b, rounding down\n"
        "md_floor_divide:\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjz\t3f\n"
        "\tmovq\t%rdx, %r8\n"
        "\tcmpq\t$-1, %r8\n"
        "\tje\t2f\n"
        "\tmovq\t%rcx, %rax\n"
        "\tcqto\n"
        "\tidivq\t%r8                      # rounds toward zero; %rdx: the remainder, with the sign of a\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjz\t1f\n"
        "\txorq\t%r8, %rdx\n"
        "\tjns\t1f                        # the remainder has the sign of b\n"
        "\tdecq\t%rax\n"
        "1:\tret\n"
        "2:\tmovq\t%rcx, %rax              # a // -1 is -a, which wraps for the smallest int\n"
        "\tnegq\t%rax\n"
        "\tret\n"
        "3:\tleaq\tmd_message_divide(%rip), %rcx\n"
        "\tjmp\tmd_failure\n",
    [P_MODULO] =
        "# md_modulo(%rcx = a, %rdx = b): a % b, with the sign of b\n"
        "md_modulo:\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjz\t3f\n"
        "\tmovq\t%rdx, %r8\n"
        "\tcmpq\t$-1, %r8\n"
        "\tje\t2f\n"
        "\tmovq\t%rcx, %rax\n"
        "\tcqto\n"
        "\tidivq\t%r8                      # %rdx: the remainder, with the sign of a\n"
        "\tmovq\t%rdx, %rax\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjz\t1f\n"
        "\txorq\t%r8, %rdx\n"
        "\tjns\t1f\n"
        "\taddq\t%r8, %rax\n"
        "1:\tret\n"
        "2:\txorl\t%eax, %eax              # a % -1 is 0\n"
        "\tret\n"
        "3:\tleaq\tmd_message_modulo(%rip), %rcx\n"
        "\tjmp\tmd_failure\n",
    [P_POWER] =
        "# md_power(%rcx = base, %rdx = exponent): base ** exponent by repeated squaring, wrapping as ints do\n"
        "md_power:\n"
        "\ttestq\t%rdx, %rdx\n"
        "\tjs\t3f\n"
        "\tmovl\t$1, %eax\n"
        "1:\ttestq\t%rdx, %rdx\n"
        "\tjz\t2f\n"
        "\ttestq\t$1, %rdx\n"
        "\tjz\t4f\n"
        "\timulq\t%rcx, %rax\n"
        "4:\tshrq\t$1, %rdx\n"
        "\timulq\t%rcx, %rcx\n"
        "\tjmp\t1b\n"
        "2:\tret\n"
        "3:\tleaq\tmd_message_power(%rip), %rcx\n"
        "\tjmp\tmd_failure\n",
    [P_FLOAT_DIVIDE] =
        "# md_float_divide(%rcx = a, %rdx = b): a / b\n"
        "md_float_divide:\n"
        "\tmovq\t%rdx, %xmm1\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm1\n"
        "\tjp\t1f\n"
        "\tje\t2f\n"
        "1:\tmovq\t%rcx, %xmm0\n"
        "\tdivsd\t%xmm1, %xmm0\n"
        "\tmovq\t%xmm0, %rax\n"
        "\tret\n"
        "2:\tleaq\tmd_message_float_divide(%rip), %rcx\n"
        "\tjmp\tmd_failure\n",
    [P_FLOAT_FLOOR] =
        "# md_float_floor(%rcx = a, %rdx = b): a // b for floats, as Python computes it from fmod\n"
        "md_float_floor:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx                     # a\n"
        "\tpushq\t%r12                     # b\n"
        "\tsubq\t$48, %rsp                 # -24(%rbp): the quotient, above the shadow space\n"
        "\tmovq\t%rdx, %xmm1\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm1\n"
        "\tjp\t1f\n"
        "\tje\t6f\n"
        "1:\tmovq\t%rcx, %rbx\n"
        "\tmovq\t%rdx, %r12\n"
        "\tmovq\t%rcx, %xmm0\n"
        "\tcall\t{fmod}                   # %xmm0: the remainder\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\tsubsd\t%xmm0, %xmm1\n"
        "\tmovq\t%r12, %xmm2\n"
        "\tdivsd\t%xmm2, %xmm1             # %xmm1: the quotient\n"
        "\txorpd\t%xmm3, %xmm3\n"
        "\tucomisd\t%xmm3, %xmm0\n"
        "\tjp\t7f\n"
        "\tje\t2f\n"
        "7:\tmovq\t%xmm0, %rax\n"
        "\txorq\t%r12, %rax\n"
        "\tjns\t2f                        # the remainder has the sign of b\n"
        "\tsubsd\tmd_float_one(%rip), %xmm1\n"
        "2:\tucomisd\t%xmm3, %xmm1\n"
        "\tjp\t3f\n"
        "\tjne\t3f\n"
        "\tmovq\t%rbx, %xmm0               # a zero quotient takes the sign of a / b\n"
        "\tdivsd\t%xmm2, %xmm0\n"
        "\tmovq\t%xmm0, %rax\n"
        "\tmovabsq\t$0x8000000000000000, %rcx\n"
        "\tandq\t%rcx, %rax\n"
        "\tjmp\t5f\n"
        "3:\tmovsd\t%xmm1, -24(%rbp)\n"
        "\tmovapd\t%xmm1, %xmm0\n"
        "\tcall\t{floor}\n"
        "\tmovsd\t-24(%rbp), %xmm1\n"
        "\tsubsd\t%xmm0, %xmm1\n"
        "\tucomisd\tmd_float_half(%rip), %xmm1\n"
        "\tjbe\t4f\n"
        "\taddsd\tmd_float_one(%rip), %xmm0\n"
        "4:\tmovq\t%xmm0, %rax\n"
        "5:\tmovq\t-8(%rbp), %rbx\n"
        "\tmovq\t-16(%rbp), %r12\n"
        "\tleave\n"
        "\tret\n"
        "6:\tleaq\tmd_message_float_floor(%rip), %rcx\n"
        "\tcall\tmd_failure\n",
    [P_FLOAT_MODULO] =
        "# md_float_modulo(%rcx = a, %rdx = b): a % b for floats, with the sign of b\n"
        "md_float_modulo:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tpushq\t%rbx\n"
        "\tsubq\t$40, %rsp\n"
        "\tmovq\t%rdx, %xmm1\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm1\n"
        "\tjp\t1f\n"
        "\tje\t4f\n"
        "1:\tmovq\t%rdx, %rbx\n"
        "\tmovq\t%rcx, %xmm0\n"
        "\tcall\t{fmod}\n"
        "\tmovq\t%xmm0, %rax\n"
        "\txorpd\t%xmm2, %xmm2\n"
        "\tucomisd\t%xmm2, %xmm0\n"
        "\tjp\t2f\n"
        "\tjne\t2f\n"
        "\tmovabsq\t$0x8000000000000000, %rax  # a zero takes the sign of b\n"
        "\tandq\t%rbx, %rax\n"
        "\tjmp\t3f\n"
        "2:\tmovq\t%rax, %rcx\n"
        "\txorq\t%rbx, %rcx\n"
        "\tjns\t3f                        # the remainder has the sign of b\n"
        "\tmovq\t%rbx, %xmm1\n"
        "\taddsd\t%xmm1, %xmm0\n"
        "\tmovq\t%xmm0, %rax\n"
        "3:\tmovq\t-8(%rbp), %rbx\n"
        "\tleave\n"
        "\tret\n"
        "4:\tleaq\tmd_message_float_modulo(%rip), %rcx\n"
        "\tcall\tmd_failure\n",
    [P_ROUND_INT] =
        "# md_round_int(%rcx = value): round(): the nearest int, ties to even; nan and values outside the int\n"
        "# range fail\n"
        "md_round_int:\n"
        "\tpushq\t%rbp\n"
        "\tmovq\t%rsp, %rbp\n"
        "\tsubq\t$32, %rsp\n"
        "\tmovq\t%rcx, %xmm0\n"
        "\tcall\t{nearbyint}              # ties to even in the default rounding mode\n"
        "\tucomisd\tmd_float_lowest_int(%rip), %xmm0\n"
        "\tjb\t1f                         # also nan\n"
        "\tucomisd\tmd_float_int_limit(%rip), %xmm0\n"
        "\tjae\t1f\n"
        "\tcvttsd2siq\t%xmm0, %rax\n"
        "\tleave\n"
        "\tret\n"
        "1:\tleaq\tmd_message_round_int(%rip), %rcx\n"
        "\tcall\tmd_failure\n",
    [P_RANGE_STEP] =
        "# md_range_step(%rcx = step): a range's step, which can't be zero\n"
        "md_range_step:\n"
        "\ttestq\t%rcx, %rcx\n"
        "\tjz\t1f\n"
        "\tmovq\t%rcx, %rax\n"
        "\tret\n"
        "1:\tleaq\tmd_message_range(%rip), %rcx\n"
        "\tjmp\tmd_failure\n",
    [P_NUDGE_DIGIT] =
        "# md_nudge_digit(%rcx = %.*e text, %edx = step, 1 or -1): moves the text's last digit by the step,\n"
        "# carrying, and returns %rax = 1, or 0 when that leaves the form (a carry out of the first digit, or a\n"
        "# leading zero)\n"
        "md_nudge_digit:\n"
        "\tmovq\t%rcx, %r8                # the first digit: after a sign\n"
        "\tmovzbl\t(%r8), %eax\n"
        "\tcmpl\t$45, %eax                # '-'\n"
        "\tjne\t1f\n"
        "\tincq\t%r8\n"
        "1:\tmovq\t%r8, %r9                # find the 'e'\n"
        "2:\tmovzbl\t(%r9), %eax\n"
        "\tcmpl\t$101, %eax               # 'e'\n"
        "\tje\t3f\n"
        "\tincq\t%r9\n"
        "\tjmp\t2b\n"
        "3:\tdecq\t%r9                      # the digit to move\n"
        "\tcmpq\t%r8, %r9\n"
        "\tjb\t6f                         # carried out of the first digit\n"
        "\tmovzbl\t(%r9), %eax\n"
        "\tcmpl\t$46, %eax                # '.'\n"
        "\tje\t3b\n"
        "\taddl\t%edx, %eax\n"
        "\tcmpl\t$48, %eax\n"
        "\tjl\t4f                         # below '0': '9', and borrow\n"
        "\tcmpl\t$58, %eax\n"
        "\tjge\t5f                        # above '9': '0', and carry\n"
        "\tmovb\t%al, (%r9)\n"
        "\tmovzbl\t(%r8), %eax\n"
        "\tcmpl\t$48, %eax                # a leading zero leaves the form\n"
        "\tje\t6f\n"
        "\tmovl\t$1, %eax\n"
        "\tret\n"
        "4:\tmovb\t$57, (%r9)\n"
        "\tjmp\t3b\n"
        "5:\tmovb\t$48, (%r9)\n"
        "\tjmp\t3b\n"
        "6:\txorl\t%eax, %eax\n"
        "\tret\n",
};

/* ---------------------------------------------------------------- the emitter */

typedef struct {
    char *text;
    size_t size, capacity;
} Buffer;

static bool buffer_write(void *context, const char *text, size_t size) {
    Buffer *buffer = context;
    if (buffer->size + size + 1 > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 4096;
        while (capacity < buffer->size + size + 1) capacity *= 2;
        char *grown = realloc(buffer->text, capacity);
        if (!grown) return false;
        buffer->text = grown;
        buffer->capacity = capacity;
    }
    memcpy(buffer->text + buffer->size, text, size);
    buffer->size += size;
    buffer->text[buffer->size] = '\0';
    return true;
}

typedef struct {
    Emitter base;
    bool x86, macho, coff;
    bool win64;             /* x86-64 Windows: Microsoft's calling convention, written for MASM */
    char imports[32][24];   /* the C library functions a Windows file names in IMPORT or EXTERN */
    size_t import_count;
    const char *comment;    /* "//" or "#" */
    const char *local;      /* the prefix of assembler-local labels: "L" or ".L" */
    bool needs[P_COUNT];
    bool *constant;         /* the variables Constants defines, kept in memory */
    /* The function being written. */
    const MdFunction *function;
    size_t *slot_of;        /* a variable's stack slot + 1, or 0 */
    size_t *temp_of;        /* the slot + 1 of the intermediate value at each depth */
    size_t temp_capacity;
    size_t slots, outgoing; /* slots used; stack-argument slots at the bottom of the frame */
    size_t next_label;
    size_t loop_top, loop_end, return_label;
    /* Translating to MASM. */
    bool masm_code;         /* in the code section, where labels end in a colon */
    size_t masm_labels[10]; /* the numeric labels 0: to 9: defined so far */
} Asm;

static const char *const ARM64_ARGUMENTS[] = {"x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7"};
static const char *const X86_ARGUMENTS[] = {"%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9"};
static const char *const WIN64_ARGUMENTS[] = {"%rcx", "%rdx", "%r8", "%r9"};

static size_t register_arguments(const Asm *a) {
    return a->win64 ? 4 : a->x86 ? 6 : 8;
}

static const char *argument_register(const Asm *a, size_t index) {
    return a->win64 ? WIN64_ARGUMENTS[index] : a->x86 ? X86_ARGUMENTS[index] : ARM64_ARGUMENTS[index];
}

/* The bytes below a call's stack arguments that the callee may use: Microsoft's x64 convention reserves 32 for
 * the four register arguments. */
static size_t shadow_space(const Asm *a) {
    return a->win64 ? 32 : 0;
}

static const char *acc(const Asm *a) {
    return a->x86 ? "%rax" : "x0";
}

static const char *other(const Asm *a) {
    return a->x86 ? "%rcx" : "x1";
}

static void remember_import(Asm *a, const char *name) {
    for (size_t i = 0; i < a->import_count; ++i) {
        if (strcmp(a->imports[i], name) == 0) return;
    }
    if (a->import_count < sizeof(a->imports) / sizeof(a->imports[0]) && strlen(name) < sizeof(a->imports[0])) {
        strcpy(a->imports[a->import_count++], name);
    } else {
        a->base.ok = false;
    }
}

/* Writes one line, expanding `{name}` into a C function's symbol and ADDRESS into the instructions that load an
 * address. */
static void line_text(Asm *a, const char *source) {
    Emitter *out = &a->base;
    /* x86 assemblers take '#' for a comment; the shared data lines use "//". */
    char text[512];
    size_t length = strlen(source);
    if (length >= sizeof(text)) {
        out->ok = false;
        return;
    }
    memcpy(text, source, length + 1);
    if (a->x86) {
        bool quoted_text = false;
        for (char *c = text; *c; ++c) {
            if (*c == '"' && (c == text || c[-1] != '\\')) quoted_text = !quoted_text;
            if (!quoted_text && c[0] == '/' && c[1] == '/') {
                memmove(c, c + 1, strlen(c));
                *c = '#';
                break;
            }
        }
    }
    const char *address = strstr(text, "\tADDRESS\t");
    if (address) {
        char reg[16], label[96];
        if (sscanf(address + 9, "%15[^,], %95s", reg, label) != 2) {
            out->ok = false;
            return;
        }
        char prefix[16];
        size_t size = (size_t)(address - text);
        if (size >= sizeof(prefix)) {
            out->ok = false;
            return;
        }
        memcpy(prefix, text, size);
        prefix[size] = '\0';
        put(out, prefix);
        if (a->x86) putf(out, "\tleaq\t%s(%%rip), %s\n", label, reg);
        else if (a->macho) putf(out, "\tadrp\t%s, %s@PAGE\n\tadd\t%s, %s, %s@PAGEOFF\n", reg, label, reg, reg, label);
        else if (a->coff) putf(out, "\tadrp\t%s, %s\n\tadd\t%s, %s, %s\n", reg, label, reg, reg, label);
        else putf(out, "\tadrp\t%s, %s\n\tadd\t%s, %s, :lo12:%s\n", reg, label, reg, reg, label);
        return;
    }
    if (strcmp(text, "TEXT") == 0) {
        put(out, "\t.text\n");
        return;
    }
    if (strcmp(text, "DATA") == 0) {
        put(out, "\t.data\n");
        return;
    }
    if (strcmp(text, "RODATA") == 0) {
        put(out, a->macho ? "\t.section\t__TEXT,__const\n" : a->coff ? "\t.section\t.rdata,\"dr\"\n" : "\t.section\t.rodata\n");
        return;
    }
    for (const char *p = text; *p && out->ok;) {
        const char *open = strchr(p, '{');
        const char *close = open ? strchr(open, '}') : NULL;
        if (!close) {
            put(out, p);
            break;
        }
        char piece[256];
        size_t size = (size_t)(open - p);
        if (size >= sizeof(piece)) {
            out->ok = false;
            return;
        }
        memcpy(piece, p, size);
        piece[size] = '\0';
        put(out, piece);
        size = (size_t)(close - open - 1);
        if (size >= 64) {
            out->ok = false;
            return;
        }
        memcpy(piece, open + 1, size);
        piece[size] = '\0';
        putf(out, "%s%s%s", a->macho ? "_" : "", piece, a->x86 && !a->macho && !a->coff ? "@PLT" : "");
        if (a->coff) remember_import(a, piece);
        p = close + 1;
    }
    put(out, "\n");
}

static void runtime_text(Asm *a, const char *text) {
    char line[512];
    while (*text && a->base.ok) {
        const char *end = strchr(text, '\n');
        size_t size = end ? (size_t)(end - text) : strlen(text);
        if (size >= sizeof(line)) {
            a->base.ok = false;
            return;
        }
        memcpy(line, text, size);
        line[size] = '\0';
        line_text(a, line);
        text += size + (end ? 1 : 0);
    }
}

/* One instruction: "\t" + the formatted text + an optional comment. */
#if defined(__GNUC__)
__attribute__((format(printf, 3, 4)))
#endif
static void ins(Asm *a, const char *note, const char *format, ...) {
    char text[256];
    va_list arguments;
    va_start(arguments, format);
    int size = vsnprintf(text + 1, sizeof(text) - 1, format, arguments);
    va_end(arguments);
    if (size < 0 || (size_t)size >= sizeof(text) - 1) {
        a->base.ok = false;
        return;
    }
    text[0] = '\t';
    if (note && *note) {
        size_t used = strlen(text);
        size_t pad = used < 32 ? 32 - used : 1;
        if (used + pad + strlen(a->comment) + strlen(note) + 2 >= sizeof(text)) {
            a->base.ok = false;
            return;
        }
        memset(text + used, ' ', pad);
        snprintf(text + used + pad, sizeof(text) - used - pad, "%s %s", a->comment, note);
    }
    line_text(a, text);
}

static void label(Asm *a, size_t number, const char *kind) {
    putf(&a->base, "%s%s_%zu:\n", a->local, kind, number);
}

static void branch(Asm *a, const char *arm64, const char *x86, size_t number, const char *kind) {
    if (a->x86) ins(a, NULL, "%s\t%s%s_%zu", x86, a->local, kind, number);
    else ins(a, NULL, "%s\t%s%s_%zu", arm64, a->local, kind, number);
}


/* ---------------------------------------------------------------- frame slots */

static size_t slot_offset(const Asm *a, size_t slot) {
    return 8 * (a->outgoing + slot);
}

static size_t variable_slot(Asm *a, size_t variable) {
    if (!a->slot_of[variable]) a->slot_of[variable] = ++a->slots;
    return a->slot_of[variable] - 1;
}

static size_t temp_slot(Asm *a, size_t depth) {
    if (depth >= a->temp_capacity) {
        size_t capacity = a->temp_capacity ? a->temp_capacity * 2 : 16;
        while (capacity <= depth) capacity *= 2;
        size_t *grown = realloc(a->temp_of, capacity * sizeof(*grown));
        if (!grown) {
            a->base.ok = false;
            return 0;
        }
        memset(grown + a->temp_capacity, 0, (capacity - a->temp_capacity) * sizeof(*grown));
        a->temp_of = grown;
        a->temp_capacity = capacity;
    }
    if (!a->temp_of[depth]) a->temp_of[depth] = ++a->slots;
    return a->temp_of[depth] - 1;
}

static size_t extra_slot(Asm *a) {
    return a->slots++;
}

static void load_slot(Asm *a, const char *reg, size_t slot, const char *note) {
    if (a->x86) ins(a, note, "movq\t%zu(%%rsp), %s", slot_offset(a, slot), reg);
    else ins(a, note, "ldr\t%s, [sp, #%zu]", reg, slot_offset(a, slot));
}

static void store_slot(Asm *a, const char *reg, size_t slot, const char *note) {
    if (a->x86) ins(a, note, "movq\t%s, %zu(%%rsp)", reg, slot_offset(a, slot));
    else ins(a, note, "str\t%s, [sp, #%zu]", reg, slot_offset(a, slot));
}

static const char *variable_note(const Asm *a, size_t variable) {
    const char *name = a->base.program->variables[variable].name;
    return *name >= '0' && *name <= '9' ? "a value in a comparison chain" : name;
}

static void global_name(Asm *a, char *buffer, size_t size, size_t variable) {
    snprintf(buffer, size, "md_constant_%s", a->base.program->variables[variable].name);
}

static void load_variable(Asm *a, const char *reg, size_t variable) {
    if (a->constant[variable]) {
        char name[96];
        global_name(a, name, sizeof(name), variable);
        if (a->x86) {
            ins(a, NULL, "movq\t%s(%%rip), %s", name, reg);
        } else {
            ins(a, NULL, "ADDRESS\tx9, %s", name);
            ins(a, NULL, "ldr\t%s, [x9]", reg);
        }
        return;
    }
    load_slot(a, reg, variable_slot(a, variable), variable_note(a, variable));
}

static void store_variable(Asm *a, size_t variable) {
    if (a->constant[variable]) {
        char name[96];
        global_name(a, name, sizeof(name), variable);
        if (a->x86) {
            ins(a, NULL, "movq\t%%rax, %s(%%rip)", name);
        } else {
            ins(a, NULL, "ADDRESS\tx9, %s", name);
            ins(a, NULL, "str\tx0, [x9]");
        }
        return;
    }
    store_slot(a, acc(a), variable_slot(a, variable), variable_note(a, variable));
}

static void load_integer(Asm *a, const char *reg, int64_t value, const char *note) {
    char decimal[64];
    const char *given = note;
    if (!note) {
        snprintf(decimal, sizeof(decimal), "%" PRId64, value);
        note = decimal;
    }
    if (a->x86) {
        if (value >= INT32_MIN && value <= INT32_MAX) ins(a, given, "movq\t$%" PRId64 ", %s", value, reg);
        else ins(a, note, "movabsq\t$%" PRId64 ", %s", value, reg);
        return;
    }
    if (value >= -65535 && value <= 65535) {
        ins(a, given, "mov\t%s, #%" PRId64, reg, value);
        return;
    }
    uint64_t bits = (uint64_t)value;
    bool first = true;
    for (unsigned shift = 0; shift < 64; shift += 16) {
        unsigned chunk = (unsigned)((bits >> shift) & 0xFFFF);
        if (!chunk && !(first && shift == 48)) continue;
        if (first) ins(a, note, "movz\t%s, #0x%x, lsl #%u", reg, chunk, shift);
        else ins(a, NULL, "movk\t%s, #0x%x, lsl #%u", reg, chunk, shift);
        first = false;
    }
}

static void move(Asm *a, const char *to, const char *from) {
    if (strcmp(to, from) == 0) return;
    if (a->x86) ins(a, NULL, "movq\t%s, %s", from, to);
    else ins(a, NULL, "mov\t%s, %s", to, from);
}

static void call(Asm *a, const char *target) {
    if (a->x86) ins(a, NULL, "call\t%s", target);
    else ins(a, NULL, "bl\t%s", target);
}

static void need(Asm *a, Piece piece) {
    if (a->needs[piece]) return;
    a->needs[piece] = true;
    for (size_t i = 0; i < PIECES[piece].need_count; ++i) need(a, PIECES[piece].needs[i]);
}

/* Calls a runtime piece with the accumulator (and the other register) as its arguments. */
static void runtime_call(Asm *a, Piece piece, const char *name, bool two) {
    need(a, piece);
    if (a->x86) {
        if (two) move(a, argument_register(a, 1), "%rcx");
        move(a, argument_register(a, 0), "%rax");
    }
    call(a, name);
}

/* ---------------------------------------------------------------- expressions */

static void expression(Asm *a, size_t index, size_t depth);

static bool simple(const MdProgram *program, size_t index) {
    switch (program->expressions[index].kind) {
    case MD_INTEGER: case MD_BOOLEAN: case MD_FLOAT_LITERAL: case MD_STRING: case MD_VARIABLE: return true;
    default: return false;
    }
}

static void text_label(Asm *a, char *buffer, size_t size, size_t index) {
    (void)a;
    snprintf(buffer, size, "md_text_%zu", index);
}

/* The shortest decimal that reads back as the same double, for a comment. */
static void float_literal_text(char *text, size_t size, double value) {
    for (int precision = 1; precision <= 17; ++precision) {
        snprintf(text, size, "%.*g", precision, value);
        if (strtod(text, NULL) == value) break;
    }
    if (!strpbrk(text, ".en") && strlen(text) + 3 <= size) strcat(text, ".0");
}

/* Loads a literal or a variable into a register. */
static void load_simple(Asm *a, const char *reg, size_t index) {
    const MdExpr *expr = &a->base.program->expressions[index];
    switch (expr->kind) {
    case MD_INTEGER: load_integer(a, reg, expr->value.integer, NULL); break;
    case MD_BOOLEAN: load_integer(a, reg, expr->value.boolean, expr->value.boolean ? "True" : "False"); break;
    case MD_FLOAT_LITERAL: {
        int64_t bits;
        memcpy(&bits, &expr->value.floating, sizeof(bits));
        char note[48];
        float_literal_text(note, sizeof(note), expr->value.floating);
        load_integer(a, reg, bits, note);
        break;
    }
    case MD_STRING: {
        char name[48];
        text_label(a, name, sizeof(name), index);
        ins(a, NULL, "ADDRESS\t%s, %s", reg, name);
        break;
    }
    case MD_VARIABLE: load_variable(a, reg, expr->value.variable); break;
    default: a->base.ok = false; break;
    }
}

/* Evaluates left into the accumulator and right into the other register. */
static void pair(Asm *a, size_t left, size_t right, size_t depth) {
    expression(a, left, depth);
    if (simple(a->base.program, right)) {
        load_simple(a, other(a), right);
        return;
    }
    size_t slot = temp_slot(a, depth);
    store_slot(a, acc(a), slot, NULL);
    expression(a, right, depth + 1);
    move(a, other(a), acc(a));
    load_slot(a, acc(a), slot, NULL);
}

static void to_float_registers(Asm *a) {
    if (a->x86) {
        ins(a, NULL, "movq\t%%rax, %%xmm0");
        ins(a, NULL, "movq\t%%rcx, %%xmm1");
    } else {
        ins(a, NULL, "fmov\td0, x0");
        ins(a, NULL, "fmov\td1, x1");
    }
}

static void float_arithmetic(Asm *a, MdExprKind kind) {
    to_float_registers(a);
    const char *x86 = kind == MD_ADD ? "addsd" : kind == MD_SUBTRACT ? "subsd" : "mulsd";
    const char *arm64 = kind == MD_ADD ? "fadd" : kind == MD_SUBTRACT ? "fsub" : "fmul";
    if (a->x86) {
        ins(a, NULL, "%s\t%%xmm1, %%xmm0", x86);
        ins(a, NULL, "movq\t%%xmm0, %%rax");
    } else {
        ins(a, NULL, "%s\td0, d0, d1", arm64);
        ins(a, NULL, "fmov\tx0, d0");
    }
}

/* Compares the accumulator (left) with the other register (right) and leaves 0 or 1. */
static void compare(Asm *a, MdExprKind kind, MdType type) {
    static const char *const ARM64_INT[] = {"eq", "ne", "lt", "le", "gt", "ge"};
    static const char *const X86_INT[] = {"e", "ne", "l", "le", "g", "ge"};
    static const char *const ARM64_FLOAT[] = {"eq", "ne", "mi", "ls", "gt", "ge"};
    int which = kind - MD_EQUAL;
    if (type == MD_TEXT) {
        if (a->x86) {
            move(a, argument_register(a, 1), "%rcx");
            move(a, argument_register(a, 0), "%rax");
            ins(a, NULL, "call\t{strcmp}");
            ins(a, NULL, "cmpl\t$0, %%eax");
            ins(a, NULL, "set%s\t%%al", X86_INT[which]);
            ins(a, NULL, "movzbl\t%%al, %%eax");
        } else {
            ins(a, NULL, "bl\t{strcmp}");
            ins(a, NULL, "cmp\tw0, #0");
            ins(a, NULL, "cset\tx0, %s", ARM64_INT[which]);
        }
        return;
    }
    if (type != MD_FLOAT) {
        if (a->x86) {
            ins(a, NULL, "cmpq\t%%rcx, %%rax");
            ins(a, NULL, "set%s\t%%al", X86_INT[which]);
            ins(a, NULL, "movzbl\t%%al, %%eax");
        } else {
            ins(a, NULL, "cmp\tx0, x1");
            ins(a, NULL, "cset\tx0, %s", ARM64_INT[which]);
        }
        return;
    }
    to_float_registers(a);
    if (!a->x86) {
        /* mi, ls, gt and ge are false when either side is nan, as Python's comparisons are. */
        ins(a, NULL, "fcmp\td0, d1");
        ins(a, NULL, "cset\tx0, %s", ARM64_FLOAT[which]);
        return;
    }
    /* ucomisd sets the parity flag when either side is nan; above and above-or-equal are false then. */
    switch (kind) {
    case MD_EQUAL: case MD_NOT_EQUAL:
        ins(a, NULL, "ucomisd\t%%xmm1, %%xmm0");
        ins(a, NULL, kind == MD_EQUAL ? "sete\t%%al" : "setne\t%%al");
        ins(a, NULL, kind == MD_EQUAL ? "setnp\t%%cl" : "setp\t%%cl");
        ins(a, NULL, kind == MD_EQUAL ? "andb\t%%cl, %%al" : "orb\t%%cl, %%al");
        break;
    case MD_GREATER: case MD_GREATER_EQUAL:
        ins(a, NULL, "ucomisd\t%%xmm1, %%xmm0");
        ins(a, NULL, kind == MD_GREATER ? "seta\t%%al" : "setae\t%%al");
        break;
    default:
        ins(a, NULL, "ucomisd\t%%xmm0, %%xmm1");
        ins(a, NULL, kind == MD_LESS ? "seta\t%%al" : "setae\t%%al");
        break;
    }
    ins(a, NULL, "movzbl\t%%al, %%eax");
}

static void minimum_maximum(Asm *a, bool minimum, MdType type) {
    if (type == MD_FLOAT) {
        to_float_registers(a);
        if (a->x86) {
            /* min(a, b) is b when b < a; max(a, b) is b when b > a; a otherwise, nan included. */
            ins(a, NULL, minimum ? "ucomisd\t%%xmm1, %%xmm0" : "ucomisd\t%%xmm0, %%xmm1");
            ins(a, NULL, "cmovaq\t%%rcx, %%rax");
        } else {
            ins(a, NULL, "fcmp\td1, d0");
            ins(a, NULL, "csel\tx0, x1, x0, %s", minimum ? "mi" : "gt");
        }
        return;
    }
    if (a->x86) {
        ins(a, NULL, "cmpq\t%%rax, %%rcx");
        ins(a, NULL, minimum ? "cmovlq\t%%rcx, %%rax" : "cmovgq\t%%rcx, %%rax");
    } else {
        ins(a, NULL, "cmp\tx1, x0");
        ins(a, NULL, "csel\tx0, x1, x0, %s", minimum ? "lt" : "gt");
    }
}

static void call_function(Asm *a, const MdExpr *expr, size_t depth) {
    const MdProgram *program = a->base.program;
    /* Arguments that compute something go to slots first, in order; then every argument goes to its register or
     * its stack slot. */
    size_t i = 0;
    for (size_t arg = expr->value.call.first_argument; arg != SIZE_MAX; arg = program->arguments[arg].next, ++i) {
        size_t value = program->arguments[arg].expression;
        if (simple(program, value)) continue;
        expression(a, value, depth + i);
        store_slot(a, acc(a), temp_slot(a, depth + i), NULL);
    }
    i = 0;
    for (size_t arg = expr->value.call.first_argument; arg != SIZE_MAX; arg = program->arguments[arg].next, ++i) {
        size_t value = program->arguments[arg].expression;
        bool in_register = i < register_arguments(a);
        const char *reg = in_register ? argument_register(a, i) : a->x86 ? "%rax" : "x9";
        if (simple(program, value)) load_simple(a, reg, value);
        else load_slot(a, reg, temp_slot(a, depth + i), NULL);
        if (!in_register) {
            size_t offset = shadow_space(a) + 8 * (i - register_arguments(a));
            if (a->x86) ins(a, "an argument passed on the stack", "movq\t%%rax, %zu(%%rsp)", offset);
            else ins(a, "an argument passed on the stack", "str\tx9, [sp, #%zu]", offset);
        }
    }
    char name[96];
    snprintf(name, sizeof(name), "md_function_%s", program->functions[expr->value.call.function].name);
    call(a, name);
}

static void expression(Asm *a, size_t index, size_t depth) {
    const MdProgram *program = a->base.program;
    const MdExpr *expr = &program->expressions[index];
    size_t left = expr->value.operands.left, right = expr->value.operands.right;
    MdType operand = expr->kind >= MD_NEGATE && expr->kind != MD_FLOAT_LITERAL && expr->kind != MD_CALL &&
        expr->kind != MD_BIND ? program->expressions[left].type : expr->type;
    if (simple(program, index)) {
        load_simple(a, acc(a), index);
        return;
    }
    switch (expr->kind) {
    case MD_NEGATE:
        expression(a, left, depth);
        if (expr->type == MD_FLOAT) {
            if (a->x86) ins(a, "flip the sign bit", "btcq\t$63, %%rax");
            else ins(a, "flip the sign bit", "eor\tx0, x0, #0x8000000000000000");
        } else if (a->x86) {
            ins(a, NULL, "negq\t%%rax");
        } else {
            ins(a, NULL, "neg\tx0, x0");
        }
        return;
    case MD_NOT:
        expression(a, left, depth);
        if (a->x86) ins(a, NULL, "xorq\t$1, %%rax");
        else ins(a, NULL, "eor\tx0, x0, #1");
        return;
    case MD_AND: case MD_OR: {
        size_t skip = a->next_label++;
        expression(a, left, depth);
        if (a->x86) {
            ins(a, NULL, "testq\t%%rax, %%rax");
            branch(a, "", expr->kind == MD_AND ? "je" : "jne", skip, "skip");
        } else {
            branch(a, expr->kind == MD_AND ? "cbz\tx0," : "cbnz\tx0,", "", skip, "skip");
        }
        expression(a, right, depth);
        label(a, skip, "skip");
        return;
    }
    case MD_BIND:
        expression(a, expr->value.binding.initializer, depth);
        store_variable(a, expr->value.binding.variable);
        expression(a, expr->value.binding.body, depth);
        return;
    case MD_CALL:
        call_function(a, expr, depth);
        return;
    case MD_TO_FLOAT:
        expression(a, left, depth);
        if (a->x86) {
            ins(a, NULL, "cvtsi2sdq\t%%rax, %%xmm0");
            ins(a, NULL, "movq\t%%xmm0, %%rax");
        } else {
            ins(a, NULL, "scvtf\td0, x0");
            ins(a, NULL, "fmov\tx0, d0");
        }
        return;
    case MD_TO_TEXT:
        expression(a, left, depth);
        if (operand == MD_INT) runtime_call(a, P_INT_TEXT, "md_int_text", false);
        else if (operand == MD_FLOAT) runtime_call(a, P_FLOAT_TEXT, "md_float_text", false);
        else if (operand == MD_BOOL) runtime_call(a, P_BOOL_TEXT, "md_bool_text", false);
        return;
    case MD_FAILURE:
        expression(a, left, depth);
        runtime_call(a, P_FAILURE, "md_failure", false);
        return;
    case MD_UTF8_CHAR:
        expression(a, left, depth);
        runtime_call(a, P_UTF8_CHAR, "md_utf8_char", false);
        return;
    case MD_LENGTH:
        expression(a, left, depth);
        runtime_call(a, P_LENGTH, "md_length", false);
        return;
    case MD_ROUND_INT:
        expression(a, left, depth);
        runtime_call(a, P_ROUND_INT, "md_round_int", false);
        return;
    case MD_ABS:
        expression(a, left, depth);
        if (expr->type == MD_FLOAT) {
            if (a->x86) ins(a, "clear the sign bit", "btrq\t$63, %%rax");
            else ins(a, "clear the sign bit", "and\tx0, x0, #0x7fffffffffffffff");
        } else if (a->x86) {
            ins(a, NULL, "movq\t%%rax, %%rcx");
            ins(a, NULL, "negq\t%%rax");
            ins(a, NULL, "cmovsq\t%%rcx, %%rax");
        } else {
            ins(a, NULL, "cmp\tx0, #0");
            ins(a, NULL, "cneg\tx0, x0, lt");
        }
        return;
    default:
        break;
    }
    pair(a, left, right, depth);
    switch (expr->kind) {
    case MD_ADD: case MD_SUBTRACT: case MD_MULTIPLY:
        if (expr->type == MD_FLOAT) {
            float_arithmetic(a, expr->kind);
        } else if (a->x86) {
            ins(a, NULL, "%s\t%%rcx, %%rax", expr->kind == MD_ADD ? "addq" : expr->kind == MD_SUBTRACT ? "subq" : "imulq");
        } else {
            ins(a, NULL, "%s\tx0, x0, x1", expr->kind == MD_ADD ? "add" : expr->kind == MD_SUBTRACT ? "sub" : "mul");
        }
        return;
    case MD_EQUAL: case MD_NOT_EQUAL: case MD_LESS: case MD_LESS_EQUAL: case MD_GREATER: case MD_GREATER_EQUAL:
        compare(a, expr->kind, operand);
        return;
    case MD_MIN: case MD_MAX:
        minimum_maximum(a, expr->kind == MD_MIN, expr->type);
        return;
    case MD_FLOOR_DIVIDE:
        if (expr->type == MD_FLOAT) runtime_call(a, P_FLOAT_FLOOR, "md_float_floor", true);
        else runtime_call(a, P_FLOOR_DIVIDE, "md_floor_divide", true);
        return;
    case MD_MODULO:
        if (expr->type == MD_FLOAT) runtime_call(a, P_FLOAT_MODULO, "md_float_modulo", true);
        else runtime_call(a, P_MODULO, "md_modulo", true);
        return;
    case MD_DIVIDE: runtime_call(a, P_FLOAT_DIVIDE, "md_float_divide", true); return;
    case MD_POWER: runtime_call(a, P_POWER, "md_power", true); return;
    case MD_CONCAT: runtime_call(a, P_CONCAT, "md_concat", true); return;
    case MD_REPEAT: runtime_call(a, P_REPEAT, "md_repeat", true); return;
    case MD_UTF8_BYTE: runtime_call(a, P_UTF8_BYTE, "md_utf8_byte", true); return;
    case MD_ROUND_TO: runtime_call(a, P_ROUND_TO, "md_round_to", true); return;
    default:
        a->base.ok = false;
        return;
    }
}

/* ---------------------------------------------------------------- statements */

static void block(Asm *a, MdBlock body);

static void jump(Asm *a, size_t number, const char *kind) {
    branch(a, "b", "jmp", number, kind);
}

/* Jumps when the accumulator is zero (False). */
static void jump_if_false(Asm *a, size_t number, const char *kind) {
    if (a->x86) {
        ins(a, NULL, "testq\t%%rax, %%rax");
        branch(a, "", "je", number, kind);
    } else {
        branch(a, "cbz\tx0,", "", number, kind);
    }
}

static void source_line(Asm *a, const MdStatement *statement) {
    const MdProgram *program = a->base.program;
    Emitter *out = &a->base;
    putf(out, "\t%s spec line %zu: ", a->comment, statement->line);
    switch (statement->kind) {
    case MD_DECLARE: case MD_ASSIGN:
        putf(out, "%s = ...\n", variable_note(a, statement->value.assignment.variable));
        break;
    case MD_PRINT: put(out, "print\n"); break;
    case MD_IF: put(out, "if\n"); break;
    case MD_WHILE: put(out, "while\n"); break;
    case MD_RANGE:
        putf(out, "for %s in range(...)\n", program->variables[statement->value.range.variable].name);
        break;
    case MD_RETURN: put(out, "return\n"); break;
    case MD_BREAK: put(out, "break\n"); break;
    case MD_CONTINUE: put(out, "continue\n"); break;
    case MD_PASS: put(out, "pass\n"); break;
    case MD_PARALLEL_SUM: put(out, "parallel_sum\n"); break;
    }
}

static void print_statement(Asm *a, const MdStatement *statement) {
    const MdProgram *program = a->base.program;
    const char *first = argument_register(a, 0);
    /* Every argument is computed before anything is printed, as Python does. */
    size_t i = 0;
    for (size_t arg = statement->value.first_argument; arg != SIZE_MAX; arg = program->arguments[arg].next, ++i) {
        size_t value = program->arguments[arg].expression;
        if (simple(program, value)) continue;
        expression(a, value, i);
        store_slot(a, acc(a), temp_slot(a, i), NULL);
    }
    i = 0;
    for (size_t arg = statement->value.first_argument; arg != SIZE_MAX; arg = program->arguments[arg].next, ++i) {
        size_t value = program->arguments[arg].expression;
        if (i) {
            load_integer(a, first, ' ', "' '");
            need(a, P_PRINT_CHAR);
            call(a, "md_print_char");
        }
        if (simple(program, value)) load_simple(a, first, value);
        else load_slot(a, first, temp_slot(a, i), NULL);
        switch (program->expressions[value].type) {
        case MD_INT: need(a, P_PRINT_INT); call(a, "md_print_int"); break;
        case MD_FLOAT: need(a, P_PRINT_FLOAT); call(a, "md_print_float"); break;
        case MD_BOOL: need(a, P_PRINT_BOOL); call(a, "md_print_bool"); break;
        case MD_TEXT: need(a, P_PRINT_TEXT); call(a, "md_print_text"); break;
        }
    }
    load_integer(a, first, '\n', "'\\n'");
    need(a, P_PRINT_CHAR);
    call(a, "md_print_char");
}

/* for variable in range(start, stop, step): the cursor, stop and step live in their own slots, so the body can
 * assign the variable without changing the iteration. Stepping compares the distance left with the step, so
 * the cursor never overflows. */
static void range_statement(Asm *a, const MdStatement *statement) {
    const MdProgram *program = a->base.program;
    size_t variable = statement->value.range.variable;
    size_t cursor = extra_slot(a), stop = extra_slot(a), step = extra_slot(a);
    int64_t constant_step = 0;
    bool known = constant_int(program, statement->value.range.step, &constant_step) && constant_step != 0;
    size_t number = a->next_label++;
    expression(a, statement->value.range.start, 0);
    store_slot(a, acc(a), cursor, "the cursor");
    expression(a, statement->value.range.stop, 0);
    store_slot(a, acc(a), stop, "the stop");
    if (!known) {
        expression(a, statement->value.range.step, 0);
        runtime_call(a, P_RANGE_STEP, "md_range_step", false);
        store_slot(a, acc(a), step, "the step");
    }
    const char *c = a->x86 ? "%rax" : "x0", *s = a->x86 ? "%rcx" : "x1", *d = a->x86 ? "%rdx" : "x2";
    load_slot(a, c, cursor, NULL);
    load_slot(a, s, stop, NULL);
    if (a->x86) ins(a, NULL, "cmpq\t%%rcx, %%rax");
    else ins(a, NULL, "cmp\tx0, x1");
    if (known) {
        if (constant_step > 0) branch(a, "b.ge", "jge", number, "done");
        else branch(a, "b.le", "jle", number, "done");
    } else {
        size_t descending = a->next_label++;
        load_slot(a, d, step, NULL);
        if (a->x86) {
            ins(a, NULL, "testq\t%%rdx, %%rdx");
            branch(a, "", "js", descending, "down");
            ins(a, NULL, "cmpq\t%%rcx, %%rax");
        } else {
            ins(a, NULL, "cmp\tx2, #0");
            branch(a, "b.lt", "", descending, "down");
            ins(a, NULL, "cmp\tx0, x1");
        }
        branch(a, "b.ge", "jge", number, "done");
        jump(a, number, "body");
        label(a, descending, "down");
        if (a->x86) ins(a, NULL, "cmpq\t%%rcx, %%rax");
        else ins(a, NULL, "cmp\tx0, x1");
        branch(a, "b.le", "jle", number, "done");
    }
    label(a, number, "body");
    store_variable(a, variable);
    size_t outer_top = a->loop_top, outer_end = a->loop_end;
    a->loop_top = number;
    a->loop_end = number;
    block(a, statement->value.range.body);
    a->loop_top = outer_top;
    a->loop_end = outer_end;
    label(a, number, "next");
    load_slot(a, c, cursor, NULL);
    load_slot(a, s, stop, NULL);
    if (known) load_integer(a, d, constant_step, NULL);
    else load_slot(a, d, step, NULL);
    if (a->x86) {
        /* Scratch registers: %rsi and %rdi belong to the caller on Windows. */
        const char *up = a->win64 ? "%r10" : "%rsi", *down = a->win64 ? "%r11" : "%rdi";
        if (!known || constant_step > 0) {
            ins(a, "the distance left, going up", "movq\t%%rcx, %s", up);
            ins(a, NULL, "subq\t%%rax, %s", up);
        }
        if (!known || constant_step < 0) {
            ins(a, "the distance left, going down", "movq\t%%rax, %s", down);
            ins(a, NULL, "subq\t%%rcx, %s", down);
        }
        if (!known) {
            ins(a, NULL, "testq\t%%rdx, %%rdx");
            ins(a, NULL, "cmovsq\t%s, %s", down, up);
        } else if (constant_step < 0) {
            ins(a, NULL, "movq\t%s, %s", down, up);
        }
        ins(a, "the size of the step", "movq\t%%rdx, %%r8");
        if (!known) {
            ins(a, NULL, "negq\t%%r8");
            ins(a, NULL, "cmovsq\t%%rdx, %%r8");
        } else if (constant_step < 0) {
            ins(a, NULL, "negq\t%%r8");
        }
        ins(a, NULL, "cmpq\t%s, %%r8", up);
        branch(a, "", "jae", number, "done");
        ins(a, NULL, "addq\t%%rdx, %%rax");
    } else {
        if (!known) {
            ins(a, "the distance left, going up", "sub\tx3, x1, x0");
            ins(a, "the distance left, going down", "sub\tx4, x0, x1");
            ins(a, NULL, "cmp\tx2, #0");
            ins(a, NULL, "csel\tx3, x3, x4, gt");
            ins(a, "the size of the step", "cneg\tx4, x2, lt");
        } else if (constant_step > 0) {
            ins(a, "the distance left", "sub\tx3, x1, x0");
            ins(a, NULL, "mov\tx4, x2");
        } else {
            ins(a, "the distance left", "sub\tx3, x0, x1");
            ins(a, "the size of the step", "neg\tx4, x2");
        }
        ins(a, NULL, "cmp\tx4, x3");
        branch(a, "b.hs", "", number, "done");
        ins(a, NULL, "add\tx0, x0, x2");
    }
    store_slot(a, c, cursor, "the cursor");
    jump(a, number, "body");
    label(a, number, "done");
}

static void statement(Asm *a, const MdStatement *item) {
    const MdProgram *program = a->base.program;
    source_line(a, item);
    switch (item->kind) {
    case MD_DECLARE: case MD_ASSIGN:
        expression(a, item->value.assignment.expression, 0);
        store_variable(a, item->value.assignment.variable);
        break;
    case MD_PRINT:
        print_statement(a, item);
        break;
    case MD_IF: {
        size_t number = a->next_label++;
        bool alternate = !empty_block(item->value.branch.alternate);
        expression(a, item->value.branch.condition, 0);
        jump_if_false(a, number, alternate ? "else" : "end_if");
        block(a, item->value.branch.body);
        if (alternate) {
            if (!block_ends(program, item->value.branch.body)) jump(a, number, "end_if");
            label(a, number, "else");
            block(a, item->value.branch.alternate);
        }
        label(a, number, "end_if");
        break;
    }
    case MD_WHILE: {
        size_t number = a->next_label++;
        size_t outer_top = a->loop_top, outer_end = a->loop_end;
        label(a, number, "next");
        expression(a, item->value.branch.condition, 0);
        jump_if_false(a, number, "done");
        a->loop_top = number;
        a->loop_end = number;
        block(a, item->value.branch.body);
        a->loop_top = outer_top;
        a->loop_end = outer_end;
        jump(a, number, "next");
        label(a, number, "done");
        break;
    }
    case MD_RANGE:
        range_statement(a, item);
        break;
    case MD_RETURN:
        expression(a, item->value.expression, 0);
        jump(a, a->return_label, "return");
        break;
    case MD_BREAK:
        jump(a, a->loop_end, "done");
        break;
    case MD_CONTINUE:
        jump(a, a->loop_top, "next");
        break;
    case MD_PASS:
        break;
    case MD_PARALLEL_SUM:
        a->base.ok = false; /* the compiler rejects it: supports_parallel_sum is false */
        break;
    }
}

static void block(Asm *a, MdBlock body) {
    const MdProgram *program = a->base.program;
    for (size_t i = body.first; i < body.past && a->base.ok; i = program->statements[i].next) {
        statement(a, &program->statements[i]);
    }
}

/* ---------------------------------------------------------------- functions */

static void prologue(Asm *a, size_t frame) {
    if (a->x86) {
        ins(a, NULL, "pushq\t%%rbp");
        ins(a, NULL, "movq\t%%rsp, %%rbp");
        if (a->win64 && frame >= 4096) {
            /* Windows commits the stack a page at a time, so a frame past a page is touched in order first. */
            ins(a, NULL, "movl\t$%zu, %%eax", frame);
            ins(a, NULL, "call\t{__chkstk}");
            ins(a, NULL, "subq\t%%rax, %%rsp");
        } else if (frame) {
            ins(a, NULL, "subq\t$%zu, %%rsp", frame);
        }
        return;
    }
    ins(a, NULL, "stp\tx29, x30, [sp, #-16]!");
    ins(a, NULL, "mov\tx29, sp");
    if (a->coff && frame >= 4096) {
        /* Windows commits the stack a page at a time: __chkstk touches each page of the frame, whose size it
         * takes in 16-byte units in x15, and keeps the argument registers. */
        load_integer(a, "x15", (int64_t)(frame / 16), NULL);
        ins(a, NULL, "bl\t{__chkstk}");
        ins(a, NULL, "sub\tsp, sp, x15, uxtx #4");
    } else if (frame <= 4095) {
        if (frame) ins(a, NULL, "sub\tsp, sp, #%zu", frame);
    } else {
        load_integer(a, "x9", (int64_t)frame, NULL);
        ins(a, NULL, "sub\tsp, sp, x9");
    }
}

static void epilogue(Asm *a) {
    if (a->x86) {
        ins(a, NULL, "leave");
    } else {
        ins(a, NULL, "mov\tsp, x29");
        ins(a, NULL, "ldp\tx29, x30, [sp], #16");
    }
    ins(a, NULL, "ret");
}

static void reset_frame(Asm *a) {
    memset(a->slot_of, 0, (a->base.program->variable_count + 1) * sizeof(*a->slot_of));
    if (a->temp_of) memset(a->temp_of, 0, a->temp_capacity * sizeof(*a->temp_of));
    a->slots = 0;
}

/* Writes the body to a buffer first: the frame's size is known only once every slot is placed. */
static bool body_text(Asm *a, Buffer *buffer, MdBlock first, MdBlock second) {
    MdWrite write = a->base.write;
    void *output = a->base.output;
    a->base.write = buffer_write;
    a->base.output = buffer;
    block(a, first);
    block(a, second);
    a->base.write = write;
    a->base.output = output;
    return a->base.ok;
}

static bool frame_fits(Asm *a, size_t line, const char *name, const MdOutput *destination) {
    if (a->outgoing + a->slots <= 4000) return true;
    char message[160];
    snprintf(message, sizeof(message), "`%s` needs more than 4000 stack slots, more than the asm target supports", name);
    destination->error(destination->context, line, message, "split it into smaller functions");
    return false;
}

static size_t frame_size(const Asm *a) {
    size_t bytes = 8 * (a->outgoing + a->slots);
    return (bytes + 15) / 16 * 16;
}

static bool function_text(Asm *a, const MdFunction *function, const MdOutput *destination) {
    const MdProgram *program = a->base.program;
    reset_frame(a);
    a->return_label = a->next_label++;
    for (size_t i = 0; i < function->parameter_count; ++i) variable_slot(a, function->first_parameter + i);
    Buffer buffer = {0};
    MdBlock none = {0, 0};
    if (!body_text(a, &buffer, function->body, none)) {
        free(buffer.text);
        return false;
    }
    if (!frame_fits(a, function->line, function->name, destination)) {
        free(buffer.text);
        a->base.ok = false;
        return false;
    }
    putf(&a->base, "\n%s def %s, spec line %zu: %zu parameter%s, %zu bytes of stack\n", a->comment, function->name,
         function->line, function->parameter_count, function->parameter_count == 1 ? "" : "s", frame_size(a));
    putf(&a->base, "md_function_%s:\n", function->name);
    prologue(a, frame_size(a));
    for (size_t i = 0; i < function->parameter_count; ++i) {
        size_t variable = function->first_parameter + i;
        if (i < register_arguments(a)) {
            store_slot(a, argument_register(a, i), variable_slot(a, variable), variable_note(a, variable));
            continue;
        }
        size_t offset = 16 + shadow_space(a) + 8 * (i - register_arguments(a));
        if (a->x86) {
            ins(a, "passed on the stack", "movq\t%zu(%%rbp), %%rax", offset);
            store_slot(a, "%rax", variable_slot(a, variable), variable_note(a, variable));
        } else {
            ins(a, "passed on the stack", "ldr\tx9, [x29, #%zu]", offset);
            store_slot(a, "x9", variable_slot(a, variable), variable_note(a, variable));
        }
    }
    if (buffer.text) put(&a->base, buffer.text);
    free(buffer.text);
    label(a, a->return_label, "return");
    epilogue(a);
    (void)program;
    return a->base.ok;
}

static bool main_text(Asm *a, const MdOutput *destination) {
    const MdProgram *program = a->base.program;
    reset_frame(a);
    a->return_label = a->next_label++;
    Buffer buffer = {0};
    if (!body_text(a, &buffer, program->constants, program->main)) {
        free(buffer.text);
        return false;
    }
    if (!frame_fits(a, 0, "main", destination)) {
        free(buffer.text);
        a->base.ok = false;
        return false;
    }
    const char *name = a->macho ? "_main" : "main";
    putf(&a->base, "\n%s Constants, then Main; %zu bytes of stack\n", a->comment, frame_size(a));
    putf(&a->base, "\t.globl\t%s\n", name);
    if (!a->x86) put(&a->base, "\t.p2align\t2\n");
    putf(&a->base, "%s:\n", name);
    prologue(a, frame_size(a));
    if (buffer.text) put(&a->base, buffer.text);
    free(buffer.text);
    label(a, a->return_label, "return");
    need(a, P_FLUSH);
    call(a, "md_flush");
    load_integer(a, acc(a), 0, "exit status 0");
    epilogue(a);
    return a->base.ok;
}

/* ---------------------------------------------------------------- data */

static void text_data(Asm *a, size_t index, const char *text) {
    Emitter *out = &a->base;
    char name[48];
    text_label(a, name, sizeof(name), index);
    putf(out, "%s:\n\t.asciz\t\"", name);
    char piece[8];
    for (const unsigned char *c = (const unsigned char *)text; *c; ++c) {
        if (*c == '"' || *c == '\\') snprintf(piece, sizeof(piece), "\\%c", *c);
        else if (*c < 0x20 || *c >= 0x7F || (*c == '?' && c[1] == '?')) snprintf(piece, sizeof(piece), "\\%03o", *c);
        else snprintf(piece, sizeof(piece), "%c", *c);
        put(out, piece);
    }
    put(out, "\"\n");
}

static size_t outgoing_slots(const MdProgram *program, size_t registers) {
    size_t most = 0;
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        if (expr->kind != MD_CALL) continue;
        size_t count = 0;
        for (size_t arg = expr->value.call.first_argument; arg != SIZE_MAX; arg = program->arguments[arg].next) ++count;
        if (count > registers && count - registers > most) most = count - registers;
    }
    return most;
}

/* ---------------------------------------------------------------- armasm64 */

static bool armasm_plain(unsigned char c) {
    return c >= 0x20 && c < 0x7F && c != '"' && c != '\\' && c != '$';
}

/* A GNU string directive's text as DCB operands: runs of plain characters quoted, other bytes as numbers. */
static void armasm_bytes(Asm *a, const char *text, bool terminate) {
    Emitter *out = &a->base;
    put(out, "\tDCB\t");
    bool first = true, open = false;
    char piece[8];
    for (const char *c = text; *c && *c != '"';) {
        unsigned char byte;
        if (*c == '\\') {
            ++c;
            if (*c >= '0' && *c <= '7') {
                unsigned value = 0;
                for (int i = 0; i < 3 && *c >= '0' && *c <= '7'; ++i) value = value * 8 + (unsigned)(*c++ - '0');
                byte = (unsigned char)value;
            } else {
                byte = (unsigned char)(*c == 'n' ? '\n' : *c);
                ++c;
            }
        } else {
            byte = (unsigned char)*c++;
        }
        if (armasm_plain(byte)) {
            if (!open) put(out, first ? "\"" : ", \"");
            open = true;
            snprintf(piece, sizeof(piece), "%c", byte);
        } else {
            if (open) put(out, "\"");
            open = false;
            snprintf(piece, sizeof(piece), "%s%u", first ? "" : ", ", byte);
        }
        first = false;
        put(out, piece);
    }
    if (open) put(out, "\"");
    if (terminate) put(out, first ? "0" : ", 0");
    else if (first) out->ok = false; /* DCB needs a value */
    put(out, "\n");
}

static bool branch_mnemonic(const char *mnemonic) {
    return strcmp(mnemonic, "b") == 0 || strcmp(mnemonic, "bl") == 0 || strncmp(mnemonic, "b.", 2) == 0 ||
           strcmp(mnemonic, "cbz") == 0 || strcmp(mnemonic, "cbnz") == 0 || strcmp(mnemonic, "tbz") == 0 ||
           strcmp(mnemonic, "tbnz") == 0;
}

/* One GNU line in armasm64's dialect: ';' comments, labels without colons, %f1 and %b1 for numeric labels,
 * DCQ, DCB and SPACE for data, and AREA for sections. */
static void armasm_line(Asm *a, char *line) {
    Emitter *out = &a->base;
    char comment[256] = "";
    bool quoted_text = false;
    bool indented = line[0] == '\t';
    for (char *c = line; *c; ++c) {
        if (*c == '"' && (c == line || c[-1] != '\\')) quoted_text = !quoted_text;
        if (!quoted_text && c[0] == '/' && c[1] == '/') {
            snprintf(comment, sizeof(comment), ";%s", c + 2);
            *c = '\0';
            while (c > line && (c[-1] == ' ' || c[-1] == '\t')) *--c = '\0';
            break;
        }
    }
    if (!*line) {
        if (*comment && indented) put(out, "\t");
        put(out, comment);
        put(out, "\n");
        return;
    }
    /* A label at the start of the line. */
    char *body = line;
    if (*line != '\t') {
        char *colon = strchr(line, ':');
        if (!colon) {
            out->ok = false;
            return;
        }
        *colon = '\0';
        put(out, line);
        body = colon + 1;
        if (!*body) {
            if (*comment) putf(out, "\t%s", comment);
            put(out, "\n");
            return;
        }
    }
    while (*body == '\t' || *body == ' ') ++body;
    char mnemonic[32];
    size_t length = strcspn(body, "\t ");
    if (length >= sizeof(mnemonic)) {
        out->ok = false;
        return;
    }
    memcpy(mnemonic, body, length);
    mnemonic[length] = '\0';
    char *operands = body + length;
    while (*operands == '\t' || *operands == ' ') ++operands;
    if (strcmp(mnemonic, ".text") == 0) {
        put(out, "\tAREA\t|.text|, CODE, READONLY, ALIGN=4");
    } else if (strcmp(mnemonic, ".data") == 0) {
        put(out, "\tAREA\t|.data|, DATA, READWRITE, ALIGN=3");
    } else if (strcmp(mnemonic, ".section") == 0) {
        put(out, "\tAREA\t|.rdata|, DATA, READONLY, ALIGN=3");
    } else if (strcmp(mnemonic, ".p2align") == 0) {
        putf(out, "\tALIGN\t%d", 1 << atoi(operands));
    } else if (strcmp(mnemonic, ".globl") == 0) {
        putf(out, "\tEXPORT\t%s", operands);
    } else if (strcmp(mnemonic, ".quad") == 0) {
        putf(out, "\tDCQ\t%s", operands);
    } else if (strcmp(mnemonic, ".space") == 0) {
        putf(out, "\tSPACE\t%s", operands);
    } else if (strcmp(mnemonic, ".asciz") == 0 || strcmp(mnemonic, ".ascii") == 0) {
        armasm_bytes(a, operands + 1, mnemonic[5] == 'z');
        if (*comment) putf(out, "\t%s\n", comment);
        return;
    } else {
        /* A branch to a numeric label: 1f and 1b become %f1 and %b1. */
        if (branch_mnemonic(mnemonic)) {
            char *last = strrchr(operands, ' ');
            last = last ? last + 1 : operands;
            if (*last == '\t') ++last;
            size_t digits = strspn(last, "0123456789");
            if (digits && (last[digits] == 'f' || last[digits] == 'b') && !last[digits + 1]) {
                char target[24];
                snprintf(target, sizeof(target), "%%%c%.*s", last[digits], (int)digits, last);
                *last = '\0';
                putf(out, "\t%s\t%s%s", mnemonic, operands, target);
                if (*comment) putf(out, "  %s", comment);
                put(out, "\n");
                return;
            }
        }
        putf(out, "\t%s", mnemonic);
        if (*operands) putf(out, "\t%s", operands);
    }
    if (*comment) putf(out, "  %s", comment);
    put(out, "\n");
}

static void armasm_text(Asm *a, const char *text) {
    Emitter *out = &a->base;
    bool header = true;
    char line[512];
    while (*text && out->ok) {
        const char *end = strchr(text, '\n');
        size_t size = end ? (size_t)(end - text) : strlen(text);
        if (size >= sizeof(line)) {
            out->ok = false;
            return;
        }
        memcpy(line, text, size);
        line[size] = '\0';
        if (header && strncmp(line, "//", 2) != 0) {
            /* The libraries the C library's functions come from, as a C compiler's object file names them. */
            header = false;
            put(out, "\n\tAREA\t|.drectve|, DRECTVE\n"
                     "\tDCB\t\"/DEFAULTLIB:libcmt.lib /DEFAULTLIB:oldnames.lib /DEFAULTLIB:legacy_stdio_definitions.lib \"\n");
            for (size_t i = 0; i < a->import_count; ++i) putf(out, "\tIMPORT\t%s\n", a->imports[i]);
        }
        armasm_line(a, line);
        text += size + (end ? 1 : 0);
    }
    put(out, "\tEND\n");
}

/* ---------------------------------------------------------------- MASM */

/* An AT&T mnemonic, its Intel name, and the size of its memory operand: b, w, l (dword), q, x (xmmword), or 0
 * for none. */
typedef struct {
    const char *att, *intel;
    char size;
} MasmMnemonic;

static const MasmMnemonic MASM_MNEMONICS[] = {
    {"pushq", "push", 'q'}, {"popq", "pop", 'q'}, {"movq", "mov", 'q'}, {"movl", "mov", 'l'},
    {"movw", "mov", 'w'}, {"movb", "mov", 'b'}, {"movabsq", "mov", 'q'}, {"movzbl", "movzx", 'b'},
    {"movslq", "movsxd", 'l'}, {"leaq", "lea", 0}, {"addq", "add", 'q'}, {"addl", "add", 'l'},
    {"subq", "sub", 'q'}, {"imulq", "imul", 'q'}, {"idivq", "idiv", 'q'}, {"mulq", "mul", 'q'},
    {"negq", "neg", 'q'}, {"incq", "inc", 'q'}, {"decq", "dec", 'q'}, {"xorq", "xor", 'q'},
    {"xorl", "xor", 'l'}, {"andq", "and", 'q'}, {"andl", "and", 'l'}, {"andb", "and", 'b'},
    {"orb", "or", 'b'}, {"orl", "or", 'l'}, {"testq", "test", 'q'}, {"testl", "test", 'l'},
    {"cmpq", "cmp", 'q'}, {"cmpl", "cmp", 'l'}, {"shrq", "shr", 'q'}, {"shrl", "shr", 'l'},
    {"btrq", "btr", 'q'}, {"btcq", "btc", 'q'},
    {"cmovsq", "cmovs", 'q'}, {"cmovleq", "cmovle", 'q'}, {"cmovlq", "cmovl", 'q'}, {"cmovgq", "cmovg", 'q'},
    {"cmovaq", "cmova", 'q'}, {"cqto", "cqo", 0}, {"cvtsi2sdq", "cvtsi2sd", 'q'},
    {"cvttsd2siq", "cvttsd2si", 'q'}, {"ucomisd", "ucomisd", 'q'}, {"divsd", "divsd", 'q'},
    {"addsd", "addsd", 'q'}, {"subsd", "subsd", 'q'}, {"mulsd", "mulsd", 'q'}, {"xorpd", "xorpd", 'x'},
    {"movapd", "movapd", 'x'}, {"movsd", "movsd", 'q'}, {"leave", "leave", 0}, {"ret", "ret", 0},
    {"call", "call", 0}, {"jmp", "jmp", 0},
};

/* A numeric label's MASM name: N: defines the next LN_k, Nb names the last one and Nf the next. */
static void masm_numeric(const Asm *a, char *buffer, size_t size, unsigned digit, char direction) {
    size_t count = a->masm_labels[digit] + (direction == 'f' ? 1 : 0);
    snprintf(buffer, size, "L%u_%zu", digit, count);
}

static bool masm_is_numeric(const char *text, char direction) {
    return text[0] >= '0' && text[0] <= '9' && text[1] == direction && !text[2];
}

/* A number in MASM's notation: hexadecimal as 0...h, and values past 32 bits in hexadecimal. */
static bool masm_number(const char *text, char *buffer, size_t size) {
    bool negative = *text == '-';
    const char *digits = negative ? text + 1 : text;
    if (digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X')) {
        if (!digits[2] || digits[2 + strspn(digits + 2, "0123456789abcdefABCDEF")]) return false;
        return snprintf(buffer, size, "%s0%sh", negative ? "-" : "", digits + 2) < (int)size;
    }
    if (!*digits || digits[strspn(digits, "0123456789")]) return false;
    errno = 0;
    long long value = strtoll(text, NULL, 10);
    if (errno) return false;
    if (value >= INT32_MIN && value <= INT32_MAX) return snprintf(buffer, size, "%s", text) < (int)size;
    return snprintf(buffer, size, "0%" PRIx64 "h", (uint64_t)value) < (int)size;
}

/* One AT&T operand in Intel syntax: %reg, $immediate, disp(base,index,scale), symbol(%rip) or a label. */
static bool masm_operand(const Asm *a, const char *text, char size, char *buffer, size_t capacity) {
    if (*text == '%') return snprintf(buffer, capacity, "%s", text + 1) < (int)capacity;
    if (*text == '$') return masm_number(text + 1, buffer, capacity);
    const char *open = strchr(text, '(');
    if (!open) {
        if (masm_is_numeric(text, 'f') || masm_is_numeric(text, 'b')) {
            masm_numeric(a, buffer, capacity, (unsigned)(text[0] - '0'), text[1]);
            return true;
        }
        return snprintf(buffer, capacity, "%s", text) < (int)capacity;
    }
    const char *close = strchr(open, ')');
    if (!close || close[1]) return false;
    const char *pointer = size == 'b' ? "byte ptr " : size == 'w' ? "word ptr " : size == 'l' ? "dword ptr " :
                          size == 'q' ? "qword ptr " : size == 'x' ? "xmmword ptr " : "";
    char displacement[64], inside[64];
    size_t length = (size_t)(open - text);
    if (length >= sizeof(displacement) || (size_t)(close - open - 1) >= sizeof(inside)) return false;
    memcpy(displacement, text, length);
    displacement[length] = '\0';
    memcpy(inside, open + 1, (size_t)(close - open - 1));
    inside[close - open - 1] = '\0';
    if (strcmp(inside, "%rip") == 0) {
        return snprintf(buffer, capacity, "%s%s", pointer, displacement) < (int)capacity;
    }
    char base[16] = "", index[16] = "", scale[8] = "";
    if (sscanf(inside, "%%%15[^,],%%%15[^,],%7s", base, index, scale) < 1 || !*base) return false;
    int used = snprintf(buffer, capacity, "%s[%s", pointer, base);
    if (*index) used += snprintf(buffer + used, capacity > (size_t)used ? capacity - (size_t)used : 0, "+%s", index);
    if (*scale && strcmp(scale, "1") != 0) {
        used += snprintf(buffer + used, capacity > (size_t)used ? capacity - (size_t)used : 0, "*%s", scale);
    }
    if (*displacement) {
        used += snprintf(buffer + used, capacity > (size_t)used ? capacity - (size_t)used : 0, "%s%s",
                         *displacement == '-' ? "" : "+", displacement);
    }
    used += snprintf(buffer + used, capacity > (size_t)used ? capacity - (size_t)used : 0, "]");
    return used > 0 && (size_t)used < capacity;
}

static bool masm_plain(unsigned char c) {
    return c >= 0x20 && c < 0x7F && c != '"';
}

/* A GNU string directive's text as DB lines: runs of plain characters quoted, other bytes as numbers, at most
 * 48 bytes to a line. */
static void masm_bytes(Asm *a, const char *text, bool terminate, const char *comment) {
    Emitter *out = &a->base;
    size_t on_line = 0;
    bool open = false, any = false;
    char piece[8];
    for (const char *c = text; *c && *c != '"';) {
        unsigned char byte;
        if (*c == '\\') {
            ++c;
            if (*c >= '0' && *c <= '7') {
                unsigned value = 0;
                for (int i = 0; i < 3 && *c >= '0' && *c <= '7'; ++i) value = value * 8 + (unsigned)(*c++ - '0');
                byte = (unsigned char)value;
            } else {
                byte = (unsigned char)(*c == 'n' ? '\n' : *c);
                ++c;
            }
        } else {
            byte = (unsigned char)*c++;
        }
        if (on_line == 48) {
            if (open) put(out, "\"");
            put(out, "\n");
            on_line = 0;
            open = false;
        }
        if (!on_line) put(out, "\tDB\t");
        if (masm_plain(byte)) {
            if (!open) put(out, on_line ? ", \"" : "\"");
            open = true;
            snprintf(piece, sizeof(piece), "%c", byte);
        } else {
            if (open) put(out, "\"");
            open = false;
            snprintf(piece, sizeof(piece), "%s%u", on_line ? ", " : "", byte);
        }
        put(out, piece);
        ++on_line;
        any = true;
    }
    if (open) put(out, "\"");
    if (terminate) put(out, !any ? "\tDB\t0" : on_line == 48 ? "\n\tDB\t0" : ", 0");
    else if (!any) out->ok = false; /* DB needs a value */
    if (*comment) putf(out, "  %s", comment);
    put(out, "\n");
}

/* One GNU x86-64 line in MASM's dialect: ';' comments, Intel operand order and memory operands, named labels for
 * numeric ones, DQ, DB and DUP for data, and simplified segment directives for sections. */
static void masm_line(Asm *a, char *line) {
    Emitter *out = &a->base;
    char comment[256] = "";
    bool quoted_text = false;
    bool indented = line[0] == '\t';
    for (char *c = line; *c; ++c) {
        if (*c == '"' && (c == line || c[-1] != '\\')) quoted_text = !quoted_text;
        if (!quoted_text && *c == '#') {
            /* Registers in the comment are named as in the code, without AT&T's %. */
            size_t used = 0;
            comment[used++] = ';';
            for (const char *from = c + 1; *from && used + 1 < sizeof(comment); ++from) {
                if (*from != '%' || from[1] < 'a' || from[1] > 'z') comment[used++] = *from;
            }
            comment[used] = '\0';
            *c = '\0';
            while (c > line && (c[-1] == ' ' || c[-1] == '\t')) *--c = '\0';
            break;
        }
    }
    if (!*line) {
        if (*comment && indented) put(out, "\t");
        put(out, comment);
        put(out, "\n");
        return;
    }
    /* A label at the start of the line. */
    char *body = line;
    if (*line != '\t') {
        char *colon = strchr(line, ':');
        if (!colon) {
            out->ok = false;
            return;
        }
        *colon = '\0';
        char numbered[96];
        const char *name = line;
        if (line[0] >= '0' && line[0] <= '9' && !line[1]) {
            unsigned digit = (unsigned)(line[0] - '0');
            ++a->masm_labels[digit];
            masm_numeric(a, numbered, sizeof(numbered), digit, 'b');
            name = numbered;
        }
        if (a->masm_code) putf(out, "%s:", name);
        else putf(out, "%s LABEL BYTE", name);
        body = colon + 1;
        if (!*body) {
            if (*comment) putf(out, "  %s", comment);
            put(out, "\n");
            return;
        }
    }
    while (*body == '\t' || *body == ' ') ++body;
    char mnemonic[32];
    size_t length = strcspn(body, "\t ");
    if (length >= sizeof(mnemonic)) {
        out->ok = false;
        return;
    }
    memcpy(mnemonic, body, length);
    mnemonic[length] = '\0';
    char *operands = body + length;
    while (*operands == '\t' || *operands == ' ') ++operands;
    char text[256];
    if (strcmp(mnemonic, ".text") == 0) {
        a->masm_code = true;
        snprintf(text, sizeof(text), "\t.code");
    } else if (strcmp(mnemonic, ".data") == 0) {
        a->masm_code = false;
        snprintf(text, sizeof(text), "\t.data");
    } else if (strcmp(mnemonic, ".section") == 0) {
        a->masm_code = false;
        snprintf(text, sizeof(text), "\t.const");
    } else if (strcmp(mnemonic, ".p2align") == 0) {
        snprintf(text, sizeof(text), "\tALIGN\t%d", 1 << atoi(operands));
    } else if (strcmp(mnemonic, ".globl") == 0) {
        snprintf(text, sizeof(text), "\tPUBLIC\t%s", operands);
    } else if (strcmp(mnemonic, ".quad") == 0) {
        char number[40];
        if (!masm_number(operands, number, sizeof(number))) {
            out->ok = false;
            return;
        }
        snprintf(text, sizeof(text), "\tDQ\t%s", number);
    } else if (strcmp(mnemonic, ".space") == 0) {
        snprintf(text, sizeof(text), "\tDB\t%s DUP (0)", operands);
    } else if (strcmp(mnemonic, ".asciz") == 0 || strcmp(mnemonic, ".ascii") == 0) {
        masm_bytes(a, operands + 1, mnemonic[5] == 'z', comment);
        return;
    } else {
        /* An instruction: its operands, split at the commas outside parentheses, in reverse order. */
        const char *intel = NULL;
        char size = 0;
        for (size_t i = 0; i < sizeof(MASM_MNEMONICS) / sizeof(MASM_MNEMONICS[0]); ++i) {
            if (strcmp(mnemonic, MASM_MNEMONICS[i].att) == 0) {
                intel = MASM_MNEMONICS[i].intel;
                size = MASM_MNEMONICS[i].size;
                break;
            }
        }
        if (!intel && (mnemonic[0] == 'j' || strncmp(mnemonic, "set", 3) == 0)) {
            intel = mnemonic;
            size = 'b';
        }
        if (!intel) {
            out->ok = false; /* an instruction this translation doesn't know */
            return;
        }
        if (strcmp(mnemonic, "movq") == 0 && strstr(operands, "%xmm")) intel = "movq";
        if (strcmp(mnemonic, "leaq") == 0) size = 0;
        char parts[3][96];
        size_t count = 0;
        int depth = 0;
        const char *start = operands;
        for (const char *c = operands;; ++c) {
            if (*c == '(') ++depth;
            if (*c == ')') --depth;
            if (*c && (*c != ',' || depth)) continue;
            while (*start == ' ') ++start;
            size_t size_of = (size_t)(c - start);
            if (count == 3 || size_of >= sizeof(parts[0])) {
                out->ok = false;
                return;
            }
            memcpy(parts[count], start, size_of);
            parts[count][size_of] = '\0';
            if (size_of) ++count;
            if (!*c) break;
            start = c + 1;
        }
        int used = snprintf(text, sizeof(text), "\t%s", intel);
        for (size_t i = count; i-- > 0;) {
            char operand[128];
            if (!masm_operand(a, parts[i], size, operand, sizeof(operand))) {
                out->ok = false;
                return;
            }
            used += snprintf(text + used, sizeof(text) > (size_t)used ? sizeof(text) - (size_t)used : 0, "%s%s",
                             i + 1 == count ? "\t" : ", ", operand);
        }
        if (used < 0 || (size_t)used >= sizeof(text)) {
            out->ok = false;
            return;
        }
    }
    put(out, text);
    if (*comment) {
        size_t used = strlen(text);
        for (size_t i = used; i < 32; ++i) put(out, " ");
        putf(out, "%s%s", used < 32 ? "" : "  ", comment);
    }
    put(out, "\n");
}

static void masm_text(Asm *a, const char *text) {
    Emitter *out = &a->base;
    bool header = true;
    char line[512];
    while (*text && out->ok) {
        const char *end = strchr(text, '\n');
        size_t size = end ? (size_t)(end - text) : strlen(text);
        if (size >= sizeof(line)) {
            out->ok = false;
            return;
        }
        memcpy(line, text, size);
        line[size] = '\0';
        if (header && line[0] != '#') {
            /* Names keep their case, and the object file names the libraries the C library's functions come
             * from, as a C compiler's object file does. */
            header = false;
            put(out, "\n\tOPTION\tCASEMAP:NONE\n"
                     "\tINCLUDELIB\tlibcmt.lib\n"
                     "\tINCLUDELIB\toldnames.lib\n"
                     "\tINCLUDELIB\tlegacy_stdio_definitions.lib\n");
            for (size_t i = 0; i < a->import_count; ++i) putf(out, "\tEXTERN\t%s:PROC\n", a->imports[i]);
        }
        masm_line(a, line);
        text += size + (end ? 1 : 0);
    }
    put(out, "\tEND\n");
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
#if ASM_ARCH == 0
    (void)program;
    destination->error(destination->context, 0,
                       "the asm target writes arm64 and x86-64 assembly, and this generator was built for another "
                       "processor", "use the c target");
    return false;
#else
    Asm a;
    memset(&a, 0, sizeof(a));
    a.base.write = destination->write;
    a.base.output = destination->context;
    a.base.program = program;
    a.base.ok = true;
    a.x86 = ASM_ARCH == 2;
    a.macho = ASM_FORMAT == 1;
    a.coff = ASM_FORMAT == 3;
    a.win64 = a.x86 && a.coff;
    a.comment = a.x86 ? "#" : "//";
    a.local = a.macho || a.coff ? "L" : ".L";
    a.constant = calloc(program->variable_count + 1, sizeof(*a.constant));
    a.slot_of = calloc(program->variable_count + 1, sizeof(*a.slot_of));
    if (!a.constant || !a.slot_of) {
        free(a.constant);
        free(a.slot_of);
        return false;
    }
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        a.constant[program->statements[i].value.assignment.variable] = true;
    }
    a.outgoing = shadow_space(&a) / 8 + outgoing_slots(program, register_arguments(&a));
    /* Microsoft's armasm64 and ml64 read their own dialects: the file is written as GNU assembly first, then
     * translated. */
    Buffer gnu = {0};
    if (a.coff) {
        a.base.write = buffer_write;
        a.base.output = &gnu;
    }

    Emitter *out = &a.base;
    const char *c = a.comment;
    putf(out, "%s %s: generated by Algodown for %s %s.\n", c, program->project, a.x86 ? "x86-64" : "arm64",
         a.macho ? "macOS" : a.coff ? "Windows" : "Linux");
    if (a.win64) {
        putf(out, "%s Build, in a Visual Studio x64 developer prompt: ml64 /c %s.asm && link %s.obj\n", c,
             program->project, program->project);
    } else if (a.coff) {
        putf(out, "%s Build, in a Visual Studio arm64 developer prompt: armasm64 %s.asm %s.obj && link %s.obj\n", c,
             program->project, program->project, program->project);
    }
    else putf(out, "%s Build: cc %s.s -lm -o %s\n", c, program->project, program->project);
    putf(out, "%s\n%s Every value is 64 bits: ints, bools (0 or 1), text (the address of UTF-8 bytes ending in a\n"
              "%s zero) and floats (their IEEE-754 bits). Variables and intermediate values live in stack slots.\n",
         c, c, c);
    put(out, "\n\t.text\n");
    put(out, a.x86 ? "\t.p2align\t4\n" : "\t.p2align\t2\n");
    for (size_t i = 0; i < program->function_count && out->ok; ++i) {
        if (!function_text(&a, &program->functions[i], destination)) break;
    }
    if (out->ok) main_text(&a, destination);

    if (out->ok) {
        putf(out, "\n%s ---------------------------------------------------------------- runtime\n\n", c);
        for (size_t i = 0; i < P_COUNT && out->ok; ++i) {
            if (!a.needs[i]) continue;
            runtime_text(&a, a.win64 ? WIN64_PIECES[i] : a.x86 ? PIECES[i].x86 : PIECES[i].arm64);
            put(out, "\n");
        }
        putf(out, "%s ---------------------------------------------------------------- data\n", c);
        bool constants = false;
        for (size_t i = 0; i < program->variable_count && out->ok; ++i) {
            if (!a.constant[i]) continue;
            if (!constants) put(out, "\n\t.data\n\t.p2align\t3\n");
            constants = true;
            char name[96];
            global_name(&a, name, sizeof(name), i);
            putf(out, "%s:\n\t.quad\t0\n", name);
        }
        bool texts = false;
        for (size_t i = 0; i < program->expression_count && out->ok; ++i) {
            if (program->expressions[i].kind != MD_STRING) continue;
            if (!texts) {
                put(out, "\n");
                line_text(&a, "RODATA");
            }
            texts = true;
            text_data(&a, i, program->expressions[i].value.text);
        }
        for (size_t i = 0; i < P_COUNT && out->ok; ++i) {
            if (!a.needs[i] || !PIECES[i].data) continue;
            put(out, "\n");
            runtime_text(&a, PIECES[i].data);
        }
        if (!a.macho && !a.coff) {
            putf(out, "\n\t.section\t.note.GNU-stack,\"\",%sprogbits\n", a.x86 ? "@" : "%");
        }
    }
    if (a.coff && out->ok) {
        a.base.write = destination->write;
        a.base.output = destination->context;
        if (a.win64) masm_text(&a, gnu.text ? gnu.text : "");
        else armasm_text(&a, gnu.text ? gnu.text : "");
    }
    free(gnu.text);
    bool ok = out->ok;
    free(a.constant);
    free(a.slot_of);
    free(a.temp_of);
    return ok;
#endif
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
#if ASM_FORMAT == 3
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "asm", ".asm", emit, true, false};
#else
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "asm", ".s", emit, true, false};
#endif
    return &generator;
}
