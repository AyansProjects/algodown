---
project: tensor_edges
---

# Empty boxes, a single row and rounding

An empty shared dimension leaves six zeros. Adding the four measurements
in order gives one. In the last product, rounding the second multiplication
before adding it to −1 gives zero. A fused multiply-add would keep −2⁻¹⁰⁴.

## Main

1. Let *left* be zero matrix(2, 0).
2. Let *right* be zero matrix(0, 3).
3. Print the matrix product of *left* and *right*.
4. Print the sum of *left* over columns.
5. Print the sum of *right* over rows.
6. Let *empty* be the vector [].
7. Print the sum of *empty*.
8. Let *measurements* be the vector [1e16, 1.0, -1e16, 1.0].
9. Print the sum of *measurements*.
10. Let *row* be the matrix [[1e16, 1.0, -1e16, 1.0]].
11. Let *column* be the matrix [[1.0], [1.0], [1.0], [1.0]].
12. Print the matrix product of *row* and *column*.
13. Let *values* be the vector [-2.0, 0.0, 3.0].
14. Print map each(*values*, the function that maps *x* to *x* × *x*).
15. Print *values*.
16. Let *table* be the matrix [[1.0, 2.0, 3.0], [-4.0, 5.0, 6.0]].
17. Print the sum of *table* over rows.
18. Print the sum of *table* over columns.
19. Print the sum of *table*.
20. Let *a* be the matrix [[-1.0, 1.0000000000000002]].
21. Let *b* be the matrix [[1.0], [0.9999999999999998]].
22. Print the matrix product of *a* and *b*.
