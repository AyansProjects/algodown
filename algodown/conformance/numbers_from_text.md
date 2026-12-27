---
project: numbers_from_text
---

# Numbers from text

`int` and `float` read a number as school mathematics writes it: the digits
0 to 9 with an optional sign and, for `float`, a decimal point with digits
on both sides and standard form (`3.5e2`). Spaces, tabs and line breaks
around the number are ignored, and a number too small for a float rounds
toward zero. Any other text stops the program: here the last text read is
`nan`, which is not a number.

## Main

```algodown
wholes = ["42", "-7", "+3", " 12 ", "\t-0\n", "007", "9223372036854775807", "-9223372036854775808", "\r\n15\r\n"]
print([int(t) for t in wholes])
numbers = ["2.5", "-0.75", "3.5e2", "1E-9", "+1.5", "-0", "007.50", " 1e308 ", "1e-400", "-1e-400"]
print([float(t) for t in numbers])
print(float("123456789012345678901234567890"), float("5"), float("0.1") + float("0.2"))
print(int("2026") + 1, float("0.5") * 2.0)
least = -9223372036854775808
print(least, int("-9223372036854775808") == least)
text = "nan"
print("reading", text, "stops the program:")
print(float(text))
print("not reached")
```
