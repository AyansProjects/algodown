# Scalar notation helpers for imported Python routines.

def md_import_py_fraction_text(numerator: int, denominator: int, negative: bool) -> str:
    if negative:
        numerator = -numerator
    return str(numerator) + "/" + str(denominator)

def md_import_py_limit_fraction(value: float, negative: bool) -> str:
    if value < 0.0009765625:
        # Below 2**-10 the closest fraction is either 0 or 1/1000.
        # Near their midpoint the exact denominator is 2**63. Divide
        # both sides of the comparison by 2 instead of storing 2**63.
        if value >= 0.00048828125 and round(value * 9223372036854775808.0) > 4611686018427387904 // 1000:
            return md_import_py_fraction_text(1, 1000, negative)
        return "0/1"

    scaled = value
    shift = 0
    while scaled < 68719476736.0:
        scaled *= 65536.0
        shift += 16
    while scaled < 4503599627370496.0:
        scaled *= 2.0
        shift += 1
    n = round(scaled)
    original_denominator = 2 ** shift
    d = original_denominator
    p0 = 0
    q0 = 1
    p1 = 1
    q1 = 0
    # Successive continued-fraction convergents of the exact dyadic value.
    while d != 0:
        a = n // d
        if q1 != 0 and a > (1000 - q0) // q1:
            break
        p2 = p0 + a * p1
        q2 = q0 + a * q1
        remainder = n % d
        p0 = p1
        q0 = q1
        p1 = p2
        q1 = q2
        n = d
        d = remainder
    if d == 0:
        return md_import_py_fraction_text(p1, q1, negative)

    factor = (1000 - q0) // q1
    other_denominator = q0 + factor * q1
    # The midpoint comparison is equivalent to 2*d*other_denominator
    # <= original_denominator. Division keeps the result inside int64.
    if d <= original_denominator // (2 * other_denominator):
        return md_import_py_fraction_text(p1, q1, negative)
    return md_import_py_fraction_text(p0 + factor * p1, other_denominator, negative)

def md_import_py_fractional(value: float) -> str:
    magnitude = abs(value)
    if magnitude >= 4503599627370496.0:
        return md_import_py_numeric_float(value)
    whole = round(magnitude)
    if whole > magnitude:
        whole -= 1
    fraction = md_import_py_limit_fraction(magnitude - whole, value < 0.0)
    if whole == 0:
        return fraction
    if value < 0.0:
        whole = -whole
    if fraction == "0/1":
        return str(whole)
    return str(whole) + " " + fraction
