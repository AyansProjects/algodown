---
project: number_theory
---

# Number theory

Start with positive integers. Try 84 and 36 in Euclid’s algorithm.
The successive remainders are 12 and 0, so 12 is their greatest common
divisor. The same operation, taking a remainder, lets us test divisibility,
write a number in a new base and sum its digits.

## Functions

### gcd

| input | type |
|---|---|
| a | whole number |
| b | whole number |

Gives a whole number.

> Replace the larger problem with a smaller one. The common divisors of *a* and *b* also divide the remainder.

1. While *b* ≠ 0:
   1. Let *remainder* be *a* mod *b*.
   2. Set *a* to *b*.
   3. Set *b* to *remainder*.
2. Return *a*.

### lcm

| input | type |
|---|---|
| a | whole number |
| b | whole number |

Gives a whole number.

> To find the least common multiple, divide out the shared factor before multiplying.

1. Let *common* be gcd(*a*, *b*).
2. Return ⌊*a* / *common*⌋ × *b*.

### is prime

| input | type |
|---|---|
| n | whole number |

Gives true or false.

> If two factors multiply to *n*, the smaller one cannot exceed its square root.

1. If *n* < 2, return false.
2. Let *d* be 2.
3. While *d* × *d* ≤ *n*:
   1. If *n* mod *d* = 0, return false.
   2. Increase *d* by 1.
4. Return true.

### sieve

| input | type |
|---|---|
| n | whole number |

Gives a list of whole numbers.

> In the sieve of Eratosthenes, cross out multiples starting at the square of each prime. The smaller multiples have already been crossed out.

1. Let *candidates* be *n* copies of true.
2. Let *primes*, list of whole numbers, be [].
3. For *p* from 2 to *n*:
   1. If item *p* of *candidates*:
      1. Append *p* to *primes*.
      2. For *multiple* from *p* × *p* to *n* in steps of *p*:
         1. Set item *multiple* of *candidates* to false.
4. Return *primes*.

### prime factors

| input | type |
|---|---|
| n | whole number |

Gives a list of whole numbers.

> Take out each factor as many times as it divides the remaining number.

1. Let *factors*, list of whole numbers, be [].
2. Let *d* be 2.
3. While *d* × *d* ≤ *n*:
   1. While *n* mod *d* = 0:
      1. Append *d* to *factors*.
      2. Divide *n* by *d*, rounding down.
   2. Increase *d* by 1.
4. If *n* > 1, append *n* to *factors*.
5. Return *factors*.

### modular power

| input | type |
|---|---|
| base | whole number |
| exponent | whole number |
| m | whole number |

Gives a whole number.

> Keep only the remainder after each multiplication. Each step halves the remaining exponent.

1. Let *result* be 1 mod *m*.
2. Reduce *base* mod *m*.
3. While *exponent* > 0:
   1. If *exponent* mod 2 = 1:
      1. Set *result* to (*result* × *base*) mod *m*.
   2. Set *base* to (*base* × *base*) mod *m*.
   3. Divide *exponent* by 2, rounding down.
4. Return *result*.

### to base

| input | type |
|---|---|
| n | whole number |
| base | whole number |

Gives text.

> For bases 2 through 16, each remainder gives the next digit from the right.

1. Let *digits* be "0123456789ABCDEF".
2. If *n* = 0, return "0".
3. Let *result* be "".
4. While *n* > 0:
   1. Let *position* be (*n* mod *base*) + 1.
   2. Set *result* to item *position* of *digits* + *result*.
   3. Divide *n* by *base*, rounding down.
5. Return *result*.

### from base

| input | type |
|---|---|
| text | text |
| base | whole number |

Gives a whole number.

> Read a valid numeral from left to right. Shift the accumulated value one place before adding each digit.

1. Let *digits* be "0123456789ABCDEF".
2. Let *value* be 0.
3. For each *letter* in *text*.upper():
   1. Set *value* to *value* × *base* + *digits*.find(*letter*).
4. Return *value*.

### fibonacci

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

> Keep two consecutive terms. Computing term *n* takes *n* additions.

1. Let *a*, *b* be 0, 1.
2. Repeat *n* times:
   1. Let *next* be *a* + *b*.
   2. Set *a* to *b*.
   3. Set *b* to *next*.
3. Return *a*.

### is perfect

| input | type |
|---|---|
| n | whole number |

Gives true or false.

> A perfect number equals the sum of its proper divisors. For example, 6 = 1 + 2 + 3. Count a square root only once.

1. Let *total* be 1.
2. Let *d* be 2.
3. While *d* × *d* ≤ *n*:
   1. If *n* mod *d* = 0:
      1. Increase *total* by *d*.
      2. Let *partner* be ⌊*n* / *d*⌋.
      3. If *d* ≠ *partner*, increase *total* by *partner*.
   2. Increase *d* by 1.
4. Return *n* > 1 and *total* = *n*.

### collatz steps

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

> Count how many times the Collatz rule must be applied to reach 1 for the chosen starting number.

1. Let *steps* be 0.
2. While *n* ≠ 1:
   1. If *n* mod 2 = 0:
      1. Divide *n* by 2, rounding down.
   2. Otherwise:
      1. Set *n* to 3 × *n* + 1.
   3. Increase *steps* by 1.
3. Return *steps*.

### digital root

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

> Sum the digits repeatedly until a single digit remains.

1. While *n* ≥ 10:
   1. Let *total* be 0.
   2. While *n* > 0:
      1. Increase *total* by *n* mod 10.
      2. Divide *n* by 10, rounding down.
   3. Set *n* to *total*.
2. Return *n*.

## Main

1. Print "gcd(84, 36) =", gcd(84, 36), " lcm(4, 6) =", lcm(4, 6).
2. Print "primes below 50:", sieve(49).
3. Print "is 97 prime?", is prime(97), " is 91 prime?", is prime(91).
4. Print "prime factors of 360:", prime factors(360), " of 9973:", prime factors(9973).
5. Print "7^128 mod 13 =", modular power(7, 128, 13), " 2^100 mod 1000000007 =", modular power(2, 100, 1000000007).
6. Print "255 in base 2:", to base(255, 2), " base 16:", to base(255, 16), " base 7:", to base(255, 7).
7. Print "'ff' from base 16:", from base("ff", 16), " '101010' from base 2:", from base("101010", 2).
8. Let *series*, list of whole numbers, be [].
9. For *index* from 0 to 14:
   1. Append fibonacci(*index*) to *series*.
10. Print "fibonacci:", *series*.
11. Print "fibonacci(90) =", fibonacci(90).
12. Let *perfect*, list of whole numbers, be [].
13. For *number* from 1 to 9999:
    1. If is perfect(*number*), append *number* to *perfect*.
14. Print "perfect numbers below 10000:", *perfect*.
15. Print "collatz steps for 27:", collatz steps(27).
16. Print "digital root of 493193:", digital root(493193).

## Output

Expected output

```text
gcd(84, 36) = 12  lcm(4, 6) = 12
primes below 50: [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47]
is 97 prime? True  is 91 prime? False
prime factors of 360: [2, 2, 2, 3, 3, 5]  of 9973: [9973]
7^128 mod 13 = 3  2^100 mod 1000000007 = 976371285
255 in base 2: 11111111  base 16: FF  base 7: 513
'ff' from base 16: 255  '101010' from base 2: 42
fibonacci: [0, 1, 1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144, 233, 377]
fibonacci(90) = 2880067194370816120
perfect numbers below 10000: [6, 28, 496, 8128]
collatz steps for 27: 111
digital root of 493193: 2
```
