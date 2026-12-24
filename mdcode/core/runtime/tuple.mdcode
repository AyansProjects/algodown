# Each field is a decimal Unicode scalar count, a colon, and that many
# scalars. The payload can contain any character, including a colon or digit.
def md_tuple_field(box: str) -> str:
    return str(len(box)) + ":" + box

def md_tuple_delimiter(tuple_box: str, start: int) -> int:
    offset = start
    while utf8_byte(tuple_box, offset) != 58:
        offset += 1
    return offset

def md_tuple_skip(tuple_box: str, start: int) -> int:
    delimiter = md_tuple_delimiter(tuple_box, start)
    size = md_optional_read_int(tuple_box, start, delimiter)
    offset = delimiter + 1
    for character in range(size):
        code = utf8_byte(tuple_box, offset)
        if code >= 240:
            offset += 4
        elif code >= 224:
            offset += 3
        elif code >= 192:
            offset += 2
        else:
            offset += 1
    return offset

def md_tuple_read(tuple_box: str, index: int) -> str:
    offset = 0
    for field in range(index):
        offset = md_tuple_skip(tuple_box, offset)
    delimiter = md_tuple_delimiter(tuple_box, offset)
    size = md_optional_read_int(tuple_box, offset, delimiter)
    return md_value_text(tuple_box, delimiter + 1, size)

def md_tuple_length(tuple_box: str) -> int:
    offset = 0
    count = 0
    while utf8_byte(tuple_box, offset) != -1:
        offset = md_tuple_skip(tuple_box, offset)
        count += 1
    return count
