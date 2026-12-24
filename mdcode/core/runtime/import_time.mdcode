# Gregorian calendar and duration helpers for imported Python routines.

def md_import_py_day_number(year: int, month: int, day: int) -> int:
    # March-based Gregorian day number. The same epoch is used for both dates.
    if month <= 2:
        year -= 1
        month += 12
    return 365 * year + year // 4 - year // 100 + year // 400 + (153 * (month - 3) + 2) // 5 + day - 1

def md_import_py_day_label(month: int) -> str:
    if month == 1:
        return "Jan"
    if month == 2:
        return "Feb"
    if month == 3:
        return "Mar"
    if month == 4:
        return "Apr"
    if month == 5:
        return "May"
    if month == 6:
        return "Jun"
    if month == 7:
        return "Jul"
    if month == 8:
        return "Aug"
    if month == 9:
        return "Sep"
    if month == 10:
        return "Oct"
    if month == 11:
        return "Nov"
    return "Dec"

def md_import_py_time_pad(value: int, digits: int) -> str:
    text = str(value)
    return "0" * max(0, digits - len(text)) + text

def md_import_py_time_date(year: int, month: int, day: int, style: int) -> str:
    if style == 2:
        return md_import_py_time_year(year) + "-" + md_import_py_time_pad(month, 2) + "-" + md_import_py_time_pad(day, 2)
    result = md_import_py_day_label(month) + " " + md_import_py_time_pad(day, 2)
    if style == 1:
        result += " " + md_import_py_time_year(year)
    return result

def md_import_py_naturalday(offset: int, date: str, locale: str) -> str:
    if offset == 0:
        return md_import_py_time_message("today", "", "", locale)
    if offset == 1:
        return md_import_py_time_message("tomorrow", "", "", locale)
    if offset == -1:
        return md_import_py_time_message("yesterday", "", "", locale)
    return date

def md_import_py_time_whole(value: float) -> int:
    whole = round(value)
    if whole > value:
        whole -= 1
    return whole

def md_import_py_time_group(text: str, locale: str) -> str:
    return md_import_py_group(text, md_import_py_time_thousands_separator(locale), md_import_py_time_decimal_separator(locale))

def md_import_py_duration_delta(days: int, seconds: int, micros: int, months: bool, minimum: int, locale: str) -> str:
    if minimum < 0 or minimum > 2:
        return fail("ValueError: minimum unit is unsupported")
    years = days // 365
    partial = days % 365
    num_months = (partial * 2) // 61
    if days == 0:
        if seconds == 0:
            if minimum == 0 and micros < 1000:
                return md_import_py_time_plural("%d microsecond", micros, str(micros), locale)
            if minimum < 2:
                millis = micros // 1000
                return md_import_py_time_plural("%d millisecond", millis, str(millis), locale)
            return md_import_py_time_message("a moment", "", "", locale)
        if seconds == 1:
            return md_import_py_time_message("a second", "", "", locale)
        if seconds < 60:
            return md_import_py_time_plural("%d second", seconds, str(seconds), locale)
        if seconds < 120:
            return md_import_py_time_message("a minute", "", "", locale)
        if seconds < 3600:
            minutes = seconds // 60
            return md_import_py_time_plural("%d minute", minutes, str(minutes), locale)
        if seconds < 7200:
            return md_import_py_time_message("an hour", "", "", locale)
        hours = seconds // 3600
        return md_import_py_time_plural("%d hour", hours, str(hours), locale)
    if years == 0:
        if days == 1:
            return md_import_py_time_message("a day", "", "", locale)
        if not months or num_months == 0:
            return md_import_py_time_plural("%d day", days, str(days), locale)
        if num_months == 1:
            return md_import_py_time_message("a month", "", "", locale)
        return md_import_py_time_plural("%d month", num_months, str(num_months), locale)
    if years == 1:
        if partial == 0:
            return md_import_py_time_message("a year", "", "", locale)
        if not months or num_months == 0:
            return md_import_py_time_plural("1 year, %d day", partial, str(partial), locale)
        if num_months == 1:
            return md_import_py_time_message("1 year, 1 month", "", "", locale)
        return md_import_py_time_plural("1 year, %d month", num_months, str(num_months), locale)
    return md_import_py_time_plural("%d year", years, md_import_py_time_group(str(years), locale), locale)

def md_import_py_duration_parts(days: int, seconds: int, micros: int, months: bool, minimum: int, locale: str) -> str:
    # Components use the normalized timedelta representation, with signed days.
    if days < 0:
        days = -days
        if seconds != 0 or micros != 0:
            days -= 1
            seconds = 86400 - seconds
            if micros != 0:
                seconds -= 1
                micros = 1000000 - micros
    return md_import_py_duration_delta(days, seconds, micros, months, minimum, locale)

def md_import_py_duration_seconds(value: float, months: bool, minimum: int, locale: str) -> str:
    if minimum < 0 or minimum > 2:
        return fail("ValueError: minimum unit is unsupported")
    if md_import_py_nonfinite(value) == "nan":
        return "nan"
    if value < -86399999913600.0 or value >= 86400000000000.0:
        return fail("OverflowError: duration is outside the timedelta range")
    absolute = abs(value)
    whole = md_import_py_time_whole(absolute)
    tail = absolute - whole
    micros = round(tail * 1000000.0)
    if micros == 1000000:
        micros = 0
        whole += 1
    return md_import_py_duration_delta(whole // 86400, whole % 86400, micros, months, minimum, locale)

def md_import_py_duration_text_number(form: str) -> float:
    start = 0
    if utf8_byte(form, 0) == 45:
        start = 1
    value = md_import_py_decimal_float(md_import_py_digits(form, start, len(form)), 0)
    if start == 1:
        return -value
    return value

def md_import_py_relative_time(delta: str, future: bool, locale: str) -> str:
    if delta == md_import_py_time_message("a moment", "", "", locale):
        return md_import_py_time_message("now", "", "", locale)
    if future:
        return md_import_py_time_message("%s from now", delta, "", locale)
    return md_import_py_time_message("%s ago", delta, "", locale)

def md_import_py_time_unit_key(unit: int) -> str:
    if unit == 0:
        return "%d microsecond"
    if unit == 1:
        return "%d millisecond"
    if unit == 2:
        return "%d second"
    if unit == 3:
        return "%d minute"
    if unit == 4:
        return "%d hour"
    if unit == 5:
        return "%d day"
    if unit == 6:
        return "%d month"
    return "%d year"

def md_import_py_time_suppressed(unit: int, mask: int) -> bool:
    return (mask // (2 ** unit)) % 2 == 1

def md_import_py_precise(days: int, seconds: int, micros: int, minimum: int, mask: int, places: int, pattern: str | None, locale: str) -> str:
    if minimum < 0 or minimum >= 8:
        return fail("ValueError: minimum unit is unsupported")
    if days < 0:
        days = -days
        if seconds != 0 or micros != 0:
            days -= 1
            seconds = 86400 - seconds
            if micros != 0:
                seconds -= 1
                micros = 1000000 - micros
    while minimum < 8 and md_import_py_time_suppressed(minimum, mask):
        minimum += 1
    if minimum >= 8:
        return fail("ValueError: Minimum unit is suppressed and no suitable replacement was found")
    whole_days = days * 1.0
    whole_seconds = seconds * 1.0
    microseconds = micros * 1.0
    head = ""
    tail = ""
    entries = 0
    for unit in range(7, minimum - 1, -1):
        skipped = md_import_py_time_suppressed(unit, mask)
        count = 0.0
        last = unit == minimum
        if unit == 7 or unit == 6:
            divisor = 365.0
            if unit == 6:
                divisor = 30.5
            if last:
                count = whole_days / divisor
            elif not skipped:
                count = whole_days // divisor
                whole_days = whole_days % divisor
        elif unit == 5:
            if last:
                count = whole_days + whole_seconds / 86400.0
            elif skipped:
                whole_seconds += whole_days * 86400.0
            else:
                count = whole_days
        elif unit == 4 or unit == 3:
            divisor = 3600.0
            if unit == 3:
                divisor = 60.0
            if last:
                count = whole_seconds / divisor
            elif not skipped:
                count = whole_seconds // divisor
                whole_seconds = whole_seconds % divisor
        elif unit == 2:
            if last:
                count = whole_seconds + microseconds / 1000000.0
            elif skipped:
                microseconds += whole_seconds * 1000000.0
            else:
                count = whole_seconds
        elif unit == 1:
            if last:
                count = microseconds / 1000.0
            elif not skipped:
                count = microseconds // 1000.0
                microseconds = microseconds % 1000.0
        elif not skipped:
            count = microseconds
        if count > 0.0 or (last and entries == 0):
            whole = md_import_py_time_whole(count)
            plural = whole
            if count > 1.0 and count < 2.0:
                plural = 2
            written = str(whole)
            if last and count != whole:
                written = md_import_py_fixed_or_percent(count, max(0, places), pattern)
            elif unit == 7:
                written = md_import_py_time_group(written, locale)
            text = md_import_py_time_plural(md_import_py_time_unit_key(unit), plural, written, locale)
            if entries == 1:
                head = tail
            elif entries > 1:
                head += ", " + tail
            entries += 1
            tail = text
    if entries <= 1:
        return tail
    return md_import_py_time_message("%s and %s", head, tail, locale)

def md_import_py_date_month_name(month: int) -> str:
    if month == 1:
        return "January"
    if month == 2:
        return "February"
    if month == 3:
        return "March"
    if month == 4:
        return "April"
    if month == 5:
        return "May"
    if month == 6:
        return "June"
    if month == 7:
        return "July"
    if month == 8:
        return "August"
    if month == 9:
        return "September"
    if month == 10:
        return "October"
    if month == 11:
        return "November"
    return "December"

def md_import_py_date_weekday_name(weekday: int) -> str:
    if weekday == 0:
        return "Sunday"
    if weekday == 1:
        return "Monday"
    if weekday == 2:
        return "Tuesday"
    if weekday == 3:
        return "Wednesday"
    if weekday == 4:
        return "Thursday"
    if weekday == 5:
        return "Friday"
    return "Saturday"

def md_import_py_date_directive(year: int, month: int, day: int, code: int, padding: int) -> str:
    number = md_import_py_day_number(year, month, day)
    weekday = (number + 3) % 7
    ordinal = number - md_import_py_day_number(year, 1, 1) + 1
    width = 2
    field = 0
    if code == 89:
        if padding == 45:
            return str(year)
        return md_import_py_time_year(year)
    if code == 66:
        return md_import_py_date_month_name(month)
    if code == 98 or code == 104:
        return md_import_py_day_label(month)
    if code == 65:
        return md_import_py_date_weekday_name(weekday)
    if code == 97:
        return md_import_py_text_part(md_import_py_date_weekday_name(weekday), 0, 3)
    if code == 70:
        return md_import_py_time_date(year, month, day, 2)
    if code == 68:
        return md_import_py_time_pad(month, 2) + "/" + md_import_py_time_pad(day, 2) + "/" + md_import_py_time_pad(year % 100, 2)
    if code == 37:
        return "%"
    if code == 110:
        return "\n"
    if code == 116:
        return "\t"
    if code == 112:
        return "AM"
    if code == 122 or code == 90:
        return ""
    if code == 100 or code == 101:
        field = day
        if code == 101 and padding == 0:
            padding = 95
    elif code == 109:
        field = month
    elif code == 121:
        field = year % 100
    elif code == 106:
        field = ordinal
        width = 3
    elif code == 119:
        field = weekday
        width = 1
    elif code == 117:
        field = (weekday + 6) % 7 + 1
        width = 1
    elif code == 73:
        field = 12
    elif code == 102:
        width = 6
    elif code != 72 and code != 77 and code != 83:
        return "%" + utf8_char(code)
    result = str(field)
    if padding == 45:
        return result
    if padding == 95:
        return " " * max(0, width - len(result)) + result
    return md_import_py_time_pad(field, width)

def md_import_py_strftime(year: int, month: int, day: int, pattern: str) -> str:
    result = ""
    offset = 0
    while utf8_byte(pattern, offset) != -1:
        code = md_import_py_codepoint(pattern, offset)
        offset += md_import_py_utf8_width(pattern, offset)
        if code != 37:
            result += utf8_char(code)
        else:
            code = utf8_byte(pattern, offset)
            padding = 0
            if code == 45 or code == 95 or code == 48:
                padding = code
                offset += 1
                code = utf8_byte(pattern, offset)
            if code < 0:
                return result + "%"
            result += md_import_py_date_directive(year, month, day, code, padding)
            offset += 1
    return result
