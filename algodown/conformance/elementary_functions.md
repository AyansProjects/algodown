---
project: elementary_functions
---

`exp`, `log`, `sin` and the rest give the same digits in every language: Algodown carries its own correctly
rounded versions (the `elementary` standard library module) instead of calling each platform's maths library.
Huge arguments, signed zeros, values that round to a subnormal and `**` are where libraries disagree most.

## Main

```algodown
print(exp(1.0), exp(-745.0), exp(709.7), log(10.0), log2(1e+300), log10(2.0))
print(sin(1e+22), cos(1e+22), tan(1.5707963267948966), sin(-0.0), cos(1e+300))
print(atan(1.0), atan2(-0.0, -1.0), atan2(1.0, 0.0), asin(0.5), acos(-0.3))
print(sinh(1e-08), cosh(710.0), tanh(-0.5), sinh(-0.0))
x = 1.1
print(x ** 2, x ** 0.5, 2.0 ** -1074.5, (-8.0) ** 3.0, 10.0 ** 22.0)
for k in range(1, 6):
    t = 0.7 * k
    print(k, sin(t) * sin(t) + cos(t) * cos(t), exp(log(t)))
```
