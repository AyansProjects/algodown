# Scalar fixed-point formatting and grouping for imported Python routines.

def md_import_py_ascii_char(code: int) -> str:
    if 48 <= code and code <= 57:
        return str(code - 48)
    if code == 45:
        return "-"
    if code == 43:
        return "+"
    if code == 46:
        return "."
    if code == 69:
        return "E"
    if code == 101:
        return "e"
    if code == 95:
        return "_"
    if code == 65:
        return "A"
    if code == 97:
        return "a"
    if code == 70:
        return "F"
    if code == 102:
        return "f"
    if code == 73:
        return "I"
    if code == 105:
        return "i"
    if code == 78:
        return "N"
    if code == 110:
        return "n"
    if code == 84:
        return "T"
    if code == 116:
        return "t"
    if code == 89:
        return "Y"
    if code == 121:
        return "y"
    if code == 32:
        return " "
    if code == 9:
        return "\t"
    if code == 10:
        return "\n"
    if code == 13:
        return "\r"
    return ""

def md_import_py_digits(text: str, first: int, stop: int) -> str:
    result = ""
    for offset in range(first, stop):
        result += str(utf8_byte(text, offset) - 48)
    return result

def md_import_py_scale_decimal(text: str, base: int, exponent: int) -> str:
    step_limit = 32
    if base == 5:
        step_limit = 13
    while exponent > 0:
        step = min(exponent, step_limit)
        text = md_import_py_decimal_times(text, base ** step)
        exponent -= step
    return text

def md_import_py_decimal_round(text: str, width: int) -> str:
    if width < 0:
        return "0"
    if width >= len(text):
        return text + "0" * (width - len(text))
    carry = 0
    next_digit = utf8_byte(text, width)
    if next_digit > 53:
        carry = 1
    elif next_digit == 53:
        if width > 0:
            carry = (utf8_byte(text, width - 1) - 48) % 2
        for offset in range(width + 1, len(text)):
            if utf8_byte(text, offset) != 48:
                carry = 1
                break
    if width == 0:
        return str(carry)
    result = ""
    for offset in range(width - 1, -1, -1):
        digit = utf8_byte(text, offset) - 48 + carry
        result = str(digit % 10) + result
        carry = digit // 10
    if carry != 0:
        return "1" + result
    return result

def md_import_py_fixed(value: float, places: int) -> str:
    magnitude = abs(value)
    prefix = ""
    # Float repr is needed only for a negative zero.
    if value < 0.0 or (value == 0.0 and str(value) == "-0.0"):
        prefix = "-"
    if magnitude >= 4503599627370496.0:
        whole = md_import_py_numeric_float(value)
        if places == 0:
            return whole
        return whole + "." + "0" * places
    coefficient = "0"
    if magnitude > 0.0 and (places > 30 or magnitude >= 1e-31):
        exponent = 0
        while magnitude < 68719476736.0:
            magnitude *= 65536.0
            exponent += 16
        while magnitude < 4503599627370496.0:
            magnitude *= 2.0
            exponent += 1
        exact = md_import_py_scale_decimal(str(round(magnitude)), 5, exponent)
        coefficient = md_import_py_decimal_round(exact, len(exact) + places - exponent)
    if places == 0:
        return prefix + coefficient
    coefficient = "0" * max(0, places + 1 - len(coefficient)) + coefficient
    boundary = len(coefficient) - places
    return prefix + md_import_py_digits(coefficient, 0, boundary) + "." + md_import_py_digits(coefficient, boundary, len(coefficient))

def md_import_py_accumulate(text: str, first: int, stop: int) -> int:
    result = 0
    for offset in range(first, stop):
        result = result * 10 + (utf8_byte(text, offset) - 48)
    return result

def md_import_py_scale_float(value: float, base: float, exponent: int) -> float:
    if base == 2.0:
        while exponent >= 32:
            value *= 4294967296.0
            exponent -= 32
        while exponent <= -32:
            value = value / 4294967296.0
            exponent += 32
    while exponent > 0:
        value *= base
        exponent -= 1
    while exponent < 0:
        value = value / base
        exponent += 1
    return value

def md_import_py_decimal_float(text: str, exponent: int) -> float:
    width = len(text)
    lead = min(15, width)
    significand = md_import_py_accumulate(text, 0, lead)
    if significand == 0 or width + exponent < -323:
        return 0.0
    if width <= 15 and abs(exponent) <= 22:
        divisor = 1.0
        for step in range(abs(exponent)):
            divisor *= 10.0
        if exponent < 0:
            return significand / divisor
        return significand * divisor
    estimate = md_import_py_scale_float(significand, 10.0, exponent + width - lead)
    if estimate > 1.7976931348623157e308:
        estimate = 1.7976931348623157e308
    binary_power = 0
    while estimate >= 38685626227668133590597632.0:
        estimate = estimate / 4294967296.0
        binary_power += 32
    while estimate >= 9007199254740992.0:
        estimate = estimate / 2.0
        binary_power += 1
    while estimate < 1048576.0 and binary_power >= -1042:
        estimate *= 4294967296.0
        binary_power -= 32
    while estimate < 4503599627370496.0 and binary_power > -1074:
        estimate *= 2.0
        binary_power -= 1
    exact = text
    decimal_power = exponent
    if binary_power < 0:
        exact = md_import_py_scale_decimal(exact, 2, -binary_power)
    else:
        exact = md_import_py_scale_decimal(exact, 5, binary_power)
        decimal_power -= binary_power
    # A rounded estimate can land above an exact power of two. Use the
    # preceding binade when the exact significand is below 2**52.
    target = len(exact) + decimal_power
    leading = 0
    if target == 16:
        leading = md_import_py_accumulate(exact + "0" * max(0, 16 - len(exact)), 0, 16)
    if binary_power > -1074 and (target < 16 or (target == 16 and leading < 4503599627370496)):
        exact = md_import_py_decimal_times(exact, 2)
        binary_power -= 1
    elif target > 16 or leading >= 9007199254740992:
        exact = md_import_py_decimal_times(exact, 5)
        decimal_power -= 1
        binary_power += 1
    rounded = md_import_py_decimal_round(exact, len(exact) + decimal_power)
    return md_import_py_scale_float(md_import_py_accumulate(rounded, 0, len(rounded)), 2.0, binary_power)

def md_import_py_format_float(form: str, exponent_at: int) -> float:
    start = 0
    if utf8_byte(form, 0) == 45:
        start = 1
    digits = md_import_py_digits(form, start, exponent_at)
    sign_at = exponent_at + 1
    value = 0.0
    if utf8_byte(form, sign_at) == 45:
        value = md_import_py_decimal_float(digits, -md_import_py_accumulate(form, sign_at + 1, len(form)))
    else:
        value = md_import_py_decimal_float(digits, md_import_py_accumulate(form, sign_at, len(form)))
    if start == 1:
        return -value
    return value

def md_import_py_format_marker(text: str, code: int) -> int:
    for offset in range(len(text)):
        if utf8_byte(text, offset) == code:
            return offset
    return len(text)

def md_import_py_group(text: str, thousands: str, decimal: str) -> str:
    first = 0
    if utf8_byte(text, 0) == 45 or utf8_byte(text, 0) == 43 or utf8_byte(text, 0) == 32:
        first = 1
    stop = first
    while 48 <= utf8_byte(text, stop) and utf8_byte(text, stop) <= 57:
        stop += 1
    result = ""
    for offset in range(len(text)):
        code = utf8_byte(text, offset)
        if first < offset and offset < stop and (stop - offset) % 3 == 0:
            result += thousands
        if code == 46:
            result += decimal
        else:
            result += md_import_py_ascii_char(code)
    return result

def md_import_py_local_number(text: str, thousands: str, decimal: str) -> str:
    # The importer verifies that the separator table holds single-byte strings.
    thousands_code = utf8_byte(thousands, 0)
    decimal_code = utf8_byte(decimal, 0)
    changes = False
    offset = 0
    while utf8_byte(text, offset) != -1:
        code = utf8_byte(text, offset)
        if code == thousands_code or code == decimal_code:
            changes = True
            break
        offset += 1
    if not changes:
        return text
    result = ""
    offset = 0
    while utf8_byte(text, offset) != -1:
        code = md_import_py_codepoint(text, offset)
        offset += md_import_py_utf8_width(text, offset)
        if code == thousands_code:
            continue
        if code == decimal_code:
            result += "."
        else:
            result += utf8_char(code)
    return result

def md_import_py_comma_float(value: float, places: int, thousands: str, decimal: str) -> str:
    if places < 0:
        return md_import_py_group(str(value), thousands, decimal)
    return md_import_py_group(md_import_py_fixed(value, places), thousands, decimal)

def md_import_py_comma_integer(value: str, places: int, thousands: str, decimal: str) -> str:
    if places < 0:
        return md_import_py_group(value, thousands, decimal)
    start = 0
    if utf8_byte(value, 0) == 45:
        start = 1
    binary = md_import_py_decimal_float(md_import_py_digits(value, start, len(value)), 0)
    if start == 1:
        binary = -binary
    return md_import_py_comma_float(binary, places, thousands, decimal)

def md_import_py_ceil_text(value: float) -> str:
    truncated = md_import_py_numeric_float(value)
    if value < 4503599627370496.0:
        nearest = round(value)
        if nearest < value:
            nearest += 1
        return str(nearest)
    return truncated

def md_import_py_scientific_parts(digits: str, places: int, exponent: int) -> str:
    coefficient = digits
    if len(coefficient) - 1 > places:
        coefficient = md_import_py_digits(coefficient, 0, places + 1)
        exponent += 1
    first = str(utf8_byte(coefficient, 0) - 48)
    if places > 0:
        padding = places - (len(coefficient) - 1)
        first += "." + md_import_py_digits(coefficient, 1, len(coefficient)) + "0" * padding
    return first + "e" + str(exponent)

def md_import_py_scientific_quick(magnitude: float, places: int) -> str:
    exponent = 0
    while magnitude >= 1e100:
        magnitude = magnitude / 1e100
        exponent += 100
    while magnitude >= 1e10:
        magnitude = magnitude / 1e10
        exponent += 10
    while magnitude >= 10.0:
        magnitude = magnitude / 10.0
        exponent += 1
    while magnitude < 1e-100:
        magnitude *= 1e100
        exponent -= 100
    while magnitude < 1e-10:
        magnitude *= 1e10
        exponent -= 10
    while magnitude < 1.0:
        magnitude *= 10.0
        exponent -= 1
    scaled = md_import_py_scale_float(magnitude, 10.0, places)
    rounded = round(scaled)
    # The at most 32 binary64 operations above accumulate far less than
    # 1e-12 relative error. Near a rounding midpoint, use exact digits.
    if abs(scaled - rounded) + scaled * 1e-12 < 0.5:
        return md_import_py_scientific_parts(str(rounded), places, exponent)
    return ""

def md_import_py_scientific_exact(magnitude: float, places: int) -> str:
    # Form an exact decimal coefficient from the binary64 significand.
    shift = 0
    while magnitude >= 38685626227668133590597632.0:
        magnitude = magnitude / 4294967296.0
        shift += 32
    while magnitude >= 9007199254740992.0:
        magnitude = magnitude / 2.0
        shift += 1
    while magnitude < 1048576.0:
        magnitude *= 4294967296.0
        shift -= 32
    while magnitude < 4503599627370496.0:
        magnitude *= 2.0
        shift -= 1
    coefficient = str(round(magnitude))
    decimal_shift = 0
    if shift < 0:
        coefficient = md_import_py_scale_decimal(coefficient, 5, -shift)
        decimal_shift = shift
    else:
        coefficient = md_import_py_scale_decimal(coefficient, 2, shift)
    exponent = len(coefficient) + decimal_shift - 1
    # Trim the exact coefficient once, then use exact ties-to-even rounding.
    if places < len(coefficient) - 1:
        coefficient = md_import_py_decimal_round(coefficient, places + 1)
    return md_import_py_scientific_parts(coefficient, places, exponent)

def md_import_py_scientific_repr(value: float, precision: int) -> str:
    places = max(0, precision)
    prefix = ""
    if value < 0.0 or (value == 0.0 and str(value) == "-0.0"):
        prefix = "-"
    if value == 0.0:
        return prefix + md_import_py_scientific_parts("0", places, 0)
    if places <= 10:
        quick = md_import_py_scientific_quick(abs(value), places)
        if quick != "":
            return prefix + quick
    return prefix + md_import_py_scientific_exact(abs(value), places)

def md_import_py_text_part(text: str, first: int, end: int) -> str:
    result = ""
    for offset in range(first, end):
        code = utf8_byte(text, offset)
        if code >= 0 and (code < 128 or code >= 192):
            result += utf8_char(md_import_py_codepoint(text, offset))
    return result

def md_import_py_format_end(text: str) -> int:
    offset = 0
    while utf8_byte(text, offset) != -1:
        offset += md_import_py_utf8_width(text, offset)
    return offset

def md_import_py_mantissa(value: str, end: int, alternate: bool) -> str:
    if alternate:
        return md_import_py_text_part(value, 0, end)
    point = md_import_py_format_marker(value, 46)
    if point < end:
        while end > point + 1 and utf8_byte(value, end - 1) == 48:
            end -= 1
        if end == point + 1:
            end = point
    return md_import_py_text_part(value, 0, end)

def md_import_py_format_exponent(value: str, marker: int, upper: bool) -> str:
    offset = marker + 1
    sign = "+"
    if utf8_byte(value, offset) == 45:
        sign = "-"
        offset += 1
    digits = md_import_py_digits(value, offset, len(value))
    exponent = "e"
    if upper:
        exponent = "E"
    return exponent + sign + "0" * max(0, 2 - len(digits)) + digits

def md_import_py_general(value: float, precision: int, alternate: bool, upper: bool) -> str:
    significant = max(1, precision)
    representation = md_import_py_scientific_repr(value, significant - 1)
    marker = md_import_py_format_marker(representation, 101)
    offset = marker + 1
    negative = utf8_byte(representation, offset) == 45
    if negative:
        offset += 1
    exponent = md_import_py_accumulate(representation, offset, len(representation))
    if negative:
        exponent = -exponent
    if exponent < -4 or exponent >= significant:
        output = md_import_py_mantissa(representation, marker, alternate)
        if alternate and significant == 1:
            output += "."
        return output + md_import_py_format_exponent(representation, marker, upper)
    places = significant - exponent - 1
    fixed = md_import_py_fixed(value, places)
    if alternate and places == 0:
        return fixed + "."
    return md_import_py_mantissa(fixed, len(fixed), alternate)

def md_import_py_number_body(value: float, original: str, kind: int, precision: int, alternate: bool) -> str:
    # s and no presentation type preserve the original scalar spelling.
    if kind == 115 or (kind == 0 and precision < 0):
        if kind == 115 and precision >= 0:
            end = 0
            remaining = precision
            while remaining > 0 and utf8_byte(original, end) != -1:
                end += md_import_py_utf8_width(original, end)
                remaining -= 1
            return md_import_py_text_part(original, 0, end)
        return original
    if kind == 100 or kind == 105 or kind == 117:
        return md_import_py_numeric_float(value)
    upper = kind == 69 or kind == 70 or kind == 71
    places = precision
    if places < 0:
        places = 6
    scaled = value
    suffix = ""
    if kind == 37:
        scaled *= 100.0
        suffix = "%"
    special = md_import_py_nonfinite(scaled)
    if special != "":
        if special == "nan":
            if upper:
                return "NAN" + suffix
            return "nan" + suffix
        text = "inf"
        if upper:
            text = "INF"
        if special == "-inf":
            text = "-" + text
        return text + suffix
    if kind == 101 or kind == 69:
        representation = md_import_py_scientific_repr(scaled, places)
        marker = md_import_py_format_marker(representation, 101)
        output = md_import_py_text_part(representation, 0, marker)
        if alternate and places == 0:
            output += "."
        return output + md_import_py_format_exponent(representation, marker, upper)
    if kind == 103 or kind == 71 or kind == 0:
        return md_import_py_general(scaled, places, alternate, upper)
    fixed = md_import_py_fixed(scaled, places)
    if alternate and places == 0:
        fixed += "."
    return fixed + suffix

def md_import_py_numeric_field(value: float, original: str, spec: str, legacy: bool, as_text: bool) -> str:
    index = 0
    fill = " "
    align = 62
    if as_text:
        align = 60
    sign = 45
    alternate = False
    zero = False
    explicit_fill = False
    grouping = ""
    if not legacy:
        second = md_import_py_utf8_width(spec, 0)
        code = utf8_byte(spec, second)
        if code == 60 or code == 62 or code == 94 or code == 61:
            fill = utf8_char(md_import_py_codepoint(spec, 0))
            align = code
            explicit_fill = True
            index = second + 1
        else:
            code = utf8_byte(spec, 0)
            if code == 60 or code == 62 or code == 94 or code == 61:
                align = code
                index = 1
    parsing = True
    while parsing:
        code = utf8_byte(spec, index)
        if code == 43 or code == 32 or (code == 45 and not legacy):
            sign = code
        elif code == 35:
            alternate = True
        elif code == 48:
            zero = True
        elif code == 45 and legacy:
            align = 60
        else:
            parsing = False
        if parsing:
            index += 1
    if zero and not explicit_fill and align == 62:
        align = 61
        fill = "0"
    width = 0
    while 48 <= utf8_byte(spec, index) and utf8_byte(spec, index) <= 57:
        digit = utf8_byte(spec, index) - 48
        if width > (9223372036854775807 - digit) // 10:
            return fail("ValueError: format width is too large")
        width = width * 10 + digit
        index += 1
    if not legacy and (utf8_byte(spec, index) == 44 or utf8_byte(spec, index) == 95):
        grouping = utf8_char(utf8_byte(spec, index))
        index += 1
    precision = -1
    if utf8_byte(spec, index) == 46:
        index += 1
        precision = 0
        while 48 <= utf8_byte(spec, index) and utf8_byte(spec, index) <= 57:
            digit = utf8_byte(spec, index) - 48
            if precision > (9223372036854775807 - digit) // 10:
                return fail("ValueError: format precision is too large")
            precision = precision * 10 + digit
            index += 1
    kind = utf8_byte(spec, index)
    if kind == -1:
        kind = 0
    elif utf8_byte(spec, index + 1) != -1:
        return fail("ValueError: Invalid format specifier")
    if kind != 0 and kind != 115 and kind != 100 and kind != 105 and kind != 117 and kind != 101 and kind != 69 and kind != 70 and kind != 102 and kind != 103 and kind != 71 and (kind != 37 or legacy):
        return fail("ValueError: Unsupported numeric format code")
    if as_text:
        if (kind != 0 and kind != 115) or grouping != "" or sign != 45 or alternate:
            return fail("ValueError: Invalid format specifier for a string")
        kind = 115
    elif not legacy and kind == 115:
        return fail("ValueError: Unknown format code 's' for a number")
    result = md_import_py_number_body(value, original, kind, precision, alternate)
    if (kind == 100 or kind == 105 or kind == 117) and md_import_py_format_marker(original, 46) == len(original) and md_import_py_format_marker(original, 101) == len(original) and md_import_py_nonfinite(value) == "":
        result = original
    if kind != 115 and utf8_byte(result, 0) != 45:
        if sign == 43:
            result = "+" + result
        elif sign == 32:
            result = " " + result
    if grouping != "":
        ungrouped = result
        result = md_import_py_group(ungrouped, grouping, ".")
        if align == 61 and fill == "0":
            lead = utf8_byte(ungrouped, 0)
            start = 0
            if lead == 43 or lead == 45 or lead == 32:
                start = 1
            prefix = md_import_py_text_part(ungrouped, 0, start)
            digits = md_import_py_text_part(ungrouped, start, md_import_py_format_end(ungrouped))
            while len(result) < width:
                digits = "0" + digits
                result = md_import_py_group(prefix + digits, grouping, ".")
    padding = max(0, width - len(result))
    if align == 60:
        return result + fill * padding
    if align == 94:
        left = padding // 2
        return fill * left + result + fill * (padding - left)
    if align == 61:
        lead = utf8_byte(result, 0)
        if lead == 43 or lead == 45 or lead == 32:
            return utf8_char(lead) + fill * padding + md_import_py_text_part(result, 1, md_import_py_format_end(result))
    return fill * padding + result

def md_import_py_percent_format(value: float, original: str, pattern: str) -> str:
    result = ""
    offset = 0
    fields = 0
    while utf8_byte(pattern, offset) != -1:
        code = md_import_py_codepoint(pattern, offset)
        offset += md_import_py_utf8_width(pattern, offset)
        if code != 37:
            result += utf8_char(code)
            continue
        if utf8_byte(pattern, offset) == 37:
            result += "%"
            offset += 1
            continue
        first = offset
        kind = utf8_byte(pattern, offset)
        while kind != -1 and (kind == 35 or kind == 43 or kind == 45 or kind == 32 or kind == 46 or (48 <= kind and kind <= 57)):
            offset += 1
            kind = utf8_byte(pattern, offset)
        if kind == -1:
            return fail("ValueError: incomplete format")
        if fields != 0:
            return fail("TypeError: not enough arguments for format string")
        fields += 1
        offset += 1
        field = md_import_py_text_part(pattern, first, offset)
        result += md_import_py_numeric_field(value, original, field, True, False)
    if fields == 0:
        return fail("TypeError: not all arguments converted during string formatting")
    return result

def md_import_py_brace_format(value: float, original: str, pattern: str) -> str:
    result = ""
    offset = 0
    mode = 0
    while utf8_byte(pattern, offset) != -1:
        code = md_import_py_codepoint(pattern, offset)
        offset += md_import_py_utf8_width(pattern, offset)
        if (code == 123 or code == 125) and utf8_byte(pattern, offset) == code:
            result += utf8_char(code)
            offset += 1
        elif code == 123:
            key = utf8_byte(pattern, offset)
            if key == 48:
                if mode == 1:
                    return fail("ValueError: cannot switch from automatic field numbering to manual field specification")
                mode = 2
                offset += 1
            elif key == 58 or key == 125 or key == 33 or key == -1:
                if mode == 2:
                    return fail("ValueError: cannot switch from manual field specification to automatic field numbering")
                if mode == 1:
                    return fail("IndexError: replacement index 1 out of range for positional args tuple")
                mode = 1
            elif 49 <= key and key <= 57:
                return fail("IndexError: replacement index out of range for positional args tuple")
            else:
                return fail("KeyError: unknown format field")
            as_text = False
            if utf8_byte(pattern, offset) == 33:
                conversion = utf8_byte(pattern, offset + 1)
                if conversion != 115 and conversion != 114 and conversion != 97:
                    return fail("ValueError: Unknown conversion specifier")
                as_text = True
                offset += 2
            first = offset
            if utf8_byte(pattern, first) == 58:
                first += 1
            end = first
            while utf8_byte(pattern, end) != -1 and utf8_byte(pattern, end) != 125:
                end += md_import_py_utf8_width(pattern, end)
            if utf8_byte(pattern, end) != 125:
                return fail("ValueError: expected '}' before end of string")
            result += md_import_py_numeric_field(value, original, md_import_py_text_part(pattern, first, end), False, as_text)
            offset = end + 1
        elif code == 125:
            return fail("ValueError: Single '}' encountered in format string")
        else:
            result += utf8_char(code)
    return result

def md_import_py_fixed_or_percent(value: float, places: int, pattern: str | None) -> str:
    if pattern is None:
        return md_import_py_fixed(value, places)
    return md_import_py_percent_format(value, str(value), pattern)

def md_import_py_format_equals(written: str, value: float) -> bool:
    form = md_import_py_numeric_form(written, 2)
    if form == "":
        return fail("ValueError: could not convert formatted number to float") == ""
    marker = md_import_py_format_marker(form, 101)
    return marker < len(form) and md_import_py_format_float(form, marker) == value
