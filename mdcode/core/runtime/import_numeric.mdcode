# Shared scalar helpers for imported Python numeric adapters.

def md_import_py_digit(code: int) -> int:
    # Unicode decimal digit sets, Unicode 17.0.0.
    if 48 <= code and code <= 57:
        return code - 48
    if 1632 <= code and code <= 1641:
        return code - 1632
    if 1776 <= code and code <= 1785:
        return code - 1776
    if 1984 <= code and code <= 1993:
        return code - 1984
    if 2406 <= code and code <= 2415:
        return code - 2406
    if 2534 <= code and code <= 2543:
        return code - 2534
    if 2662 <= code and code <= 2671:
        return code - 2662
    if 2790 <= code and code <= 2799:
        return code - 2790
    if 2918 <= code and code <= 2927:
        return code - 2918
    if 3046 <= code and code <= 3055:
        return code - 3046
    if 3174 <= code and code <= 3183:
        return code - 3174
    if 3302 <= code and code <= 3311:
        return code - 3302
    if 3430 <= code and code <= 3439:
        return code - 3430
    if 3558 <= code and code <= 3567:
        return code - 3558
    if 3664 <= code and code <= 3673:
        return code - 3664
    if 3792 <= code and code <= 3801:
        return code - 3792
    if 3872 <= code and code <= 3881:
        return code - 3872
    if 4160 <= code and code <= 4169:
        return code - 4160
    if 4240 <= code and code <= 4249:
        return code - 4240
    if 6112 <= code and code <= 6121:
        return code - 6112
    if 6160 <= code and code <= 6169:
        return code - 6160
    if 6470 <= code and code <= 6479:
        return code - 6470
    if 6608 <= code and code <= 6617:
        return code - 6608
    if 6784 <= code and code <= 6793:
        return code - 6784
    if 6800 <= code and code <= 6809:
        return code - 6800
    if 6992 <= code and code <= 7001:
        return code - 6992
    if 7088 <= code and code <= 7097:
        return code - 7088
    if 7232 <= code and code <= 7241:
        return code - 7232
    if 7248 <= code and code <= 7257:
        return code - 7248
    if 42528 <= code and code <= 42537:
        return code - 42528
    if 43216 <= code and code <= 43225:
        return code - 43216
    if 43264 <= code and code <= 43273:
        return code - 43264
    if 43472 <= code and code <= 43481:
        return code - 43472
    if 43504 <= code and code <= 43513:
        return code - 43504
    if 43600 <= code and code <= 43609:
        return code - 43600
    if 44016 <= code and code <= 44025:
        return code - 44016
    if 65296 <= code and code <= 65305:
        return code - 65296
    if 66720 <= code and code <= 66729:
        return code - 66720
    if 68912 <= code and code <= 68921:
        return code - 68912
    if 68928 <= code and code <= 68937:
        return code - 68928
    if 69734 <= code and code <= 69743:
        return code - 69734
    if 69872 <= code and code <= 69881:
        return code - 69872
    if 69942 <= code and code <= 69951:
        return code - 69942
    if 70096 <= code and code <= 70105:
        return code - 70096
    if 70384 <= code and code <= 70393:
        return code - 70384
    if 70736 <= code and code <= 70745:
        return code - 70736
    if 70864 <= code and code <= 70873:
        return code - 70864
    if 71248 <= code and code <= 71257:
        return code - 71248
    if 71360 <= code and code <= 71369:
        return code - 71360
    if 71376 <= code and code <= 71385:
        return code - 71376
    if 71386 <= code and code <= 71395:
        return code - 71386
    if 71472 <= code and code <= 71481:
        return code - 71472
    if 71904 <= code and code <= 71913:
        return code - 71904
    if 72016 <= code and code <= 72025:
        return code - 72016
    if 72688 <= code and code <= 72697:
        return code - 72688
    if 72784 <= code and code <= 72793:
        return code - 72784
    if 73040 <= code and code <= 73049:
        return code - 73040
    if 73120 <= code and code <= 73129:
        return code - 73120
    if 73184 <= code and code <= 73193:
        return code - 73184
    if 73552 <= code and code <= 73561:
        return code - 73552
    if 90416 <= code and code <= 90425:
        return code - 90416
    if 92768 <= code and code <= 92777:
        return code - 92768
    if 92864 <= code and code <= 92873:
        return code - 92864
    if 93008 <= code and code <= 93017:
        return code - 93008
    if 93552 <= code and code <= 93561:
        return code - 93552
    if 118000 <= code and code <= 118009:
        return code - 118000
    if 120782 <= code and code <= 120791:
        return code - 120782
    if 120792 <= code and code <= 120801:
        return code - 120792
    if 120802 <= code and code <= 120811:
        return code - 120802
    if 120812 <= code and code <= 120821:
        return code - 120812
    if 120822 <= code and code <= 120831:
        return code - 120822
    if 123200 <= code and code <= 123209:
        return code - 123200
    if 123632 <= code and code <= 123641:
        return code - 123632
    if 124144 <= code and code <= 124153:
        return code - 124144
    if 124401 <= code and code <= 124410:
        return code - 124401
    if 125264 <= code and code <= 125273:
        return code - 125264
    if 130032 <= code and code <= 130041:
        return code - 130032
    return -1

def md_import_py_codepoint(text: str, offset: int) -> int:
    lead = utf8_byte(text, offset)
    if lead < 128:
        return lead
    if lead < 224:
        return (lead - 192) * 64 + utf8_byte(text, offset + 1) - 128
    if lead < 240:
        return (lead - 224) * 4096 + (utf8_byte(text, offset + 1) - 128) * 64 + utf8_byte(text, offset + 2) - 128
    return (lead - 240) * 262144 + (utf8_byte(text, offset + 1) - 128) * 4096 + (utf8_byte(text, offset + 2) - 128) * 64 + utf8_byte(text, offset + 3) - 128

def md_import_py_utf8_width(text: str, offset: int) -> int:
    lead = utf8_byte(text, offset)
    if lead < 128:
        return 1
    if lead < 224:
        return 2
    if lead < 240:
        return 3
    return 4

def md_import_py_skip_space(text: str, offset: int) -> int:
    code = md_import_py_codepoint(text, offset)
    while (9 <= code and code <= 13) or code == 32 or code == 133 or code == 160 or code == 5760 or (8192 <= code and code <= 8202) or code == 8232 or code == 8233 or code == 8239 or code == 8287 or code == 12288:
        offset += md_import_py_utf8_width(text, offset)
        code = md_import_py_codepoint(text, offset)
    return offset

def md_import_py_ascii_lower(text: str, offset: int) -> int:
    code = utf8_byte(text, offset)
    if 65 <= code and code <= 90:
        return code + 32
    return code

def md_import_py_catalog_matches(locale: str, key: str, alias: str) -> bool:
    if locale == key:
        return True
    if md_import_py_ascii_lower(locale, 0) != md_import_py_ascii_lower(key, 0):
        return False
    width = len(key)
    territory = False
    same = True
    for offset in range(width):
        if utf8_byte(key, offset) == 95:
            territory = True
        if md_import_py_ascii_lower(locale, offset) != md_import_py_ascii_lower(key, offset):
            same = False
            break
    if same:
        after = utf8_byte(locale, width)
        if after == -1 or after == 46 or after == 64 or (after == 95 and not territory):
            return True
    if alias == "":
        return False
    width = len(alias)
    for offset in range(width):
        if md_import_py_ascii_lower(locale, offset) != utf8_byte(alias, offset):
            return False
    after = utf8_byte(locale, width)
    return after == -1 or after == 46 or after == 64

def md_import_py_special(text: str, offset: int, negative: bool) -> str:
    first = md_import_py_ascii_lower(text, offset)
    second = md_import_py_ascii_lower(text, offset + 1)
    third = md_import_py_ascii_lower(text, offset + 2)
    if first == 110 and second == 97 and third == 110 and utf8_byte(text, md_import_py_skip_space(text, offset + 3)) == -1:
        return "nan"
    if first == 105 and second == 110 and third == 102:
        stop = offset + 3
        if md_import_py_ascii_lower(text, stop) == 105 and md_import_py_ascii_lower(text, stop + 1) == 110 and md_import_py_ascii_lower(text, stop + 2) == 105 and md_import_py_ascii_lower(text, stop + 3) == 116 and md_import_py_ascii_lower(text, stop + 4) == 121:
            stop += 5
        if utf8_byte(text, md_import_py_skip_space(text, stop)) == -1:
            if negative:
                return "-inf"
            return "+inf"
    return ""

def md_import_py_decimal_less(left: str, right: str) -> bool:
    width = len(left)
    if width != len(right):
        return width < len(right)
    for position in range(width):
        a = utf8_byte(left, position)
        b = utf8_byte(right, position)
        if a != b:
            return a < b
    return False

def md_import_py_overflows(digits: str, width: int) -> bool:
    if width != 309:
        return width > 309
    # Halfway between the largest finite binary64 and 2**1024.
    threshold = "179769313486231580793728971405303415079934132710037826936173778980444968292764750946649017977587207096330286416692887910946555547851940402630657488671505820681908902000708383676273854845817711531764475730270069855571366959622842914819860834936475292719074168444365510704342711559699508093042880177904174497792"
    for position in range(309):
        a = max(48, utf8_byte(digits, position))
        b = utf8_byte(threshold, position)
        if a != b:
            return a > b
    return True

def md_import_py_numeric_form(text: str, mode: int) -> str:
    # 0 accepts integer text, 1 also accepts a decimal point, and 2 uses float(text).
    # 3 checks integer syntax before reporting overflow, as int(text) does.
    offset = md_import_py_skip_space(text, 0)
    sign = utf8_byte(text, offset)
    negative = sign == 45
    if sign == 43 or negative:
        offset += 1
    special = md_import_py_special(text, offset, negative)
    if special != "":
        if mode == 3:
            return ""
        return special

    digits = ""
    count = 0
    before = 0
    leading = 0
    point = False
    previous_digit = False
    capacity = 309
    if mode == 1 or mode == 2:
        capacity = 1100
    sticky = False
    while True:
        code = md_import_py_codepoint(text, offset)
        digit = md_import_py_digit(code)
        if digit >= 0:
            count += 1
            if not point:
                before += 1
            if digits == "" and digit == 0:
                leading += 1
            elif len(digits) < capacity:
                digits = digits + str(digit)
            elif digit != 0:
                sticky = True
            offset += md_import_py_utf8_width(text, offset)
            previous_digit = True
        elif code == 95:
            if not previous_digit or md_import_py_digit(md_import_py_codepoint(text, offset + 1)) < 0:
                return ""
            offset += 1
            previous_digit = False
        elif code == 46 and not point:
            point = True
            offset += 1
            previous_digit = False
        else:
            break
    if count == 0:
        return ""

    exponent = 0
    exponent_marker = md_import_py_ascii_lower(text, offset) == 101
    if exponent_marker:
        offset += 1
        exponent_sign = utf8_byte(text, offset)
        if exponent_sign == 43 or exponent_sign == 45:
            offset += 1
        # More negative exponents always underflow, even with a long integer part.
        limit = len(text) + 325
        previous_digit = False
        while True:
            code = md_import_py_codepoint(text, offset)
            digit = md_import_py_digit(code)
            if digit >= 0:
                exponent = min(limit, exponent * 10 + digit)
                offset += md_import_py_utf8_width(text, offset)
                previous_digit = True
            elif code == 95 and previous_digit and md_import_py_digit(md_import_py_codepoint(text, offset + 1)) >= 0:
                offset += 1
                previous_digit = False
            else:
                break
        if not previous_digit:
            return ""
        if exponent_sign == 45:
            exponent = -exponent

    if utf8_byte(text, md_import_py_skip_space(text, offset)) != -1:
        return ""
    if mode == 3 and (point or exponent_marker or count > 4300):
        return ""
    if digits != "" and md_import_py_overflows(digits, before - leading + exponent):
        if negative:
            return "-inf"
        return "+inf"
    if mode == 2 or (mode == 1 and point):
        if digits == "":
            digits = "0"
            exponent = 0
        else:
            if sticky:
                digits += "1"
            exponent += before - leading - len(digits)
        if negative:
            digits = "-" + digits
        return digits + "e" + str(exponent)
    # Python's int(text) rejects a decimal point or exponent even if float(text) succeeded.
    if point or exponent_marker or count > 4300:
        return ""
    if digits == "":
        return "0"
    if negative:
        return "-" + digits
    return digits

def md_import_py_numeric_text(text: str) -> str:
    return md_import_py_numeric_form(text, 0)

def md_import_py_decimal_mod(text: str, divisor: int) -> int:
    start = 0
    if utf8_byte(text, 0) == 45:
        start = 1
    remainder = 0
    for offset in range(start, len(text)):
        remainder = (remainder * 10 + (utf8_byte(text, offset) - 48)) % divisor
    if start == 1 and remainder != 0:
        return divisor - remainder
    return remainder

def md_import_py_decimal_below(text: str, bound: int) -> bool:
    return utf8_byte(text, 0) != 45 and md_import_py_decimal_less(text, str(bound))

def md_import_py_decimal_times(text: str, factor: int) -> str:
    result = ""
    carry = 0
    for offset in range(len(text) - 1, -1, -1):
        product = (utf8_byte(text, offset) - 48) * factor + carry
        result = str(product % 10) + result
        carry = product // 10
    if carry != 0:
        result = str(carry) + result
    return result

def md_import_py_nonfinite(value: float) -> str:
    if not (value <= 0.0 or value >= 0.0):
        return "nan"
    magnitude = abs(value)
    if magnitude > 1.7976931348623157e308:
        if value < 0.0:
            return "-inf"
        return "+inf"
    return ""

def md_import_py_numeric_float(value: float) -> str:
    special = md_import_py_nonfinite(value)
    if special != "":
        return special
    magnitude = abs(value)
    shifts = 0
    # Above 2**53 the float is already an exact integer. Reduce its exponent,
    # then reconstruct the integer in decimal without an int64 overflow.
    while magnitude >= 9007199254740992.0:
        magnitude = magnitude / 2.0
        shifts += 1
    whole = round(magnitude)
    if whole > magnitude:
        whole -= 1
    result = str(whole)
    while shifts > 0:
        step = min(32, shifts)
        result = md_import_py_decimal_times(result, 2 ** step)
        shifts -= step
    if value < 0.0 and result != "0":
        return "-" + result
    return result
