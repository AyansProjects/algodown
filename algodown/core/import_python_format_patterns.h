/* Recognition templates derived from humanize 4.12.3.

Copyright (c) 2010-2020 Jason Moiron and Contributors

Permission is hereby granted, free of charge, to any person obtaining
a copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sublicense, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE
LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

static const char intcomma_pattern[] =
    "import math\n"
    "thousands_sep = thousands_separator()\n"
    "decimal_sep = decimal_separator()\n"
    "try:\n"
    "    if isinstance(value, str):\n"
    "        value = value.replace(thousands_sep, '').replace(decimal_sep, '.')\n"
    "        if not math.isfinite(float(value)):\n"
    "            return _format_not_finite(float(value))\n"
    "        if '.' in value:\n"
    "            value = float(value)\n"
    "        else:\n"
    "            value = int(value)\n"
    "    else:\n"
    "        if not math.isfinite(float(value)):\n"
    "            return _format_not_finite(float(value))\n"
    "        float(value)\n"
    "except (TypeError, ValueError):\n"
    "    return str(value)\n"
    "if ndigits is not None:\n"
    "    orig = '{0:.{1}f}'.format(value, ndigits)\n"
    "else:\n"
    "    orig = str(value)\n"
    "orig = orig.replace('.', decimal_sep)\n"
    "import re\n"
    "while True:\n"
    "    new = re.sub('^(-?\\\\d+)(\\\\d{3})', f'\\\\g<1>{thousands_sep}\\\\g<2>', orig)\n"
    "    if orig == new:\n"
    "        return new\n"
    "    orig = new\n";

static const char intword_pattern[] =
    "import math\n"
    "try:\n"
    "    if not math.isfinite(float(value)):\n"
    "        return _format_not_finite(float(value))\n"
    "    value = int(value)\n"
    "except (TypeError, ValueError):\n"
    "    return str(value)\n"
    "if value < 0:\n"
    "    value *= -1\n"
    "    negative_prefix = '-'\n"
    "else:\n"
    "    negative_prefix = ''\n"
    "if value < powers[0]:\n"
    "    return negative_prefix + str(value)\n"
    "for ordinal_, power in enumerate(powers[1:], 1):\n"
    "    if value < power:\n"
    "        chopped = value / float(powers[ordinal_ - 1])\n"
    "        powers_difference = powers[ordinal_] / powers[ordinal_ - 1]\n"
    "        if float(format % chopped) == powers_difference:\n"
    "            chopped = value / float(powers[ordinal_])\n"
    "            singular, plural = human_powers[ordinal_]\n"
    "            return (negative_prefix + ' '.join([format, _ngettext(singular, plural, math.ceil(chopped))])) % chopped\n"
    "        singular, plural = human_powers[ordinal_ - 1]\n"
    "        return (negative_prefix + ' '.join([format, _ngettext(singular, plural, math.ceil(chopped))])) % chopped\n"
    "return negative_prefix + str(value)\n";

static const char fractional_pattern[] =
    "import math\n"
    "try:\n"
    "    number = float(value)\n"
    "    if not math.isfinite(number):\n"
    "        return _format_not_finite(number)\n"
    "except (TypeError, ValueError):\n"
    "    return str(value)\n"
    "from fractions import Fraction\n"
    "whole_number = int(number)\n"
    "frac = Fraction(number - whole_number).limit_denominator(1000)\n"
    "numerator = frac.numerator\n"
    "denominator = frac.denominator\n"
    "if whole_number and (not numerator) and (denominator == 1):\n"
    "    return f'{whole_number:.0f}'\n"
    "if not whole_number:\n"
    "    return f'{numerator:.0f}/{denominator:.0f}'\n"
    "return f'{whole_number:.0f} {numerator:.0f}/{denominator:.0f}'\n";

static const char scientific_pattern[] =
    "import math\n"
    "exponents = {'0': '⁰', '1': '¹', '2': '²', '3': '³', '4': '⁴', '5': '⁵', '6': '⁶', '7': '⁷', '8': '⁸', '9': '⁹', '-': '⁻'}\n"
    "try:\n"
    "    value = float(value)\n"
    "    if not math.isfinite(value):\n"
    "        return _format_not_finite(value)\n"
    "except (ValueError, TypeError):\n"
    "    return str(value)\n"
    "fmt = f'{{:.{str(int(precision))}e}}'\n"
    "n = fmt.format(value)\n"
    "part1, part2 = n.split('e')\n"
    "import re\n"
    "part2 = re.sub('^\\\\+?(\\\\-?)0*(.+)$', '\\\\1\\\\2', part2)\n"
    "new_part2 = []\n"
    "for char in part2:\n"
    "    new_part2.append(exponents[char])\n"
    "final_str = part1 + ' x 10' + ''.join(new_part2)\n"
    "return final_str\n";

static const char clamp_pattern[] =
    "import math\n"
    "if value is None:\n"
    "    return None\n"
    "if not math.isfinite(value):\n"
    "    return _format_not_finite(value)\n"
    "if floor is not None and value < floor:\n"
    "    value = floor\n"
    "    token = floor_token\n"
    "elif ceil is not None and value > ceil:\n"
    "    value = ceil\n"
    "    token = ceil_token\n"
    "else:\n"
    "    token = ''\n"
    "if isinstance(format, str):\n"
    "    return token + format.format(value)\n"
    "if callable(format):\n"
    "    return token + format(value)\n"
    "msg = 'Invalid format. Must be either a valid formatting string, or a function that accepts value and returns a string.'\n"
    "raise ValueError(msg)\n";

static const char metric_pattern[] =
    "import math\n"
    "if not math.isfinite(value):\n"
    "    return _format_not_finite(value)\n"
    "exponent = int(math.floor(math.log10(abs(value)))) if value != 0 else 0\n"
    "if exponent >= 33 or exponent < -30:\n"
    "    return scientific(value, precision - 1) + unit\n"
    "value /= 10 ** (exponent // 3 * 3)\n"
    "if exponent >= 3:\n"
    "    ordinal_ = 'kMGTPEZYRQ'[exponent // 3 - 1]\n"
    "elif exponent < 0:\n"
    "    ordinal_ = 'mμnpfazyrq'[(-exponent - 1) // 3]\n"
    "else:\n"
    "    ordinal_ = ''\n"
    "value_ = format(value, f'.{int(max(0, precision - exponent % 3 - 1))}f')\n"
    "if not (unit or ordinal_) or unit in ('°', '′', '″'):\n"
    "    space = ''\n"
    "else:\n"
    "    space = ' '\n"
    "return f'{value_}{space}{ordinal_}{unit}'\n";

static const char naturalsize_pattern[] =
    "if gnu:\n"
    "    suffix = suffixes['gnu']\n"
    "elif binary:\n"
    "    suffix = suffixes['binary']\n"
    "else:\n"
    "    suffix = suffixes['decimal']\n"
    "base = 1024 if gnu or binary else 1000\n"
    "if isinstance(value, str):\n"
    "    bytes_ = float(value)\n"
    "else:\n"
    "    bytes_ = value\n"
    "abs_bytes = abs(bytes_)\n"
    "if abs_bytes == 1 and (not gnu):\n"
    "    return f'{int(bytes_)} Byte'\n"
    "if abs_bytes < base:\n"
    "    return f'{int(bytes_)}B' if gnu else f'{int(bytes_)} Bytes'\n"
    "for i, s in enumerate(suffix, 2):\n"
    "    unit = base ** i\n"
    "    if abs_bytes < unit:\n"
    "        break\n"
    "ret: str = format % (base * (bytes_ / unit)) + s\n"
    "return ret\n";

static const char naturaldelta_pattern[] =
    "import datetime as dt\n"
    "tmp = Unit[minimum_unit.upper()]\n"
    "if tmp not in (Unit.SECONDS, Unit.MILLISECONDS, Unit.MICROSECONDS):\n"
    "    msg = f\"Minimum unit '{minimum_unit}' not supported\"\n"
    "    raise ValueError(msg)\n"
    "min_unit = tmp\n"
    "if isinstance(value, dt.timedelta):\n"
    "    delta = value\n"
    "else:\n"
    "    try:\n"
    "        int(value)\n"
    "        value = float(value)\n"
    "        delta = dt.timedelta(seconds=value)\n"
    "    except (ValueError, TypeError):\n"
    "        return str(value)\n"
    "use_months = months\n"
    "delta = abs(delta)\n"
    "years = delta.days // 365\n"
    "days = delta.days % 365\n"
    "num_months = int(days // 30.5)\n"
    "if not years and days < 1:\n"
    "    if delta.seconds == 0:\n"
    "        if min_unit == Unit.MICROSECONDS and delta.microseconds < 1000:\n"
    "            return _ngettext('%d microsecond', '%d microseconds', delta.microseconds) % delta.microseconds\n"
    "        if min_unit == Unit.MILLISECONDS or (min_unit == Unit.MICROSECONDS and 1000 <= delta.microseconds < 1000000):\n"
    "            milliseconds = delta.microseconds / 1000\n"
    "            return _ngettext('%d millisecond', '%d milliseconds', int(milliseconds)) % milliseconds\n"
    "        return _('a moment')\n"
    "    if delta.seconds == 1:\n"
    "        return _('a second')\n"
    "    if delta.seconds < 60:\n"
    "        return _ngettext('%d second', '%d seconds', delta.seconds) % delta.seconds\n"
    "    if 60 <= delta.seconds < 120:\n"
    "        return _('a minute')\n"
    "    if 120 <= delta.seconds < 3600:\n"
    "        minutes = delta.seconds // 60\n"
    "        return _ngettext('%d minute', '%d minutes', minutes) % minutes\n"
    "    if 3600 <= delta.seconds < 3600 * 2:\n"
    "        return _('an hour')\n"
    "    if 3600 < delta.seconds:\n"
    "        hours = delta.seconds // 3600\n"
    "        return _ngettext('%d hour', '%d hours', hours) % hours\n"
    "elif years == 0:\n"
    "    if days == 1:\n"
    "        return _('a day')\n"
    "    if not use_months:\n"
    "        return _ngettext('%d day', '%d days', days) % days\n"
    "    if not num_months:\n"
    "        return _ngettext('%d day', '%d days', days) % days\n"
    "    if num_months == 1:\n"
    "        return _('a month')\n"
    "    return _ngettext('%d month', '%d months', num_months) % num_months\n"
    "elif years == 1:\n"
    "    if not num_months and (not days):\n"
    "        return _('a year')\n"
    "    if not num_months:\n"
    "        return _ngettext('1 year, %d day', '1 year, %d days', days) % days\n"
    "    if use_months:\n"
    "        if num_months == 1:\n"
    "            return _('1 year, 1 month')\n"
    "        return _ngettext('1 year, %d month', '1 year, %d months', num_months) % num_months\n"
    "    return _ngettext('1 year, %d day', '1 year, %d days', days) % days\n"
    "return _ngettext('%d year', '%d years', years).replace('%d', '%s') % intcomma(years)\n";

static const char naturaltime_pattern[] =
    "import datetime as dt\n"
    "value = _convert_aware_datetime(value)\n"
    "when = _convert_aware_datetime(when)\n"
    "now = when or _now()\n"
    "date, delta = _date_and_delta(value, now=now)\n"
    "if date is None:\n"
    "    return str(value)\n"
    "if isinstance(value, (dt.datetime, dt.timedelta)):\n"
    "    future = date > now\n"
    "ago = _('%s from now') if future else _('%s ago')\n"
    "delta = naturaldelta(delta, months, minimum_unit)\n"
    "if delta == _('a moment'):\n"
    "    return _('now')\n"
    "return str(ago % delta)\n";

static const char naturalday_pattern[] =
    "import datetime as dt\n"
    "try:\n"
    "    value = dt.date(value.year, value.month, value.day)\n"
    "except AttributeError:\n"
    "    return str(value)\n"
    "except (OverflowError, ValueError):\n"
    "    return str(value)\n"
    "delta = value - dt.date.today()\n"
    "if delta.days == 0:\n"
    "    return _('today')\n"
    "if delta.days == 1:\n"
    "    return _('tomorrow')\n"
    "if delta.days == -1:\n"
    "    return _('yesterday')\n"
    "return value.strftime(format)\n";

static const char naturaldate_pattern[] =
    "import datetime as dt\n"
    "try:\n"
    "    value = dt.date(value.year, value.month, value.day)\n"
    "except AttributeError:\n"
    "    return str(value)\n"
    "except (OverflowError, ValueError):\n"
    "    return str(value)\n"
    "delta = _abs_timedelta(value - dt.date.today())\n"
    "if delta.days >= 5 * 365 / 12:\n"
    "    return naturalday(value, '%b %d %Y')\n"
    "return naturalday(value)\n";

static const char precisedelta_pattern[] =
    "date, delta = _date_and_delta(value)\n"
    "if date is None:\n"
    "    return str(value)\n"
    "suppress_set = {Unit[s.upper()] for s in suppress}\n"
    "min_unit = Unit[minimum_unit.upper()]\n"
    "min_unit = _suitable_minimum_unit(min_unit, suppress_set)\n"
    "del minimum_unit\n"
    "suppress_set = _suppress_lower_units(min_unit, suppress_set)\n"
    "days = delta.days\n"
    "secs = delta.seconds\n"
    "usecs = delta.microseconds\n"
    "MICROSECONDS, MILLISECONDS, SECONDS, MINUTES, HOURS, DAYS, MONTHS, YEARS = list(Unit)\n"
    "years, days = _quotient_and_remainder(days, 365, YEARS, min_unit, suppress_set)\n"
    "months, days = _quotient_and_remainder(days, 30.5, MONTHS, min_unit, suppress_set)\n"
    "days, secs = _carry(days, secs, 24 * 3600, DAYS, min_unit, suppress_set)\n"
    "hours, secs = _quotient_and_remainder(secs, 3600, HOURS, min_unit, suppress_set)\n"
    "minutes, secs = _quotient_and_remainder(secs, 60, MINUTES, min_unit, suppress_set)\n"
    "secs, usecs = _carry(secs, usecs, 1000000.0, SECONDS, min_unit, suppress_set)\n"
    "msecs, usecs = _quotient_and_remainder(usecs, 1000, MILLISECONDS, min_unit, suppress_set)\n"
    "usecs, _unused = _carry(usecs, 0, 1, MICROSECONDS, min_unit, suppress_set)\n"
    "fmts = [('%d year', '%d years', years), ('%d month', '%d months', months), ('%d day', '%d days', days), ('%d hour', '%d hours', hours), ('%d minute', '%d minutes', minutes), ('%d second', '%d seconds', secs), ('%d millisecond', '%d milliseconds', msecs), ('%d microsecond', '%d microseconds', usecs)]\n"
    "texts: list[str] = []\n"
    "for unit, fmt in zip(reversed(Unit), fmts):\n"
    "    singular_txt, plural_txt, fmt_value = fmt\n"
    "    if fmt_value > 0 or (not texts and unit == min_unit):\n"
    "        _fmt_value = 2 if 1 < fmt_value < 2 else int(fmt_value)\n"
    "        fmt_txt = _ngettext(singular_txt, plural_txt, _fmt_value)\n"
    "        import math\n"
    "        if unit == min_unit and math.modf(fmt_value)[0] > 0:\n"
    "            fmt_txt = fmt_txt.replace('%d', format)\n"
    "        elif unit == YEARS:\n"
    "            fmt_txt = fmt_txt.replace('%d', '%s')\n"
    "            texts.append(fmt_txt % intcomma(fmt_value))\n"
    "            continue\n"
    "        texts.append(fmt_txt % fmt_value)\n"
    "    if unit == min_unit:\n"
    "        break\n"
    "if len(texts) == 1:\n"
    "    return texts[0]\n"
    "head = ', '.join(texts[:-1])\n"
    "tail = texts[-1]\n"
    "return _('%s and %s') % (head, tail)\n";

static const char natural_list_pattern[] =
    "if len(items) == 1:\n"
    "    return str(items[0])\n"
    "elif len(items) == 2:\n"
    "    return f'{str(items[0])} and {str(items[1])}'\n"
    "else:\n"
    "    return ', '.join((str(item) for item in items[:-1])) + f' and {str(items[-1])}'\n";

static const char activate_pattern[] =
    "if locale is None or locale.startswith('en'):\n"
    "    _CURRENT.locale = None\n"
    "    return _TRANSLATIONS[None]\n"
    "if path is None:\n"
    "    path = _get_default_locale_path()\n"
    "if path is None:\n"
    "    msg = \"Humanize cannot determinate the default location of the 'locale' folder. You need to pass the path explicitly.\"\n"
    "    raise Exception(msg)\n"
    "if locale not in _TRANSLATIONS:\n"
    "    translation = gettext_module.translation('humanize', path, [locale])\n"
    "    _TRANSLATIONS[locale] = translation\n"
    "_CURRENT.locale = locale\n"
    "return _TRANSLATIONS[locale]\n";

static const char deactivate_pattern[] =
    "_CURRENT.locale = None\n";

static const char abs_timedelta_pattern[] =
    "if delta.days < 0:\n"
    "    now = _now()\n"
    "    return now - (now + delta)\n"
    "return delta\n";

static const char date_and_delta_pattern[] =
    "import datetime as dt\n"
    "if not now:\n"
    "    now = _now()\n"
    "if isinstance(value, dt.datetime):\n"
    "    date = value\n"
    "    delta = now - value\n"
    "elif isinstance(value, dt.timedelta):\n"
    "    date = now - value\n"
    "    delta = value\n"
    "else:\n"
    "    try:\n"
    "        value = int(value)\n"
    "        delta = dt.timedelta(seconds=value)\n"
    "        date = now - delta\n"
    "    except (ValueError, TypeError):\n"
    "        return (None, value)\n"
    "return (date, _abs_timedelta(delta))\n";

static const char convert_aware_datetime_pattern[] =
    "import datetime as dt\n"
    "if isinstance(value, dt.datetime) and value.tzinfo is not None:\n"
    "    value = dt.datetime.fromtimestamp(value.timestamp())\n"
    "return value\n";

static const char quotient_and_remainder_pattern[] =
    "if unit == minimum_unit:\n"
    "    return (value / divisor, 0)\n"
    "if unit in suppress:\n"
    "    return (0, value)\n"
    "return divmod(value, divisor)\n";

static const char carry_pattern[] =
    "if unit == min_unit:\n"
    "    return (value1 + value2 / ratio, 0)\n"
    "if unit in suppress:\n"
    "    return (0, value2 + value1 * ratio)\n"
    "return (value1, value2)\n";

static const char suitable_minimum_unit_pattern[] =
    "if min_unit in suppress:\n"
    "    for unit in Unit:\n"
    "        if unit > min_unit and unit not in suppress:\n"
    "            return unit\n"
    "    msg = 'Minimum unit is suppressed and no suitable replacement was found'\n"
    "    raise ValueError(msg)\n"
    "return min_unit\n";

static const char suppress_lower_units_pattern[] =
    "suppress = set(suppress)\n"
    "for unit in Unit:\n"
    "    if unit == min_unit:\n"
    "        break\n"
    "    suppress.add(unit)\n"
    "return suppress\n";
