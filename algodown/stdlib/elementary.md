---
project: elementary
---

# elementary: exp, log, sin and the other elementary functions

The language's `exp`, `log`, `log2`, `log10`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sinh`,
`cosh`, `tanh` and `**` with a float exponent are these functions. A spec doesn't need `use:` for them: the
compiler adds the ones a program needs. They are written here once, in Algodown, so every language runs the same
additions, multiplications, divisions and square roots in the same order. Those operations are correctly
rounded in every language (IEEE 754), so the results agree to the last bit everywhere.

**Accuracy.** Each function computes its result as a double-double (two floats whose sum carries about 106
bits) and rounds that once. The result is the correctly rounded value unless the exact value lies within
about 2^-100 (relative) of the halfway point between two floats, which almost never happens. So the results
also match Python's `math` module, except where the platform's own library is off by one bit.

**Errors** stop the program like other bugs: `math domain error` for an input with no real result (`log` of
zero or a negative number, `asin(2.0)`, `sin` of an infinity, a negative number to a non-integer power, zero
to a negative power), `math range error` for a finite input whose result is too large for a float
(`exp(1000.0)`).

The methods:

- **Double-double arithmetic.** `math_two_sum` and `math_two_prod` (Dekker's algorithm with Veltkamp's
  split) give the exact rounding error of a sum and a product, so a pair of floats can carry 106 bits.
- **exp.** `x = k ln 2 + r` with ln 2 in three parts (Cody and Waite), then `exp(r) - 1` from a Taylor
  series of `r / 16` (its small terms in plain floats), squared back four times
  (`e(2a) = e(a) (2 + e(a))`), then `2^k`.
- **log.** A rough value `y` from a short series, then one Newton step on `exp`: `log x = y + log(x e^-y)`.
- **sin, cos, tan.** Reduction by π/2 with π/2 in four parts (Cody and Waite) up to 2^20, and Payne and
  Hanek's method with 1440 bits of 2/π beyond that or when the reduced value is tiny; then Taylor series.
- **atan, atan2, asin, acos.** A rough value `y`, then `atan t = y + atan((t cos y - sin y) / (cos y + t sin y))`.
- **sinh, cosh, tanh** from `exp(x) - 1`; **x ** y** as `exp(y log x)` with both in double-double.

## Functions

Double-double building blocks. A double-double is a pair `(hi, lo)` of floats with `hi = hi + lo` rounded.

```algodown
def math_two_sum(a: float, b: float) -> tuple[float, float]:
    s = a + b
    bb = s - a
    return s, (a - (s - bb)) + (b - bb)

def math_fast_two_sum(a: float, b: float) -> tuple[float, float]:
    s = a + b
    return s, b - (s - a)

def math_split(a: float) -> tuple[float, float]:
    c = 134217729.0 * a
    hi = c - (c - a)
    return hi, a - hi

def math_two_prod(a: float, b: float) -> tuple[float, float]:
    p = a * b
    ah, al = math_split(a)
    bh, bl = math_split(b)
    return p, ((ah * bh - p) + ah * bl + al * bh) + al * bl

def math_dd_add(ah: float, al: float, bh: float, bl: float) -> tuple[float, float]:
    s, e = math_two_sum(ah, bh)
    t, f = math_two_sum(al, bl)
    s2, e2 = math_fast_two_sum(s, e + t)
    return math_fast_two_sum(s2, e2 + f)

def math_dd_mul(ah: float, al: float, bh: float, bl: float) -> tuple[float, float]:
    p, e = math_two_prod(ah, bh)
    return math_fast_two_sum(p, e + (ah * bl + al * bh))

def math_dd_mul_d(ah: float, al: float, b: float) -> tuple[float, float]:
    p, e = math_two_prod(ah, b)
    return math_fast_two_sum(p, e + al * b)

def math_dd_div(ah: float, al: float, bh: float, bl: float) -> tuple[float, float]:
    q1 = ah / bh
    ph, pl = math_dd_mul_d(bh, bl, q1)
    rh, rl = math_dd_add(ah, al, -ph, -pl)
    q2 = rh / bh
    ph2, pl2 = math_dd_mul_d(bh, bl, q2)
    rh2, rl2 = math_dd_add(rh, rl, -ph2, -pl2)
    q3 = rh2 / bh
    s, e = math_fast_two_sum(q1, q2)
    return math_dd_add(s, e, q3, 0.0)

def math_dd_sqrt(ah: float, al: float) -> tuple[float, float]:
    x = sqrt(ah)
    ph, pl = math_two_prod(x, x)
    rh, rl = math_dd_add(ah, al, -ph, -pl)
    return math_fast_two_sum(x, rh / (2.0 * x))
```

Powers of two, exponents and the sign of zero. These scale exactly whenever the result is a normal float.

```algodown
def math_pow2(k: int) -> float:
    r = 1.0
    n = k
    if n >= 0:
        if n >= 512:
            r = r * 1.3407807929942597e+154
            n = n - 512
        if n >= 256:
            r = r * 1.157920892373162e+77
            n = n - 256
        if n >= 128:
            r = r * 3.402823669209385e+38
            n = n - 128
        if n >= 64:
            r = r * 1.8446744073709552e+19
            n = n - 64
        if n >= 32:
            r = r * 4294967296.0
            n = n - 32
        if n >= 16:
            r = r * 65536.0
            n = n - 16
        if n >= 8:
            r = r * 256.0
            n = n - 8
        if n >= 4:
            r = r * 16.0
            n = n - 4
        if n >= 2:
            r = r * 4.0
            n = n - 2
        if n >= 1:
            r = r * 2.0
        return r
    n = -n
    if n >= 512:
        r = r * 7.458340731200207e-155
        n = n - 512
    if n >= 256:
        r = r * 8.636168555094445e-78
        n = n - 256
    if n >= 128:
        r = r * 2.938735877055719e-39
        n = n - 128
    if n >= 64:
        r = r * 5.421010862427522e-20
        n = n - 64
    if n >= 32:
        r = r * 2.3283064365386963e-10
        n = n - 32
    if n >= 16:
        r = r * 1.52587890625e-05
        n = n - 16
    if n >= 8:
        r = r * 0.00390625
        n = n - 8
    if n >= 4:
        r = r * 0.0625
        n = n - 4
    if n >= 2:
        r = r * 0.25
        n = n - 2
    if n >= 1:
        r = r * 0.5
    return r

def math_scale(x: float, k: int) -> float:
    y = x
    n = k
    while n > 1023:
        y = y * 8.98846567431158e+307
        n = n - 1023
    while n < -1022:
        y = y * 2.2250738585072014e-308
        n = n + 1022
    return y * math_pow2(n)

def math_exponent(x: float) -> int:
    y = x
    e = 0
    if y < 2.2250738585072014e-308:
        y = y * 1.8014398509481984e+16
        e = -54
    if y >= 2.0:
        if y >= 1.3407807929942597e+154:
            y = y * 7.458340731200207e-155
            e = e + 512
        if y >= 1.157920892373162e+77:
            y = y * 8.636168555094445e-78
            e = e + 256
        if y >= 3.402823669209385e+38:
            y = y * 2.938735877055719e-39
            e = e + 128
        if y >= 1.8446744073709552e+19:
            y = y * 5.421010862427522e-20
            e = e + 64
        if y >= 4294967296.0:
            y = y * 2.3283064365386963e-10
            e = e + 32
        if y >= 65536.0:
            y = y * 1.52587890625e-05
            e = e + 16
        if y >= 256.0:
            y = y * 0.00390625
            e = e + 8
        if y >= 16.0:
            y = y * 0.0625
            e = e + 4
        if y >= 4.0:
            y = y * 0.25
            e = e + 2
        if y >= 2.0:
            e = e + 1
        return e
    if y < 1.0:
        if y < 1.4916681462400413e-154:
            y = y * 1.3407807929942597e+154
            e = e - 512
        if y < 1.7272337110188889e-77:
            y = y * 1.157920892373162e+77
            e = e - 256
        if y < 5.877471754111438e-39:
            y = y * 3.402823669209385e+38
            e = e - 128
        if y < 1.0842021724855044e-19:
            y = y * 1.8446744073709552e+19
            e = e - 64
        if y < 4.656612873077393e-10:
            y = y * 4294967296.0
            e = e - 32
        if y < 3.0517578125e-05:
            y = y * 65536.0
            e = e - 16
        if y < 0.0078125:
            y = y * 256.0
            e = e - 8
        if y < 0.125:
            y = y * 16.0
            e = e - 4
        if y < 0.5:
            y = y * 4.0
            e = e - 2
        if y < 1.0:
            e = e - 1
    return e

def math_is_negative(x: float) -> bool:
    return x < 0.0 or (x == 0.0 and str(x) == "-0.0")
```

Rounding a double-double times `2^k` to one float, once, also when the result is subnormal.

```algodown
def math_round_scaled(h: float, l: float, k: int) -> float:
    if k >= -1021 or (k == -1022 and h >= 1.0):
        return math_scale(h, k)
    a = math_scale(h, 1074 + k)
    b = math_scale(l, 1074 + k)
    s, e = math_two_sum(a, b)
    f = floor(s)
    d = (s - float(f)) - 0.5
    n = f
    if d > 0.0 or (d == 0.0 and e > 0.0):
        n = f + 1
    elif d == 0.0 and e == 0.0 and f % 2 == 1:
        n = f + 1
    return float(n) * 2.220446049250313e-16 * 2.2250738585072014e-308
```

The exponential: `exp(x) - 1` near zero, and `exp(x)` as a double-double times `2^k`.

```algodown
def math_expm1_core(rh: float, rl: float) -> tuple[float, float]:
    # exp(a) - 1 for a = r / 16 by Taylor series, then squared back four times. The terms from a^8 / 9! on are
    # below 2^-55 of the result, so plain floats carry them; the first eight terms are double-doubles.
    hi: list[float] = [1.0, 1.0, 0.5, 0.16666666666666666, 0.041666666666666664, 0.008333333333333333,
                       0.001388888888888889, 0.0001984126984126984, 2.48015873015873e-05]
    lo: list[float] = [0.0, 0.0, 0.0, 9.25185853854297e-18, 2.3129646346357427e-18, 1.1564823173178714e-19,
                       -5.300543954373577e-20, 1.7209558293420705e-22, 2.1511947866775882e-23]
    ah = rh * 0.0625
    al = rl * 0.0625
    q = (((((7.647163731819816e-13 * ah + 1.1470745597729725e-11) * ah + 1.6059043836821613e-10) * ah
           + 2.08767569878681e-09) * ah + 2.505210838544172e-08) * ah + 2.755731922398589e-07) * ah \
        + 2.7557319223985893e-06
    ph, pl = math_dd_mul_d(ah, al, q)
    ph, pl = math_dd_add(ph, pl, hi[8], lo[8])
    for i in range(7, 0, -1):
        ph, pl = math_dd_mul(ph, pl, ah, al)
        ph, pl = math_dd_add(ph, pl, hi[i], lo[i])
    uh, ul = math_dd_mul(ph, pl, ah, al)
    for _ in range(4):
        th, tl = math_dd_add(uh, ul, 2.0, 0.0)
        uh, ul = math_dd_mul(uh, ul, th, tl)
    return uh, ul

def math_exp_dd(xh: float, xl: float) -> tuple[float, float, int]:
    k = floor(xh * 1.4426950408889634 + 0.5)
    t = xh - float(k) * 0.6931471805592082
    rh, rl = math_two_sum(t, -(float(k) * 7.371002565161996e-13))
    rh2, rl2 = math_fast_two_sum(rh, (rl - float(k) * 5.8029889835956905e-25) + xl)
    uh, ul = math_expm1_core(rh2, rl2)
    h, l = math_dd_add(1.0, 0.0, uh, ul)
    return h, l, k

def math_expm1_dd(x: float) -> tuple[float, float]:
    if abs(x) <= 0.34:
        return math_expm1_core(x, 0.0)
    h, l, k = math_exp_dd(x, 0.0)
    return math_dd_add(math_scale(h, k), math_scale(l, k), -1.0, 0.0)

def math_exp(x: float) -> float:
    if x != x:
        return x
    if x < -746.0:
        return 0.0
    if x > 1.7976931348623157e+308:
        return x
    if x > 710.0:
        assert False, "math range error"
    h, l, k = math_exp_dd(x, 0.0)
    y = math_round_scaled(h, l, k)
    if y > 1.7976931348623157e+308:
        assert False, "math range error"
    return y
```

Logarithms.

```algodown
def math_log_dd(x: float) -> tuple[float, float]:
    e = math_exponent(x)
    m = math_scale(x, -e)
    if m > 1.4142135623730951:
        m = m * 0.5
        e = e + 1
    f = m - 1.0
    s = f / (2.0 + f)
    z = s * s
    p = ((((((0.06666666666666667 * z + 0.07692307692307693) * z + 0.09090909090909091) * z
           + 0.1111111111111111) * z + 0.14285714285714285) * z + 0.2) * z + 0.3333333333333333) * z + 1.0
    y0 = float(e) * 0.6931471805599453 + 2.0 * s * p
    k = floor(-y0 * 1.4426950408889634 + 0.5)
    t = -y0 - float(k) * 0.6931471805592082
    rh, rl = math_two_sum(t, -(float(k) * 7.371002565161996e-13))
    rh2, rl2 = math_fast_two_sum(rh, rl - float(k) * 5.8029889835956905e-25)
    uh, ul = math_expm1_core(rh2, rl2)
    x2 = math_scale(x, k)
    ph, pl = math_dd_mul_d(uh, ul, x2)
    wh, wl = math_dd_add(ph, pl, x2 - 1.0, 0.0)
    w2 = wh * wh
    ch, cl = math_dd_add(wh, wl, w2 * wh / 3.0 - 0.5 * w2, 0.0)
    return math_dd_add(y0, 0.0, ch, cl)

def math_log_check(x: float) -> bool:
    if x != x or x > 1.7976931348623157e+308:
        return False
    if x <= 0.0:
        assert False, "math domain error"
    return True

def math_log(x: float) -> float:
    if not math_log_check(x):
        return x
    h, l = math_log_dd(x)
    return h

def math_log2(x: float) -> float:
    if not math_log_check(x):
        return x
    h, l = math_log_dd(x)
    rh, rl = math_dd_mul(h, l, 1.4426950408889634, 2.0355273740931033e-17)
    return rh

def math_log10(x: float) -> float:
    if not math_log_check(x):
        return x
    h, l = math_log_dd(x)
    rh, rl = math_dd_mul(h, l, 0.4342944819032518, 1.098319650216765e-17)
    return rh
```

Sine and cosine of a reduced argument `|r| <= π/4`, and the reduction itself.

```algodown
def math_sin_core(rh: float, rl: float) -> tuple[float, float]:
    hi: list[float] = [1.0, -0.16666666666666666, 0.008333333333333333, -0.0001984126984126984,
                       2.7557319223985893e-06, -2.505210838544172e-08, 1.6059043836821613e-10,
                       -7.647163731819816e-13, 2.8114572543455206e-15, -8.22063524662433e-18,
                       1.9572941063391263e-20, -3.868170170630684e-23, 6.446950284384474e-26,
                       -9.183689863795546e-29, 1.1309962886447716e-31]
    lo: list[float] = [0.0, -9.25185853854297e-18, 1.1564823173178714e-19, -1.7209558293420705e-22,
                       -1.858393274046472e-22, 1.448814070935912e-24, 1.2585294588752098e-26,
                       -7.03872877733453e-30, 1.6508842730861433e-31, -2.2141894119604265e-34,
                       -1.3643503830087908e-36, 8.843177655482344e-40, -1.9330404233703465e-42,
                       -1.4303150396787322e-45, 1.0498015412959506e-47]
    zh, zl = math_dd_mul(rh, rl, rh, rl)
    q = hi[14]                                  # the terms from z^9 on are below 2^-60: plain floats
    for j in range(13, 8, -1):
        q = q * zh + hi[j]
    ph, pl = math_dd_mul_d(zh, zl, q)
    ph, pl = math_dd_add(ph, pl, hi[8], lo[8])
    for i in range(7, -1, -1):
        ph, pl = math_dd_mul(ph, pl, zh, zl)
        ph, pl = math_dd_add(ph, pl, hi[i], lo[i])
    return math_dd_mul(ph, pl, rh, rl)

def math_cos_core(rh: float, rl: float) -> tuple[float, float]:
    hi: list[float] = [1.0, -0.5, 0.041666666666666664, -0.001388888888888889, 2.48015873015873e-05,
                       -2.755731922398589e-07, 2.08767569878681e-09, -1.1470745597729725e-11,
                       4.779477332387385e-14, -1.5619206968586225e-16, 4.110317623312165e-19,
                       -8.896791392450574e-22, 1.6117375710961184e-24, -2.4795962632247976e-27,
                       3.279889237069838e-30]
    lo: list[float] = [0.0, 0.0, 2.3129646346357427e-18, 5.300543954373577e-20, 2.1511947866775882e-23,
                       -2.3767714622250297e-23, -1.20734505911326e-25, -2.0655512752830745e-28,
                       4.399205485834081e-31, -1.1910679660273754e-32, 1.4412973378659527e-36,
                       7.911402614872376e-38, -3.6846573564509766e-41, 1.2953730964765229e-43,
                       1.5117542744029879e-46]
    zh, zl = math_dd_mul(rh, rl, rh, rl)
    q = hi[14]                                  # the terms from z^9 on are below 2^-60: plain floats
    for j in range(13, 8, -1):
        q = q * zh + hi[j]
    ph, pl = math_dd_mul_d(zh, zl, q)
    ph, pl = math_dd_add(ph, pl, hi[8], lo[8])
    for i in range(7, -1, -1):
        ph, pl = math_dd_mul(ph, pl, zh, zl)
        ph, pl = math_dd_add(ph, pl, hi[i], lo[i])
    return ph, pl

def math_payne_hanek(x: float) -> tuple[float, float, int]:
    digits: list[int] = [10680707, 7228996, 1387004, 2578385, 16069853, 12639074, 9804092, 4427841, 16666979,
                         11263675, 12935607, 2387514, 4345298, 14681673, 3074569, 13734428, 16653803, 1880361,
                         10960616, 8533493, 3062596, 8710556, 7349940, 6258241, 3772886, 3769171, 3798172,
                         8675211, 12450088, 3874808, 9961438, 366607, 15675153, 9132554, 7151469, 3571407,
                         2607881, 12013382, 4155038, 6285869, 7677882, 13102053, 15825725, 473591, 9065106,
                         15363067, 6271263, 9264392, 5636912, 4652155, 7056368, 13614112, 10155062, 1944035,
                         9527646, 15080200, 6658437, 6231200, 6832269, 16767104]
    ax = abs(x)
    e = math_exponent(ax) - 52
    m = floor(math_scale(ax, -e))
    q = e // 24
    p = math_ipow2(e - 24 * q)
    v0 = (m % 16777216) * p
    v1 = (m // 16777216) * p + v0 // 16777216
    chunks: list[int] = [v0 % 16777216, v1 % 16777216, (v1 // 16777216) % 16777216, v1 // 281474976710656]
    cols: list[int] = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    for t in range(11):
        total = 0
        for i in range(4):
            j = q + i - 1 + t
            if j >= 0 and j < len(digits):
                total = total + chunks[i] * digits[j]
        cols[t] = total
    for t in range(10, 0, -1):
        cols[t - 1] = cols[t - 1] + cols[t] // 16777216
        cols[t] = cols[t] % 16777216
    quadrant = cols[0] % 4
    fh = 0.0
    fl = 0.0
    for t in range(10, 0, -1):
        fh, fl = math_dd_add(fh, fl, float(cols[t]), 0.0)
        fh = fh * 5.960464477539063e-08
        fl = fl * 5.960464477539063e-08
    if fh >= 0.5:
        fh, fl = math_dd_add(fh, fl, -1.0, 0.0)
        quadrant = (quadrant + 1) % 4
    rh, rl = math_dd_mul(fh, fl, 1.5707963267948966, 6.123233995736766e-17)
    if x < 0.0:
        return -rh, -rl, (4 - quadrant) % 4
    return rh, rl, quadrant

def math_ipow2(k: int) -> int:
    r = 1
    for _ in range(k):
        r = r * 2
    return r

def math_reduce(x: float) -> tuple[float, float, int]:
    ax = abs(x)
    if ax < 1048576.0:
        n = floor(ax * 0.6366197723675814 + 0.5)
        t = ax - float(n) * 1.5707963267341256
        rh, rl = math_two_sum(t, -(float(n) * 6.077100506303966e-11))
        rh2, rl2 = math_two_sum(rh, -(float(n) * 2.0222662487111665e-21))
        h, l = math_fast_two_sum(rh2, (rl + rl2) - float(n) * 8.4784276603689e-32)
        if abs(h) > 9.5367431640625e-07:
            if x < 0.0:
                return -h, -l, (4 - n % 4) % 4
            return h, l, n % 4
    return math_payne_hanek(x)

def math_trig_check(x: float) -> bool:
    if x != x:
        return False
    if abs(x) > 1.7976931348623157e+308:
        assert False, "math domain error"
    return True

def math_sin(x: float) -> float:
    if not math_trig_check(x):
        return x
    if abs(x) < 1.4901161193847656e-08:
        return x
    if abs(x) <= 0.7853981633974483:
        h, l = math_sin_core(x, 0.0)
        return h
    rh, rl, q = math_reduce(x)
    sh = 0.0
    sl = 0.0
    if q % 2 == 0:
        sh, sl = math_sin_core(rh, rl)
    else:
        sh, sl = math_cos_core(rh, rl)
    if q >= 2:
        return -sh
    return sh

def math_cos(x: float) -> float:
    if not math_trig_check(x):
        return x
    if abs(x) < 7.450580596923828e-09:
        return 1.0
    if abs(x) <= 0.7853981633974483:
        h, l = math_cos_core(x, 0.0)
        return h
    rh, rl, q = math_reduce(x)
    ch = 0.0
    cl = 0.0
    if q % 2 == 0:
        ch, cl = math_cos_core(rh, rl)
    else:
        ch, cl = math_sin_core(rh, rl)
    if q == 1 or q == 2:
        return -ch
    return ch

def math_tan(x: float) -> float:
    if not math_trig_check(x):
        return x
    if abs(x) < 7.450580596923828e-09:          # 2^-27: below it x^3/3 is under half a unit in the last place
        return x
    rh = x
    rl = 0.0
    q = 0
    if abs(x) > 0.7853981633974483:
        rh, rl, q = math_reduce(x)
    sh, sl = math_sin_core(rh, rl)
    ch, cl = math_cos_core(rh, rl)
    if q % 2 == 0:
        th, tl = math_dd_div(sh, sl, ch, cl)
        return th
    th2, tl2 = math_dd_div(ch, cl, sh, sl)
    return -th2
```

Inverse tangent and the functions built on it.

```algodown
def math_atan_rough(t: float) -> float:
    a = t / (1.0 + sqrt(1.0 + t * t))
    b = a / (1.0 + sqrt(1.0 + a * a))
    z = b * b
    p = ((((((((0.058823529411764705 - 0.05263157894736842 * z) * z - 0.06666666666666667) * z
              + 0.07692307692307693) * z - 0.09090909090909091) * z + 0.1111111111111111) * z
           - 0.14285714285714285) * z + 0.2) * z - 0.3333333333333333) * z + 1.0
    return 4.0 * b * p

def math_atan_dd(th: float, tl: float) -> tuple[float, float]:
    y0 = math_atan_rough(th)
    sh, sl = math_sin_core(y0, 0.0)
    ch, cl = math_cos_core(y0, 0.0)
    ah, al = math_dd_mul(th, tl, ch, cl)
    nh, nl = math_dd_add(ah, al, -sh, -sl)
    bh, bl = math_dd_mul(th, tl, sh, sl)
    dh, dl = math_dd_add(ch, cl, bh, bl)
    qh, ql = math_dd_div(nh, nl, dh, dl)
    eh, el = math_dd_add(qh, ql, -(qh * qh * qh) / 3.0, 0.0)
    return math_dd_add(y0, 0.0, eh, el)

def math_atan_ratio(yh: float, yl: float, xh: float, xl: float) -> tuple[float, float]:
    if yh <= xh:
        th, tl = math_dd_div(yh, yl, xh, xl)
        return math_atan_dd(th, tl)
    th2, tl2 = math_dd_div(xh, xl, yh, yl)
    ah, al = math_atan_dd(th2, tl2)
    return math_dd_add(1.5707963267948966, 6.123233995736766e-17, -ah, -al)

def math_atan(x: float) -> float:
    if x != x:
        return x
    ax = abs(x)
    if ax < 7.450580596923828e-09:
        return x
    r = 1.5707963267948966
    if ax < 1.152921504606847e+18:
        h, l = math_atan_ratio(ax, 0.0, 1.0, 0.0)
        r = h
    if x < 0.0:
        return -r
    return r

def math_atan2(y: float, x: float) -> float:
    if x != x or y != y:
        return x + y
    yneg = math_is_negative(y)
    r = 0.0
    if y == 0.0:
        if math_is_negative(x):
            r = 3.141592653589793
        else:
            return y
    elif abs(x) > 1.7976931348623157e+308 and abs(y) > 1.7976931348623157e+308:
        r = 0.7853981633974483
        if x < 0.0:
            r = 2.356194490192345
    elif abs(y) > 1.7976931348623157e+308 or x == 0.0:
        r = 1.5707963267948966
    elif abs(x) > 1.7976931348623157e+308:
        if x > 0.0:
            return 0.0 * y
        r = 3.141592653589793
    else:
        ax = abs(x)
        ay = abs(y)
        big = ax
        small = ay
        if ay > ax:
            big = ay
            small = ax
        eb = math_exponent(big)
        ah = 0.0
        al = 0.0
        if eb - math_exponent(small) > 60:
            t = small / big
            if ay <= ax:
                ah = t
            else:
                ah, al = math_dd_add(1.5707963267948966, 6.123233995736766e-17, -t, 0.0)
        else:
            ah, al = math_atan_ratio(math_scale(ay, -eb), 0.0, math_scale(ax, -eb), 0.0)
        if x < 0.0:
            ah, al = math_dd_add(3.141592653589793, 1.2246467991473532e-16, -ah, -al)
        r = ah
    if yneg:
        return -r
    return r

def math_asin(x: float) -> float:
    if x != x:
        return x
    ax = abs(x)
    if ax > 1.0:
        assert False, "math domain error"
    if ax < 1.4901161193847656e-08:
        return x
    r = 1.5707963267948966
    if ax < 1.0:
        sh, sl = math_one_minus_square_root(ax)
        h, l = math_atan_ratio(ax, 0.0, sh, sl)
        r = h
    if x < 0.0:
        return -r
    return r

def math_acos(x: float) -> float:
    if x != x:
        return x
    ax = abs(x)
    if ax > 1.0:
        assert False, "math domain error"
    if ax == 1.0:
        if x > 0.0:
            return 0.0
        return 3.141592653589793
    sh, sl = math_one_minus_square_root(ax)
    h, l = math_atan_ratio(sh, sl, ax, 0.0)
    if x < 0.0:
        h2, l2 = math_dd_add(3.141592653589793, 1.2246467991473532e-16, -h, -l)
        return h2
    return h

def math_one_minus_square_root(ax: float) -> tuple[float, float]:
    ah, al = math_two_sum(1.0, -ax)
    bh, bl = math_two_sum(1.0, ax)
    ph, pl = math_dd_mul(ah, al, bh, bl)
    return math_dd_sqrt(ph, pl)
```

Hyperbolic functions and powers.

```algodown
def math_exp_half(ax: float) -> float:
    xh, xl = math_dd_add(ax, 0.0, -0.6931471805599453, -2.3190468138462996e-17)
    h, l, k = math_exp_dd(xh, xl)
    y = math_round_scaled(h, l, k)
    if y > 1.7976931348623157e+308:
        assert False, "math range error"
    return y

def math_sinh(x: float) -> float:
    if x != x or abs(x) > 1.7976931348623157e+308:
        return x
    ax = abs(x)
    if ax < 1.4901161193847656e-08:
        return x
    if ax > 711.0:
        assert False, "math range error"
    r = 0.0
    if ax > 40.0:
        r = math_exp_half(ax)
    else:
        eh, el = math_expm1_dd(ax)
        dh, dl = math_dd_add(eh, el, 1.0, 0.0)
        qh, ql = math_dd_div(eh, el, dh, dl)
        sh, sl = math_dd_add(eh, el, qh, ql)
        r = sh * 0.5
    if x < 0.0:
        return -r
    return r

def math_cosh(x: float) -> float:
    if x != x:
        return x
    ax = abs(x)
    if ax > 1.7976931348623157e+308:
        return ax
    if ax < 7.450580596923828e-09:
        return 1.0
    if ax > 711.0:
        assert False, "math range error"
    if ax > 40.0:
        return math_exp_half(ax)
    eh, el = math_expm1_dd(ax)
    sh, sl = math_dd_mul(eh, el, eh, el)
    dh, dl = math_dd_add(eh, el, 1.0, 0.0)
    qh, ql = math_dd_div(sh, sl, dh * 2.0, dl * 2.0)
    rh, rl = math_dd_add(1.0, 0.0, qh, ql)
    return rh

def math_tanh(x: float) -> float:
    if x != x:
        return x
    ax = abs(x)
    if ax < 7.450580596923828e-09:              # 2^-27, as in math_tan: x^3/3 is under half a unit
        return x
    r = 1.0
    if ax < 22.0:
        eh, el = math_expm1_dd(2.0 * ax)
        dh, dl = math_dd_add(eh, el, 2.0, 0.0)
        qh, ql = math_dd_div(eh, el, dh, dl)
        r = qh
    if x < 0.0:
        return -r
    return r

def math_pow(x: float, y: float) -> float:
    if y == 0.0 or x == 1.0:
        return 1.0
    if x != x or y != y:
        return x + y
    ay = abs(y)
    is_int = ay >= 9007199254740992.0
    odd = False
    if not is_int and ay <= 1.7976931348623157e+308:
        fy = floor(y)
        is_int = float(fy) == y
        odd = is_int and fy % 2 == 1
    ax = abs(x)
    if ay > 1.7976931348623157e+308:
        if ax == 1.0:
            return 1.0
        if (ax < 1.0) == (y > 0.0):
            return 0.0
        return ay
    if ax > 1.7976931348623157e+308:
        if x > 0.0 or not odd:
            if y > 0.0:
                return ax
            return 0.0
        if y > 0.0:
            return x
        return -0.0
    if x == 0.0:
        if y < 0.0:
            assert False, "math domain error"
        if odd:
            return x
        return 0.0
    if x < 0.0 and not is_int:
        assert False, "math domain error"
    if y == 1.0:
        return x
    if ax == 1.0:
        if odd:
            return -1.0
        return 1.0
    if ay > 1e+19:
        if (ax > 1.0) == (y > 0.0):
            assert False, "math range error"
        return 0.0
    r = 0.0
    if y == 2.0:
        r = ax * ax
    elif y == 0.5:
        r = sqrt(ax)
    elif y == -1.0:
        r = 1.0 / ax
    else:
        lh, ll = math_log_dd(ax)
        th, tl = math_dd_mul_d(lh, ll, y)
        if th > 710.0:
            assert False, "math range error"
        if th >= -746.0:
            h, l, k = math_exp_dd(th, tl)
            r = math_round_scaled(h, l, k)
    if r > 1.7976931348623157e+308:
        assert False, "math range error"
    if x < 0.0 and odd:
        return -r
    return r
```

## Functions

Positions and amounts in English steps, where the first item is item 1. A step such as `item *i* of *xs*` calls one of
these when the compiler can't tell that `*i*` is large enough. A subscript below zero would count from the other end.

```algodown
def checked_position(position: int) -> int:
    assert position >= 1, f"position {position} is below 1"
    return position - 1

def checked_from_end(position: int) -> int:
    assert position >= 1, f"position {position} from the end is below 1"
    return -position

def checked_amount(amount: int) -> int:
    assert amount >= 0, f"{amount} is not an amount of items"
    return amount

def checked_last(amount: int) -> int:
    assert amount >= 0, f"{amount} is not an amount of items"
    if amount == 0:
        return 9223372036854775807
    return -amount
```

## Main

Values that are easy to check, the edge cases, and arguments far from zero.

```algodown
print(math_exp(1.0), math_exp(-1.0), math_exp(0.0), math_exp(709.0), math_exp(-740.0), math_exp(1e-20))
print(math_log(2.0), math_log(10.0), math_log(1.0), math_log(1e-300), math_log(5e-324), math_log(1.0000001))
print(math_log2(8.0), math_log2(10.0), math_log10(1000.0), math_log10(2.0), math_log10(1e-5))
print(math_sin(1.0), math_cos(1.0), math_tan(1.0), math_sin(-0.0), math_cos(0.0))
print(math_sin(3.141592653589793), math_cos(1.5707963267948966), math_sin(1e22), math_cos(1e300))
print(math_sin(100.0), math_cos(-1000.5), math_tan(1.5707963267948966), math_sin(1048576.5))
print(math_atan(1.0), math_atan(-1e300), math_atan(1e-10), math_atan(0.5), math_atan(3.0))
print(math_atan2(1.0, 1.0), math_atan2(1.0, -1.0), math_atan2(-1.0, -1.0), math_atan2(-0.0, -1.0))
print(math_atan2(0.0, 0.0), math_atan2(1e-300, 1e300), math_atan2(3.0, 4.0), math_atan2(-0.0, 2.0))
print(math_asin(0.5), math_asin(-1.0), math_asin(0.999999), math_acos(0.5), math_acos(-0.5), math_acos(0.99999999))
print(math_sinh(1.0), math_sinh(-0.001), math_sinh(50.0), math_cosh(1.0), math_cosh(-30.0), math_tanh(0.5))
print(math_tanh(-25.0), math_tanh(1e-5), math_cosh(1e-9), math_sinh(710.0))
print(math_pow(2.0, 0.5), math_pow(2.0, 10.0), math_pow(-2.0, 3.0), math_pow(10.0, -2.0), math_pow(8.0, 1.0 / 3.0))
print(math_pow(1.5, 2.0), math_pow(0.0, 3.0), math_pow(-0.0, 3.0), math_pow(2.0, -1074.0), math_pow(10.0, 308.0))
```
