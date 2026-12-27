#include "../../core/pack.h"

#include <math.h>

/* The GDScript runtime, piece by piece (each emitted only where the program uses it), in chunks that stay
 * under the 4095 characters C11 promises for a string literal. */
static const char *const GD_FAILURE[] = {
        "static var md_failed := false\n"
        "static var md_parked := Semaphore.new()\n"
        "\n"
        "\n"
        "## GDScript cannot unwind, so the program runs on a worker thread: a failure parks it there for good and the\n"
        "## main thread ends the process with status 1.\n"
        "static func md_failure(message: String) -> void:\n"
        "\tprinterr(\"error: \" + message)\n"
        "\tmd_failed = true\n"
        "\tmd_parked.wait()\n",
        NULL};

static const char *const GD_BOOL_TEXT[] = {
        "static func md_bool_text(value: bool) -> String:\n"
        "\treturn \"True\" if value else \"False\"\n",
        NULL};

static const char *const GD_F64[] = {
        "## The double with these IEEE-754 bits: Godot misreads long float literals, so those are written as bits.\n"
        "static func md_f64(bits: int) -> float:\n"
        "\tvar bytes := PackedByteArray()\n"
        "\tbytes.resize(8)\n"
        "\tbytes.encode_s64(0, bits)\n"
        "\treturn bytes.decode_double(0)\n",
        NULL};

static const char *const GD_DECIMAL[] = {
        "static func md_bits(value: float) -> int:\n"
        "\tvar bytes := PackedByteArray()\n"
        "\tbytes.resize(8)\n"
        "\tbytes.encode_double(0, value)\n"
        "\treturn bytes.decode_s64(0)\n"
        "\n"
        "\n"
        "## Fraction digits that write a positive double, its neighbours and the midpoints between them exactly.\n"
        "static func md_places(value: float) -> int:\n"
        "\treturn clampi(1077 - ((md_bits(value) >> 52) & 0x7FF), 1, 1076)\n"
        "\n"
        "\n"
        "## The exact decimal expansion of a non-negative double with `places` fraction digits (at least as many as it\n"
        "## has): its binary value m x 2^e multiplied out in base 10^9, since Godot's \"%f\" stops being exact.\n"
        "static func md_exact(value: float, places: int) -> String:\n"
        "\tvar bits := md_bits(value)\n"
        "\tvar exponent := (bits >> 52) & 0x7FF\n"
        "\tvar mantissa := bits & 0xFFFFFFFFFFFFF\n"
        "\tif exponent == 0:\n"
        "\t\texponent = 1\n"
        "\telse:\n"
        "\t\tmantissa |= 1 << 52\n"
        "\texponent -= 1075\n"
        "\tvar limbs: Array[int] = [mantissa % 1000000000, mantissa / 1000000000]\n"
        "\tvar shift := maxi(0, -exponent) # m x 2^e is m x 5^-e / 10^-e when e < 0\n"
        "\tvar left := absi(exponent)\n"
        "\twhile left > 0:\n"
        "\t\tvar step := mini(left, 13 if exponent < 0 else 29)\n"
        "\t\tmd_limbs_multiply(limbs, 5 ** step if exponent < 0 else 1 << step)\n"
        "\t\tleft -= step\n"
        "\tvar text := str(limbs[-1])\n"
        "\tfor i in range(limbs.size() - 2, -1, -1):\n"
        "\t\ttext += str(limbs[i]).lpad(9, \"0\")\n"
        "\ttext = text.lpad(shift + 1, \"0\")\n"
        "\treturn text.substr(0, text.length() - shift) + \".\" + text.substr(text.length() - shift).rpad(places, \"0\")\n"
        "\n"
        "\n"
        "static func md_limbs_multiply(limbs: Array[int], factor: int) -> void:\n"
        "\tvar carry := 0\n"
        "\tfor i in limbs.size():\n"
        "\t\tvar product := limbs[i] * factor + carry\n"
        "\t\tlimbs[i] = product % 1000000000\n"
        "\t\tcarry = product / 1000000000\n"
        "\twhile carry > 0:\n"
        "\t\tlimbs.append(carry % 1000000000)\n"
        "\t\tcarry /= 1000000000\n"
        "\twhile limbs.size() > 1 and limbs[-1] == 0:\n"
        "\t\tlimbs.pop_back()\n"
        "\n"
        "\n"
        "## a + b, exactly, for non-negative decimals written with the same number of fraction digits.\n"
        "static func md_decimal_sum(a: String, b: String) -> String:\n"
        "\tvar width := maxi(a.length(), b.length())\n"
        "\ta = a.lpad(width, \"0\")\n"
        "\tb = b.lpad(width, \"0\")\n"
        "\tvar digits := PackedByteArray()\n"
        "\tdigits.resize(width + 1)\n"
        "\tvar carry := 0\n"
        "\tfor i in range(width - 1, -1, -1):\n"
        "\t\tif a[i] == \".\":\n"
        "\t\t\tdigits[i + 1] = 46\n"
        "\t\t\tcontinue\n"
        "\t\tvar sum := a.unicode_at(i) + b.unicode_at(i) - 96 + carry\n"
        "\t\tcarry = 1 if sum >= 10 else 0\n"
        "\t\tdigits[i + 1] = 48 + sum % 10\n"
        "\tdigits[0] = 48 + carry\n"
        "\treturn digits.get_string_from_ascii()\n"
        "\n"
        "\n"
        "## -1, 0 or 1, for non-negative decimals written with the same number of fraction digits.\n"
        "static func md_decimal_compare(a: String, b: String) -> int:\n"
        "\tvar width := maxi(a.length(), b.length())\n"
        "\ta = a.lpad(width, \"0\")\n"
        "\tb = b.lpad(width, \"0\")\n"
        "\treturn -1 if a < b else (1 if a > b else 0)\n"
        "\n"
        "\n",
        "## Whether the decimal (with md_places(value) fraction digits) reads back as the positive double value.\n"
        "static func md_reads_back(value: float, decimal: String) -> bool:\n"
        "\tvar places := md_places(value)\n"
        "\tvar bits := md_bits(value)\n"
        "\tvar even := bits % 2 == 0\n"
        "\tvar exact := md_exact(value, places)\n"
        "\tvar twice := md_decimal_sum(decimal, decimal)\n"
        "\tvar order := md_decimal_compare(twice, md_decimal_sum(md_exact(md_f64(bits - 1), places), exact))\n"
        "\tif order < 0 or (order == 0 and not even):\n"
        "\t\treturn false\n"
        "\tvar above := md_f64(bits + 1)\n"
        "\tvar high := \"\"\n"
        "\tif is_inf(above): # past the largest double, the next step would be one more unit\n"
        "\t\thigh = md_decimal_sum(md_decimal_sum(exact, exact), md_exact(value - md_f64(bits - 1), places))\n"
        "\telse:\n"
        "\t\thigh = md_decimal_sum(exact, md_exact(above, places))\n"
        "\torder = md_decimal_compare(twice, high)\n"
        "\treturn order < 0 or (order == 0 and even)\n"
        "\n"
        "\n"
        "## A digit string rounded to its first `keep` digits, ties to even; a carry can make it one digit longer.\n"
        "static func md_round_digits(digits: String, keep: int) -> String:\n"
        "\tvar kept := digits.substr(0, keep)\n"
        "\tvar rest := digits.substr(keep)\n"
        "\tvar tie := rest.length() > 0 and rest[0] == \"5\" and rest.substr(1).replace(\"0\", \"\") == \"\"\n"
        "\tvar up := rest.length() > 0 and (rest[0] > \"5\" or (rest[0] == \"5\" and not tie))\n"
        "\tif up or (tie and int(kept[-1]) % 2 == 1):\n"
        "\t\tvar i := kept.length() - 1\n"
        "\t\twhile i >= 0 and kept[i] == \"9\":\n"
        "\t\t\tkept[i] = \"0\"\n"
        "\t\t\ti -= 1\n"
        "\t\tif i < 0:\n"
        "\t\t\tkept = \"1\" + kept\n"
        "\t\telse:\n"
        "\t\t\tkept[i] = str(int(kept[i]) + 1)\n"
        "\treturn kept\n"
        "\n"
        "\n"
        "## 0.digits x 10^point written out with `places` fraction digits.\n"
        "static func md_fixed(digits: String, point: int, places: int) -> String:\n"
        "\tvar whole := \"0\"\n"
        "\tvar fraction := \"\"\n"
        "\tif point > 0:\n"
        "\t\twhole = digits.substr(0, point).rpad(point, \"0\")\n"
        "\t\tfraction = digits.substr(point)\n"
        "\telse:\n"
        "\t\tfraction = \"0\".repeat(-point) + digits\n"
        "\treturn whole + \".\" + fraction.rpad(places, \"0\").substr(0, places)\n",
        NULL};

static const char *const GD_FLOAT_TEXT[] = {
        "## Python's repr: the shortest decimal that reads back as the same double. Godot finds the digits (now and\n"
        "## then one more than needed, which the loop drops), and this lays them out the way Python does.\n"
        "static func md_float_text(value: float) -> String:\n"
        "\tif is_nan(value):\n"
        "\t\treturn \"nan\"\n"
        "\tif is_inf(value):\n"
        "\t\treturn \"inf\" if value > 0 else \"-inf\"\n"
        "\tif value == 0.0:\n"
        "\t\treturn \"-0.0\" if 1.0 / value < 0 else \"0.0\"\n"
        "\tvar magnitude := absf(value)\n"
        "\tvar text := var_to_str(magnitude)\n"
        "\tvar mantissa := text\n"
        "\tvar exponent := 0\n"
        "\tvar e := text.find(\"e\")\n"
        "\tif e >= 0:\n"
        "\t\tmantissa = text.substr(0, e)\n"
        "\t\texponent = int(text.substr(e + 1))\n"
        "\tvar dot := mantissa.find(\".\")\n"
        "\tvar whole := mantissa if dot < 0 else mantissa.substr(0, dot)\n"
        "\tvar digits := whole + (\"\" if dot < 0 else mantissa.substr(dot + 1))\n"
        "\tvar point := whole.length() + exponent\n"
        "\twhile digits.length() > 1 and digits[0] == \"0\":\n"
        "\t\tdigits = digits.substr(1)\n"
        "\t\tpoint -= 1\n"
        "\tdigits = digits.rstrip(\"0\")\n"
        "\t# Godot's digit count is nearly always the shortest, but now and then one too many or too few, and its last\n"
        "\t# digit is not always the nearest: round the exact value to that count, add digits until it reads back,\n"
        "\t# then drop digits while a shorter rounding still reads back.\n"
        "\tvar places := md_places(magnitude)\n"
        "\tvar exact := md_exact(magnitude, places)\n"
        "\tvar all := exact.replace(\".\", \"\")\n"
        "\tvar exact_point := exact.find(\".\")\n"
        "\twhile all.length() > 1 and all[0] == \"0\":\n"
        "\t\tall = all.substr(1)\n"
        "\t\texact_point -= 1\n"
        "\tvar count := digits.length()\n"
        "\tvar nearest := md_round_digits(all, count)\n"
        "\twhile count < 17 and not md_reads_back(magnitude, md_fixed(nearest, exact_point + nearest.length() - count, places)):\n"
        "\t\tcount += 1\n"
        "\t\tnearest = md_round_digits(all, count)\n"
        "\tpoint = exact_point + nearest.length() - count\n"
        "\tdigits = nearest.rstrip(\"0\")\n"
        "\twhile digits.length() > 1:\n"
        "\t\tvar shorter := md_round_digits(all, digits.length() - 1)\n"
        "\t\tvar shorter_point := exact_point + shorter.length() - (digits.length() - 1)\n"
        "\t\tif not md_reads_back(magnitude, md_fixed(shorter, shorter_point, places)):\n"
        "\t\t\tbreak\n"
        "\t\tdigits = shorter.rstrip(\"0\")\n"
        "\t\tpoint = shorter_point\n"
        "\tcount = digits.length()\n"
        "\tvar result := \"\"\n"
        "\tif point > -4 and point <= 16:\n"
        "\t\tif point <= 0:\n"
        "\t\t\tresult = \"0.\" + \"0\".repeat(-point) + digits\n"
        "\t\telif point >= count:\n"
        "\t\t\tresult = digits + \"0\".repeat(point - count) + \".0\"\n"
        "\t\telse:\n"
        "\t\t\tresult = digits.substr(0, point) + \".\" + digits.substr(point)\n"
        "\telse:\n"
        "\t\tvar power := point - 1\n"
        "\t\tresult = (digits[0] + \".\" + digits.substr(1) if count > 1 else digits) + \"e\" + \\\n"
        "\t\t\t(\"-\" if power < 0 else \"+\") + str(absi(power)).lpad(2, \"0\")\n"
        "\treturn \"-\" + result if value < 0 else result\n",
        NULL};

static const char *const GD_ROUND_TO[] = {
        "## round(x, n): the exact binary value rounded to n places, ties to even, then the double nearest that decimal.\n"
        "static func md_round_to(value: float, digits: int) -> float:\n"
        "\tif digits < 0 or digits > 100:\n"
        "\t\tmd_failure(\"round precision must be between 0 and 100\")\n"
        "\tif is_nan(value) or is_inf(value) or value == 0.0:\n"
        "\t\treturn value\n"
        "\tvar magnitude := absf(value)\n"
        "\tvar places := maxi(md_places(magnitude), digits + 1)\n"
        "\tvar exact := md_exact(magnitude, places)\n"
        "\tvar dot := exact.find(\".\")\n"
        "\tvar kept := md_round_digits(exact.replace(\".\", \"\"), dot + digits)\n"
        "\tvar point := dot + kept.length() - (dot + digits)\n"
        "\tvar significant := kept.lstrip(\"0\")\n"
        "\tvar result := 0.0\n"
        "\tif digits <= 22 and significant.length() <= 15:\n"
        "\t\t# Both are exact doubles, so one division gives the nearest double.\n"
        "\t\tvar scale := 1.0\n"
        "\t\tfor i in digits:\n"
        "\t\t\tscale *= 10.0\n"
        "\t\tresult = float(int(\"0\" + significant)) / scale\n"
        "\telse:\n"
        "\t\tvar target := md_fixed(kept, point, 1076)\n"
        "\t\tvar low := 0\n"
        "\t\tvar high := 0x7FEFFFFFFFFFFFFF\n"
        "\t\twhile low < high:\n"
        "\t\t\tvar middle := low + (high - low + 1) / 2\n"
        "\t\t\tif md_decimal_compare(md_exact(md_f64(middle), 1076), target) <= 0:\n"
        "\t\t\t\tlow = middle\n"
        "\t\t\telse:\n"
        "\t\t\t\thigh = middle - 1\n"
        "\t\tresult = md_f64(low)\n"
        "\t\tif low < 0x7FEFFFFFFFFFFFFF:\n"
        "\t\t\tvar twice := md_decimal_sum(target, target)\n"
        "\t\t\tvar order := md_decimal_compare(twice, md_decimal_sum(md_exact(result, 1076), md_exact(md_f64(low + 1), 1076)))\n"
        "\t\t\tif order > 0 or (order == 0 and low % 2 == 1):\n"
        "\t\t\t\tresult = md_f64(low + 1)\n"
        "\treturn -result if value < 0 else result\n",
        NULL};

static const char *const GD_FLOOR_DIVIDE[] = {
        "static func md_floor_divide(a: int, b: int) -> int:\n"
        "\tif b == 0:\n"
        "\t\tmd_failure(\"integer division by zero\")\n"
        "\tif b == -1:\n"
        "\t\treturn -a\n"
        "\t@warning_ignore(\"integer_division\")\n"
        "\tvar q := a / b\n"
        "\tif a % b != 0 and (a < 0) != (b < 0):\n"
        "\t\tq -= 1\n"
        "\treturn q\n",
        NULL};

static const char *const GD_MODULO[] = {
        "static func md_modulo(a: int, b: int) -> int:\n"
        "\tif b == 0:\n"
        "\t\tmd_failure(\"integer modulo by zero\")\n"
        "\tif b == -1:\n"
        "\t\treturn 0\n"
        "\tvar r := a % b\n"
        "\tif r != 0 and (r < 0) != (b < 0):\n"
        "\t\tr += b\n"
        "\treturn r\n",
        NULL};

static const char *const GD_FLOAT_DIVIDE[] = {
        "static func md_float_divide(a: float, b: float) -> float:\n"
        "\tif b == 0:\n"
        "\t\tmd_failure(\"float division by zero\")\n"
        "\treturn a / b\n",
        NULL};

static const char *const GD_FLOAT_FLOOR[] = {
        "static func md_float_floor(a: float, b: float) -> float:\n"
        "\tif b == 0:\n"
        "\t\tmd_failure(\"float floor division by zero\")\n"
        "\tvar r := fmod(a, b)\n"
        "\tvar q := (a - r) / b\n"
        "\tif r != 0 and (r < 0) != (b < 0):\n"
        "\t\tq -= 1\n"
        "\tif q == 0:\n"
        "\t\tvar quotient := a / b\n"
        "\t\treturn -absf(q) if quotient < 0 or (quotient == 0 and 1.0 / quotient < 0) else absf(q)\n"
        "\tvar whole := floorf(q)\n"
        "\treturn whole + 1 if q - whole > 0.5 else whole\n",
        NULL};

static const char *const GD_FLOAT_MODULO[] = {
        "static func md_float_modulo(a: float, b: float) -> float:\n"
        "\tif b == 0:\n"
        "\t\tmd_failure(\"float modulo by zero\")\n"
        "\tvar r := fmod(a, b)\n"
        "\tif r == 0:\n"
        "\t\treturn absf(r) if b > 0 else -absf(r)\n"
        "\tif (r < 0) != (b < 0):\n"
        "\t\tr += b\n"
        "\treturn r\n",
        NULL};

static const char *const GD_POWER[] = {
        "static func md_power(base: int, exponent: int) -> int:\n"
        "\tif exponent < 0:\n"
        "\t\tmd_failure(\"negative exponent for an int power\")\n"
        "\tvar result := 1\n"
        "\twhile exponent > 0:\n"
        "\t\tif exponent & 1:\n"
        "\t\t\tresult *= base\n"
        "\t\texponent >>= 1\n"
        "\t\tif exponent > 0:\n"
        "\t\t\tbase *= base\n"
        "\treturn result\n",
        NULL};

static const char *const GD_REPEAT[] = {
        "static func md_repeat(text: String, count: int) -> String:\n"
        "\treturn text.repeat(count) if count > 0 else \"\"\n",
        NULL};

static const char *const GD_MIN[] = {
        "static func md_min(a, b):\n"
        "\treturn b if b < a else a\n",
        NULL};

static const char *const GD_MAX[] = {
        "static func md_max(a, b):\n"
        "\treturn b if b > a else a\n",
        NULL};

static const char *const GD_ROUND_INT[] = {
        "## round(): ties go to the even neighbour, as in Python.\n"
        "static func md_round_int(value: float) -> int:\n"
        "\tvar whole := floorf(value)\n"
        "\tvar fraction := value - whole\n"
        "\tif fraction > 0.5 or (fraction == 0.5 and fmod(whole, 2.0) != 0):\n"
        "\t\twhole += 1\n"
        "\tif not (whole >= -pow(2.0, 63.0) and whole < pow(2.0, 63.0)):\n"
        "\t\tmd_failure(\"cannot convert float to int\")\n"
        "\treturn int(whole)\n",
        NULL};

static const char *const GD_RANGE_STEP[] = {
        "static func md_range_step(step: int) -> int:\n"
        "\tif step == 0:\n"
        "\t\tmd_failure(\"range() step must not be zero\")\n"
        "\treturn step\n",
        NULL};

static const char *const GD_NEXT_RANGE[] = {
        "## The next value of a range, or its stop when the step would pass the largest int.\n"
        "static func md_next_range(position: int, step: int, stop: int) -> int:\n"
        "\tif step > 0 and position > 9223372036854775807 - step:\n"
        "\t\treturn stop\n"
        "\tif step < 0 and position < (-9223372036854775807 - 1) - step:\n"
        "\t\treturn stop\n"
        "\treturn position + step\n",
        NULL};

static void expression(Emitter *out, size_t index);
static void block(Emitter *out, MdBlock body, unsigned depth);

static void put_all(Emitter *out, const char *const *chunks) {
    for (; *chunks; ++chunks) put(out, *chunks);
    put(out, "\n\n");
}

static const char *type_name(MdType type) {
    switch (type) {
    case MD_INT: return "int";
    case MD_FLOAT: return "float";
    case MD_BOOL: return "bool";
    case MD_TEXT: return "String";
    }
    return "Variant";
}

static void variable(Emitter *out, size_t index) {
    numbered_name(out, "md_var_", index);
}

static void function_name(Emitter *out, const MdFunction *function) {
    put(out, "md_function_");
    put(out, function->name);
}

static void value(Emitter *out, size_t index) {
    out->bare = true;
    expression(out, index);
}

static void arguments(Emitter *out, size_t first) {
    for (size_t a = first; a != SIZE_MAX; a = out->program->arguments[a].next) {
        if (a != first) put(out, ", ");
        value(out, out->program->arguments[a].expression);
    }
}

static void call1(Emitter *out, const char *name, size_t operand) {
    put(out, name); put(out, "("); value(out, operand); put(out, ")");
}

/* Godot reads a float literal exactly only while all its digits fit its 18-digit, 2^53 reader: longer ones are
 * written as their IEEE-754 bits. */
static void float_value(Emitter *out, double value) {
    char text[40];
    for (int precision = 1; precision <= 17; ++precision) {
        snprintf(text, sizeof(text), "%.*g", precision, value);
        if (strtod(text, NULL) == value) break;
    }
    char literal[48];
    snprintf(literal, sizeof(literal), "%s%s", text, strpbrk(text, ".e") ? "" : ".0");
    int all = 0, significant = 0;
    bool started = false;
    for (const char *p = literal; *p; ++p) {
        if (*p < '0' || *p > '9') continue;
        ++all;
        started |= *p != '0';
        if (started) ++significant;
    }
    bool negative_zero = value == 0 && signbit(value);
    if (!strchr(literal, 'e') && !negative_zero && all <= 18 && significant <= 15) {
        put(out, literal);
        return;
    }
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    /* GDScript's hex literals stop at the largest int: a set sign bit is written as a negative number. */
    if (bits == UINT64_C(0x8000000000000000)) put(out, "md_f64(-0x7FFFFFFFFFFFFFFF - 1)");
    else if (bits >> 63) putf(out, "md_f64(-0x%016" PRIX64 ")", (uint64_t)(0 - bits));
    else putf(out, "md_f64(0x%016" PRIX64 ")", bits);
}

static const char *operator_token(MdExprKind kind) {
    switch (kind) {
    case MD_ADD: case MD_CONCAT: return " + ";
    case MD_SUBTRACT: return " - ";
    case MD_MULTIPLY: return " * ";
    case MD_EQUAL: return " == ";
    case MD_NOT_EQUAL: return " != ";
    case MD_LESS: return " < ";
    case MD_LESS_EQUAL: return " <= ";
    case MD_GREATER: return " > ";
    case MD_GREATER_EQUAL: return " >= ";
    case MD_AND: return " and ";
    case MD_OR: return " or ";
    default: return NULL;
    }
}

static const char *helper_name(const MdExpr *expr) {
    bool real = expr->type == MD_FLOAT;
    switch (expr->kind) {
    case MD_FLOOR_DIVIDE: return real ? "md_float_floor" : "md_floor_divide";
    case MD_MODULO: return real ? "md_float_modulo" : "md_modulo";
    case MD_DIVIDE: return "md_float_divide";
    case MD_POWER: return "md_power";
    case MD_REPEAT: return "md_repeat";
    case MD_MIN: return "md_min";
    case MD_MAX: return "md_max";
    case MD_ROUND_TO: return "md_round_to";
    default: return NULL;
    }
}

static void expression(Emitter *out, size_t index) {
    const MdProgram *program = out->program;
    const MdExpr *expr = &program->expressions[index];
    bool paren = wrap(out);
    switch (expr->kind) {
    case MD_INTEGER:
        if (expr->value.integer == INT64_MIN) put(out, "(-9223372036854775807 - 1)");
        else putf(out, expr->value.integer < 0 && paren ? "(%" PRId64 ")" : "%" PRId64, expr->value.integer);
        break;
    case MD_FLOAT_LITERAL: float_value(out, expr->value.floating); break;
    case MD_BOOLEAN: put(out, expr->value.boolean ? "true" : "false"); break;
    case MD_STRING: quoted(out, expr->value.text, NULL, ESCAPE_BIDI, "\\u%04X"); break;
    case MD_VARIABLE: variable(out, expr->value.variable); break;
    case MD_BIND: {
        /* A lambda takes the bound value once before evaluating its body. */
        size_t target = expr->value.binding.variable;
        put(out, "(func("); variable(out, target); put(out, ": ");
        put(out, type_name(program->variables[target].type)); put(out, ") -> ");
        put(out, type_name(expr->type)); put(out, ": return ");
        value(out, expr->value.binding.body); put(out, ").call(");
        value(out, expr->value.binding.initializer); put(out, ")");
        break;
    }
    case MD_CALL:
        function_name(out, &program->functions[expr->value.call.function]);
        put(out, "("); arguments(out, expr->value.call.first_argument); put(out, ")");
        break;
    case MD_TO_TEXT: {
        MdType from = program->expressions[expr->value.operands.left].type;
        if (from == MD_TEXT) {
            out->bare = !paren;
            expression(out, expr->value.operands.left);
        } else call1(out, from == MD_INT ? "str" : from == MD_BOOL ? "md_bool_text" : "md_float_text",
                     expr->value.operands.left);
        break;
    }
    case MD_FAILURE:
        put(out, "md_abort(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_CHAR:
        put(out, "md_utf8_char(");
        value(out, expr->value.operands.left);
        put(out, ")");
        break;
    case MD_UTF8_BYTE:
        put(out, "md_utf8_byte(");
        value(out, expr->value.operands.left);
        put(out, ", ");
        value(out, expr->value.operands.right);
        put(out, ")");
        break;
    case MD_LENGTH: {
        size_t operand = expr->value.operands.left;
        bool atom = program->expressions[operand].kind == MD_VARIABLE || program->expressions[operand].kind == MD_CALL;
        if (!atom) put(out, "(");
        value(out, operand);
        put(out, atom ? ".length()" : ").length()");
        break;
    }
    case MD_TO_FLOAT: call1(out, "float", expr->value.operands.left); break;
    case MD_ABS: call1(out, expr->type == MD_INT ? "absi" : "absf", expr->value.operands.left); break;
    case MD_ROUND_INT: call1(out, "md_round_int", expr->value.operands.left); break;
    case MD_NOT:
        put(out, paren ? "(not " : "not "); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    case MD_NEGATE: {
        const MdExpr *operand = &program->expressions[expr->value.operands.left];
        if (operand->kind == MD_FLOAT_LITERAL && operand->value.floating == 0) {
            float_value(out, -0.0); /* Godot keeps one constant for 0.0 and -0.0 */
            break;
        }
        put(out, paren ? "(-" : "-"); expression(out, expr->value.operands.left); put(out, paren ? ")" : "");
        break;
    }
    default: {
        size_t left = expr->value.operands.left, right = expr->value.operands.right;
        const char *helper = helper_name(expr);
        if (helper) {
            put(out, helper); put(out, "(");
            value(out, left); put(out, ", "); value(out, right); put(out, ")");
            break;
        }
        const char *op = operator_token(expr->kind);
        if (!op) {
            out->ok = false;
            return;
        }
        if (paren) put(out, "(");
        out->bare = same_chain(program, expr, left);
        expression(out, left); put(out, op); expression(out, right);
        if (paren) put(out, ")");
        break;
    }
    }
}

static void body_block(Emitter *out, MdBlock body, unsigned depth) {
    if (empty_block(body)) {
        indent_by(out, depth, "\t");
        put(out, "pass\n");
    } else block(out, body, depth);
}

static void if_chain(Emitter *out, const MdStatement *statement, unsigned depth, bool elif) {
    put(out, elif ? "elif " : "if "); value(out, statement->value.branch.condition); put(out, ":\n");
    body_block(out, statement->value.branch.body, depth + 1);
    MdBlock alternate = statement->value.branch.alternate;
    const MdStatement *next = else_if(out->program, alternate);
    if (next) {
        indent_by(out, depth, "\t");
        if_chain(out, next, depth, true);
        return;
    }
    if (!empty_block(alternate)) {
        indent_by(out, depth, "\t"); put(out, "else:\n");
        block(out, alternate, depth + 1);
    }
}

static void limit(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.literal_stop) value(out, statement->value.range.stop);
    else putf(out, "md_stop_%zu", index);
}

static void step_value(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index) {
    if (shape.known_step) value(out, statement->value.range.step);
    else putf(out, "md_step_%zu", index);
}

static void advance(Emitter *out, const MdStatement *statement, RangeShape shape, size_t index, bool cursor) {
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, statement->value.range.variable);
    if (shape.unit_step) {
        put(out, shape.ascending ? " += 1\n" : " -= 1\n");
        return;
    }
    put(out, " = md_next_range(");
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, statement->value.range.variable);
    put(out, ", "); step_value(out, statement, shape, index);
    put(out, ", "); limit(out, statement, shape, index); put(out, ")\n");
}

/* GDScript's own range() wraps past the largest int, so ranges are while loops. When the body continues or
 * assigns the loop variable, a separate cursor advances first, so `continue` keeps the step. */
static void range_loop(Emitter *out, const MdStatement *statement, size_t index, unsigned depth) {
    const MdProgram *program = out->program;
    RangeShape shape = range_shape(program, statement);
    bool cursor = shape.own_cursor || loop_continues(program, statement->value.range.body);
    size_t target = statement->value.range.variable;
    put(out, "var ");
    if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
    put(out, ": int = "); value(out, statement->value.range.start); put(out, "\n");
    if (!shape.literal_stop) {
        indent_by(out, depth, "\t");
        putf(out, "var md_stop_%zu: int = ", index); value(out, statement->value.range.stop); put(out, "\n");
    }
    if (!shape.known_step) {
        indent_by(out, depth, "\t");
        putf(out, "var md_step_%zu: int = md_range_step(", index); value(out, statement->value.range.step); put(out, ")\n");
    }
    indent_by(out, depth, "\t");
    put(out, "while ");
    if (shape.known_step) {
        if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
        put(out, shape.ascending ? " < " : " > "); limit(out, statement, shape, index);
    } else {
        for (int pass = 0; pass < 2; ++pass) {
            putf(out, pass ? " or (md_step_%zu < 0 and " : "(md_step_%zu > 0 and ", index);
            if (cursor) putf(out, "md_cursor_%zu", index); else variable(out, target);
            put(out, pass ? " > " : " < "); limit(out, statement, shape, index); put(out, ")");
        }
    }
    put(out, ":\n");
    if (cursor) {
        indent_by(out, depth + 1, "\t");
        put(out, "var "); variable(out, target); putf(out, ": int = md_cursor_%zu\n", index);
        indent_by(out, depth + 1, "\t");
        advance(out, statement, shape, index, true);
    }
    if (empty_block(statement->value.range.body) && cursor) return;
    if (empty_block(statement->value.range.body)) {
        indent_by(out, depth + 1, "\t");
        advance(out, statement, shape, index, false);
        return;
    }
    block(out, statement->value.range.body, depth + 1);
    if (!cursor && !block_ends(program, statement->value.range.body)) {
        indent_by(out, depth + 1, "\t");
        advance(out, statement, shape, index, false);
    }
}

static void block(Emitter *out, MdBlock body, unsigned depth) {
    const MdProgram *program = out->program;
    for (size_t i = body.first; i < body.past && out->ok; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        indent_by(out, depth, "\t");
        switch (statement->kind) {
        case MD_DECLARE: {
            size_t target = statement->value.assignment.variable;
            put(out, "var "); variable(out, target); put(out, ": ");
            put(out, type_name(program->variables[target].type)); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        }
        case MD_ASSIGN:
            variable(out, statement->value.assignment.variable); put(out, " = ");
            value(out, statement->value.assignment.expression); put(out, "\n");
            break;
        case MD_PRINT:
            put(out, "md_print(["); arguments(out, statement->value.first_argument); put(out, "])\n");
            break;
        case MD_IF:
            if_chain(out, statement, depth, false);
            break;
        case MD_WHILE:
            put(out, "while "); value(out, statement->value.branch.condition); put(out, ":\n");
            body_block(out, statement->value.branch.body, depth + 1);
            break;
        case MD_RANGE:
            range_loop(out, statement, i, depth);
            break;
        case MD_RETURN:
            put(out, "return "); value(out, statement->value.expression); put(out, "\n");
            break;
        case MD_BREAK: put(out, "break\n"); break;
        case MD_CONTINUE: put(out, "continue\n"); break;
        case MD_PASS: put(out, "pass\n"); break;
        case MD_PARALLEL_SUM: out->ok = false; break;
        }
        if (statement_ends(program, statement)) break;
    }
}

static bool fails(const Usage *use) {
    return use->any[MD_FAILURE] || use->on_int[MD_FLOOR_DIVIDE] || use->on_int[MD_MODULO] || use->any[MD_DIVIDE] ||
        use->on_float[MD_FLOOR_DIVIDE] || use->on_float[MD_MODULO] || use->any[MD_POWER] ||
        use->any[MD_ROUND_INT] || use->any[MD_ROUND_TO] || use->range;
}

static bool needs_bits(const MdProgram *program) {
    for (size_t i = 0; i < program->expression_count; ++i) {
        const MdExpr *expr = &program->expressions[i];
        if (expr->kind == MD_FLOAT_LITERAL || expr->kind == MD_NEGATE) return true;
    }
    return false;
}

static void runtime(Emitter *out, const MdProgram *program, const Usage *use) {
    if (use->any[MD_FAILURE]) {
        put(out, "static func md_abort(message: String) -> String:\n"
                 "\tmd_failure(message)\n"
                 "\treturn \"\"\n"
                 "\n");
    }
    if (use->any[MD_UTF8_CHAR]) {
        put(out, "static func md_utf8_char(code: int) -> String:\n"
                 "\tif code <= 0 or code > 0x10ffff or (code >= 0xd800 and code <= 0xdfff):\n"
                 "\t\treturn \"\"\n"
                 "\treturn String.chr(code)\n"
                 "\n");
    }
    if (use->any[MD_UTF8_BYTE]) {
        put(out, "static func md_utf8_byte(text: String, offset: int) -> int:\n"
                 "\tvar bytes := text.to_utf8_buffer()\n"
                 "\tif offset < 0 or offset >= bytes.size():\n"
                 "\t\treturn -1\n"
                 "\treturn bytes[offset]\n"
                 "\n");
    }
    bool decimal = use->float_text || use->any[MD_ROUND_TO];
    if (fails(use)) put_all(out, GD_FAILURE);
    if (use->print) {
        put(out, "static func md_print(values: Array) -> void:\n"
                 "\tvar parts := PackedStringArray()\n"
                 "\tfor value in values:\n"
                 "\t\tmatch typeof(value):\n"
                 "\t\t\tTYPE_BOOL:\n"
                 "\t\t\t\tparts.append(md_bool_text(value))\n"
                 "\t\t\tTYPE_INT:\n"
                 "\t\t\t\tparts.append(str(value))\n");
        if (use->printed[MD_FLOAT]) {
            put(out, "\t\t\tTYPE_FLOAT:\n"
                     "\t\t\t\tparts.append(md_float_text(value))\n");
        }
        put(out, "\t\t\t_:\n"
                 "\t\t\t\tparts.append(value)\n"
                 "\tprint(\" \".join(parts))\n\n\n");
    }
    if (use->print || use->text_of[MD_BOOL]) put_all(out, GD_BOOL_TEXT);
    if (decimal || needs_bits(program)) put_all(out, GD_F64);
    if (decimal) put_all(out, GD_DECIMAL);
    if (use->float_text) put_all(out, GD_FLOAT_TEXT);
    if (use->any[MD_ROUND_TO]) put_all(out, GD_ROUND_TO);
    if (use->on_int[MD_FLOOR_DIVIDE]) put_all(out, GD_FLOOR_DIVIDE);
    if (use->on_int[MD_MODULO]) put_all(out, GD_MODULO);
    if (use->any[MD_DIVIDE]) put_all(out, GD_FLOAT_DIVIDE);
    if (use->on_float[MD_FLOOR_DIVIDE]) put_all(out, GD_FLOAT_FLOOR);
    if (use->on_float[MD_MODULO]) put_all(out, GD_FLOAT_MODULO);
    if (use->any[MD_POWER]) put_all(out, GD_POWER);
    if (use->any[MD_REPEAT]) put_all(out, GD_REPEAT);
    if (use->any[MD_MIN]) put_all(out, GD_MIN);
    if (use->any[MD_MAX]) put_all(out, GD_MAX);
    if (use->any[MD_ROUND_INT]) put_all(out, GD_ROUND_INT);
    if (use->range) {
        put_all(out, GD_RANGE_STEP);
        put_all(out, GD_NEXT_RANGE);
    }
}

static bool emit(const MdProgram *program, const MdOutput *destination) {
    MdWrite write = destination->write;
    void *output = destination->context;
    Emitter out = {write, output, program, true, false};
    Usage use = program_usage(program);
    put(&out, "# Generated by Markdown Code.\n"
              "# Run with: godot --headless --no-header --script <file>.gd (Godot 4.3+)\n"
              "extends SceneTree\n\n");
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        size_t target = program->statements[i].value.assignment.variable;
        put(&out, "static var "); variable(&out, target); put(&out, ": ");
        put(&out, type_name(program->variables[target].type)); put(&out, "\n");
    }
    if (program->constants.first != program->constants.past) put(&out, "\n\n");
    runtime(&out, program, &use);
    for (size_t i = 0; i < program->function_count; ++i) {
        const MdFunction *function = &program->functions[i];
        put(&out, "static func "); function_name(&out, function); put(&out, "(");
        for (size_t j = 0; j < function->parameter_count; ++j) {
            size_t parameter = function->first_parameter + j;
            if (j) put(&out, ", ");
            variable(&out, parameter); put(&out, ": "); put(&out, type_name(program->variables[parameter].type));
        }
        put(&out, ") -> "); put(&out, type_name(function->type)); put(&out, ":\n");
        body_block(&out, function->body, 1);
        put(&out, "\n\n");
    }
    put(&out, "static func md_main() -> void:\n");
    for (size_t i = program->constants.first; i < program->constants.past; i = program->statements[i].next) {
        const MdStatement *statement = &program->statements[i];
        put(&out, "\t"); variable(&out, statement->value.assignment.variable); put(&out, " = ");
        value(&out, statement->value.assignment.expression); put(&out, "\n");
    }
    if (program->constants.first == program->constants.past || !empty_block(program->main)) {
        body_block(&out, program->main, 1);
    }
    put(&out, "\n\n");
    if (fails(&use)) {
        put(&out, "func _initialize() -> void:\n"
                  "\tvar worker := Thread.new()\n"
                  "\tworker.start(md_main)\n"
                  "\twhile worker.is_alive() and not md_failed:\n"
                  "\t\tOS.delay_msec(1)\n"
                  "\tif md_failed:\n"
                  "\t\tquit(1) # the worker stays parked where the program failed\n"
                  "\t\treturn\n"
                  "\tworker.wait_to_finish()\n"
                  "\tquit()\n");
    } else {
        put(&out, "func _initialize() -> void:\n\tmd_main()\n\tquit()\n");
    }
    return out.ok;
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator generator = {ALGODOWN_GENERATOR_ABI, "gdscript", ".gd", emit, true, false};
    return &generator;
}
