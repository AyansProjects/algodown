# The empty representation denotes None. Text has a prefix because a present
# string may itself be empty. Integers and Booleans use their nonempty spelling.

def md_optional_require(box: str) -> str:
    if box == "":
        return fail("ValueError: cannot unwrap None")
    return box

def md_optional_read_int(text: str, start: int, stop: int) -> int:
    negative = utf8_byte(text, start) == 45
    offset = start
    if negative:
        offset += 1
    value = 0
    for index in range(offset, stop):
        # A negative accumulator can hold the signed 64-bit minimum.
        value = value * 10 - (utf8_byte(text, index) - 48)
    if negative:
        return value
    return -value

def md_optional_unwrap_int(box: str) -> int:
    text = md_optional_require(box)
    return md_optional_read_int(text, 0, len(text))

def md_optional_unwrap_bool(box: str) -> bool:
    return md_optional_require(box) == "True"

# Decode up to count Unicode scalars from a UTF-8 byte offset. A negative
# count means the rest of the text.
def md_value_text(text: str, offset: int, count: int) -> str:
    result = ""
    while count != 0 and utf8_byte(text, offset) != -1:
        code = utf8_byte(text, offset)
        width = 1
        if code >= 240:
            code -= 240
            width = 4
        elif code >= 224:
            code -= 224
            width = 3
        elif code >= 192:
            code -= 192
            width = 2
        for index in range(offset + 1, offset + width):
            code = code * 64 + utf8_byte(text, index) - 128
        result += utf8_char(code)
        offset += width
        count -= 1
    return result

def md_optional_unwrap_text(box: str) -> str:
    return md_value_text(md_optional_require(box), 1, -1)

def md_optional_box_float(value: float) -> str:
    if not (value <= 0.0 or value >= 0.0):
        return "nan"
    if value > 1.7976931348623157e308:
        return "+inf"
    if value < -1.7976931348623157e308:
        return "-inf"
    if value == 0.0:
        if utf8_byte(str(value), 0) == 45:
            return "negative zero"
        return "zero"
    # Store an exact integer significand and a base-two exponent. Shifts by
    # powers of two preserve every finite binary64 value, including subnormals.
    significand = abs(value)
    exponent = 0
    while significand < 1048576.0:
        significand *= 4294967296.0
        exponent -= 32
    while significand < 4503599627370496.0:
        significand *= 2.0
        exponent -= 1
    while significand >= 3.8685626227668134e25:
        significand *= 2.3283064365386963e-10
        exponent += 32
    while significand >= 9007199254740992.0:
        significand *= 0.5
        exponent += 1
    mantissa = round(significand)
    if value < 0.0:
        mantissa = -mantissa
    return str(mantissa) + ":" + str(exponent)

def md_optional_unwrap_float(box: str) -> float:
    text = md_optional_require(box)
    if text == "zero":
        return 0.0
    if text == "negative zero":
        return -0.0
    if text == "nan" or text == "+inf" or text == "-inf":
        big = 1.0e308
        infinity = big * 2.0
        if text == "+inf":
            return infinity
        if text == "-inf":
            return -infinity
        return infinity - infinity
    delimiter = 0
    while utf8_byte(text, delimiter) != 58:
        delimiter += 1
    value: float = md_optional_read_int(text, 0, delimiter)
    exponent = md_optional_read_int(text, delimiter + 1, len(text))
    while exponent >= 32:
        value *= 4294967296.0
        exponent -= 32
    while exponent > 0:
        value *= 2.0
        exponent -= 1
    while exponent <= -32:
        value *= 2.3283064365386963e-10
        exponent += 32
    while exponent < 0:
        value *= 0.5
        exponent += 1
    return value

def md_optional_display_scalar(box: str) -> str:
    if box == "":
        return "None"
    return box

def md_optional_display_text(box: str) -> str:
    if box == "":
        return "None"
    return md_optional_unwrap_text(box)

def md_optional_display_float(box: str) -> str:
    if box == "":
        return "None"
    return str(md_optional_unwrap_float(box))
