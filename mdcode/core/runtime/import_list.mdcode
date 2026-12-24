# A counted sequence of text items. Lengths count Unicode characters.
def md_import_py_list_push(items: str, item: str) -> str:
    return items + str(len(item)) + ":" + item

def md_import_py_list_render(items: str, separators: str, conjunction: str) -> str:
    offset = 0
    head = ""
    tail = ""
    count = 0
    while utf8_byte(items, offset) != -1:
        length = 0
        present = False
        while 48 <= utf8_byte(items, offset) and utf8_byte(items, offset) <= 57:
            present = True
            digit = utf8_byte(items, offset) - 48
            if length > (9223372036854775807 - digit) // 10:
                return fail("ValueError: text item length is too large")
            length = length * 10 + digit
            offset += 1
        if not present or length < 0 or utf8_byte(items, offset) != 58:
            return fail("ValueError: malformed text sequence")
        offset += 1
        item = ""
        for position in range(length):
            if utf8_byte(items, offset) == -1:
                return fail("ValueError: truncated text sequence")
            item += utf8_char(md_import_py_codepoint(items, offset))
            offset += md_import_py_utf8_width(items, offset)
        if count == 1:
            head = tail
        elif count > 1:
            head += separators + tail
        tail = item
        count += 1
    if count == 0:
        return fail("IndexError: list index out of range")
    if count == 1:
        return tail
    return head + conjunction + tail
