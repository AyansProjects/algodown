---
project: science
---

# science: comparing measurements and reading tables of data

Source 0.2 documents call these without `use:`. The numerical comparisons `± T`, `is within T of` and `is within P% of`
become calls of `checked_close` and `checked_percent`, and `the CSV data from` becomes a call of `read_csv`. A table of
tests with a `relative_tolerance` calls `checked_match`.

## Functions

Numbers that are close enough. Two equal values, infinities included, are always close, and a NaN never is.

```algodown
def checked_tolerance(tolerance: float) -> float:
    """The tolerance itself; an error when it is negative, infinite or not a number."""
    if not (tolerance >= 0.0 and tolerance <= 1.7976931348623157e308):
        raise Error("a tolerance must be zero or a positive number")
    return tolerance

def checked_close(actual: float, expected: float, tolerance: float) -> bool:
    """actual lies from expected - tolerance to expected + tolerance."""
    allowed = checked_tolerance(tolerance)
    return actual == expected or abs(actual - expected) <= allowed

def checked_percent(actual: float, expected: float, percent: float) -> bool:
    """actual differs from expected by at most that percentage of expected."""
    allowed = checked_tolerance(percent)
    if actual == expected:
        return True
    if not (abs(actual) <= 1.7976931348623157e308 and abs(expected) <= 1.7976931348623157e308):
        return False
    difference = abs(actual - expected)
    if difference <= 1.7976931348623157e308:
        return difference <= allowed / 100.0 * abs(expected)
    return abs(actual / 2.0 - expected / 2.0) <= allowed / 200.0 * abs(expected)

def checked_match(actual: float, expected: float, absolute_tolerance: float, relative_tolerance: float) -> bool:
    """abs(actual - expected) <= max(absolute_tolerance, relative_tolerance * max(abs(actual), abs(expected)))."""
    allowed = checked_tolerance(absolute_tolerance)
    relative = checked_tolerance(relative_tolerance)
    if actual == expected:
        return True
    if not (abs(actual) <= 1.7976931348623157e308 and abs(expected) <= 1.7976931348623157e308):
        return False
    scale = max(abs(actual), abs(expected))
    difference = abs(actual - expected)
    if difference <= allowed:
        return True
    if difference <= 1.7976931348623157e308:
        return difference <= relative * scale
    return abs(actual / scale - expected / scale) <= relative

def checked_close_whole(actual: int, expected: int, tolerance: float) -> bool:
    """checked_close() for whole numbers, which a float could round."""
    allowed = checked_tolerance(tolerance)
    low = min(actual, expected)
    high = max(actual, expected)
    if low < 0 and high > 9223372036854775807 + low:
        # The difference is 2^63 or more, and a whole number can't hold it.
        if allowed < 9223372036854775808.0 or allowed >= 18446744073709551616.0:
            return allowed >= 9223372036854775808.0
        return (high - 4611686018427387904) - (low + 4611686018427387904) <= int(allowed - 9223372036854775808.0)
    return allowed >= 9223372036854775808.0 or high - low <= int(allowed)

def checked_whole_parts(number: int, zeros: int) -> list[int]:
    """The number with that many zeros behind it, in parts of six digits, the lowest first. A part has the number's sign
    or, but for the last, none."""
    parts: list[int] = []
    for i in range(zeros // 6):
        parts.append(0)
    factor = 1
    for i in range(zeros % 6):
        factor = factor * 10
    rest = number
    for i in range(3):
        parts.append(rest % 1000000 * factor)
        rest = rest // 1000000
    parts.append(rest * factor)
    return parts

def checked_whole_share(actual: int, expected: int, whole: int, share: float, places: int) -> bool:
    """abs(actual - expected) <= share / 10**places * abs(whole), exactly, with the share as it is written: 0.3 is 3/10."""
    if actual == expected:
        return True
    if whole == 0 or share < 1e-20:
        return False
    if share >= 1e22:
        return True
    digits = 0
    zeros = places
    power = 0
    state = "whole"
    negative = False
    for ch in str(share):
        if ch == ".":
            state = "fraction"
        elif ch == "e" or ch == "E":
            state = "power"
        elif ch == "-":
            negative = True
        elif ch != "+":
            if state == "power":
                power = power * 10 + int(ch)
            else:
                digits = digits * 10 + int(ch)
                if state == "fraction":
                    zeros = zeros + 1
    if negative:
        zeros = zeros + power
    else:
        zeros = zeros - power
    # Now the share is digits / 10**zeros, and the sign of share * abs(whole) - high + low decides.
    high = checked_whole_parts(max(actual, expected), max(zeros, 0))
    low = checked_whole_parts(min(actual, expected), max(zeros, 0))
    left = checked_whole_parts(digits, max(0 - zeros, 0))
    right = checked_whole_parts(whole, 0)
    sign = 1
    if whole < 0:
        sign = -1
    total: list[int] = []
    for i in range(len(high) + len(left) + len(right)):
        total.append(0)
    for i in range(len(high)):
        total[i] = low[i] - high[i]
    for i in range(len(left)):
        for k in range(len(right)):
            total[i + k] = total[i + k] + sign * left[i] * right[k]
    carry = 0
    for part in total:
        carry = (part + carry) // 1000000
    return carry >= 0

def checked_percent_whole(actual: int, expected: int, percent: float) -> bool:
    """checked_percent() for whole numbers."""
    return checked_whole_share(actual, expected, expected, checked_tolerance(percent), 2)

def checked_match_whole(actual: int, expected: int, absolute_tolerance: float = 0.0, relative_tolerance: float = 1e-9) -> bool:
    """checked_match() and is_close() for whole numbers."""
    allowed = checked_tolerance(absolute_tolerance)
    relative = checked_tolerance(relative_tolerance)
    if checked_close_whole(actual, expected, allowed):
        return True
    # Below zero, because the smallest whole number has no positive counterpart.
    larger = min(actual, 0 - max(actual, 0), expected, 0 - max(expected, 0))
    return checked_whole_share(actual, expected, larger, relative, 0)

def is_close(actual: float, expected: float, absolute_tolerance: float = 0.0, relative_tolerance: float = 1e-9) -> bool:
    """checked_match() with the usual tolerances."""
    return checked_match(actual, expected, absolute_tolerance, relative_tolerance)
```

Tables of data. Every value is text, exactly as stored; the first record names the columns.

```algodown
def read_csv(path: str) -> list[dict[str, str]]:
    """The records of a CSV file (RFC 4180, UTF-8), each a dict from column name to text."""
    if not file_exists(path):
        raise Error("can't read " + path)
    rows: list[dict[str, str]] = []
    names: list[str] = []
    cells: list[str] = []
    cell = ""
    state = "start"
    line = 1
    blank = 0
    returned = False
    first = True
    for ch in read_text(path) + "\n":
        if first and ch == "\ufeff":
            first = False
            continue
        first = False
        if ch == "\n" and returned:
            returned = False
            continue
        returned = False
        if state == "quoted":
            if ch == "\"":
                state = "closed"
            else:
                cell = cell + ch
                if ch == "\n":
                    line = line + 1
        elif ch == "\"":
            if state == "plain":
                raise Error(f"{path}:{line}: a quote inside a field that doesn't start with one")
            if state == "closed":
                cell = cell + ch
            state = "quoted"
        elif ch == ",":
            cells.append(cell)
            cell = ""
            state = "start"
        elif ch == "\r" or ch == "\n":
            if state == "start" and len(cells) == 0:
                if blank == 0:
                    blank = line
            else:
                if blank > 0:
                    raise Error(f"{path}:{blank}: a blank record")
                cells.append(cell)
                if len(names) == 0:
                    for name in cells:
                        if name == "" or name in names:
                            raise Error(f"{path}:{line}: column names must be unique and not empty")
                        names.append(name)
                else:
                    if len(cells) != len(names):
                        raise Error(f"{path}:{line}: expected {len(names)} fields, found {len(cells)}")
                    row: dict[str, str] = {}
                    for i in range(len(names)):
                        row[names[i]] = cells[i]
                    rows.append(copy(row))
                cells = []
            cell = ""
            state = "start"
            line = line + 1
            returned = ch == "\r"
        else:
            if state == "closed":
                raise Error(f"{path}:{line}: text after a closing quote")
            state = "plain"
            cell = cell + ch
    if state == "quoted":
        raise Error(f"{path}: a quoted field is never closed")
    if len(names) == 0:
        raise Error(f"{path}: no header record")
    return rows
```

## Main

```algodown
print(checked_close(9.81, 9.8, 0.02), checked_close(1.0, 2.0, 0.5))
print(checked_percent(101.0, 100.0, 1.0), checked_percent(99.0, 100.0, 0.5), checked_percent(1.0, 0.0, 50.0))
print(is_close(0.1 + 0.2, 0.3), is_close(1.0, 1.1), is_close(0.0, 1e-12), is_close(0.0, 1e-12, 1e-9))
print(is_close(1e308, -1e308, 0.0, 2.0), is_close(1e308, -1e308, 0.0, 1.0))
try:
    print(is_close(1.0, 1.0, -1.0))
except Error as e:
    print(e.message)
path = "algodown-science.csv"
write_text(path, "\ufeffname,mass\r\n\"steel, \"\"grade A\"\"\",7.85\r\n\"two\nlines\",\r\n\r\n")
print(read_csv(path))
write_text(path, "a,b\n1\n")
try:
    print(read_csv(path))
except Error as e:
    print(e.message)
```
