---
project: numerical_vectors
---

# Check one operation at a time

The answers in vectors.tsv were computed independently of Algodown. The five
measurements distinguish a sequential sum from an adjacent-pair tree.

## Functions

### combine

| input | type |
|---|---|
| a | number |
| b | number |
| c | number |

Gives a number.

1. Return *a* × *b* + *c*.

## Main

1. For each *x* in [0.0, -0.0, 5e-324, 1e-20, -0.5, 0.75, 1.0, -1.0]:
   1. Print sin(*x*).
2. For each *x* in [0.0, -1.0, 1.0, 0.75, 1e-16]:
   1. Print cos(*x*).
3. For each *x* in [-700.0, -1.0, 1e-20, 1.0, 700.0]:
   1. Print exp(*x*).
4. For each *x* in [0.5, 0.9999999999999999, 1.0, 1.0000000000000002, 2.0]:
   1. Print log(*x*).
5. Print combine(1.0000000000000002, 0.9999999999999998, -1.0).
6. Print combine(1.0000000000000002, 1.0000000000000002, -1.0).
7. Print combine(1.0, 1.0, 1.1102230246251565e-16).
8. Print combine(1.7976931348623157e308, 2.0, -1.7976931348623157e308).
9. Print sin(100.0), exp(-746.0).
10. Let *measurements* be [1e16, 1.0, -1e16, 1.0, 3.0].
11. Print sum(*measurements*).
12. For each *workers* in [1, 2, 4]:
    1. Print parallel sum(*measurements*, *workers*).
    2. Print parallel sum([1.5, 2.5, -4.0, 0.125, 0.375], *workers*).
13. Let *empty*, list of numbers, be [].
14. Print parallel sum(*empty*, 2).
15. Print parallel sum([-0.0], 4).
16. Print *measurements*.
