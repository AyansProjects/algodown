---
project: linalg
---

# linalg: vectors and matrices

Vectors are `list[float]`, matrices are `list[list[float]]` (a list of rows). Every function returns a new
list and leaves its arguments alone. Indexes start at 0. Lengths are not checked: adding vectors of different
lengths fails with an index error, like any list access out of range.

Write `use: linalg` in a spec's front matter to call these; only the functions the program calls (and what
they call) go into the build.

## Functions

Making vectors and matrices.

```algodown
def zeros_vec(n: int) -> list[float]:
    return [0.0 for _ in range(n)]

def ones_vec(n: int) -> list[float]:
    return [1.0 for _ in range(n)]

def zeros_mat(rows: int, cols: int) -> list[list[float]]:
    return [[0.0 for _ in range(cols)] for _ in range(rows)]

def ones_mat(rows: int, cols: int) -> list[list[float]]:
    return [[1.0 for _ in range(cols)] for _ in range(rows)]

def eye(n: int) -> list[list[float]]:
    """The n-by-n identity matrix."""
    a = zeros_mat(n, n)
    for i in range(n):
        a[i][i] = 1.0
    return a

def linspace(a: float, b: float, n: int) -> list[float]:
    """n evenly spaced values from a to b; the last one is exactly b."""
    if n < 2:
        return [b]
    return [a + k * (b - a) / (n - 1) for k in range(n - 1)] + [b]
```

Element-wise arithmetic.

```algodown
def vadd(a: list[float], b: list[float]) -> list[float]:
    return [a[i] + b[i] for i in range(len(a))]

def vsub(a: list[float], b: list[float]) -> list[float]:
    return [a[i] - b[i] for i in range(len(a))]

def vmul(a: list[float], b: list[float]) -> list[float]:
    """Element-wise product."""
    return [a[i] * b[i] for i in range(len(a))]

def vdiv(a: list[float], b: list[float]) -> list[float]:
    return [a[i] / b[i] for i in range(len(a))]

def vneg(a: list[float]) -> list[float]:
    return [-x for x in a]

def vscale(a: list[float], s: float) -> list[float]:
    return [x * s for x in a]

def vshift(a: list[float], s: float) -> list[float]:
    return [x + s for x in a]

def vpow(a: list[float], p: float) -> list[float]:
    return [x ** p for x in a]

def madd(a: list[list[float]], b: list[list[float]]) -> list[list[float]]:
    return [vadd(a[i], b[i]) for i in range(len(a))]

def msub(a: list[list[float]], b: list[list[float]]) -> list[list[float]]:
    return [vsub(a[i], b[i]) for i in range(len(a))]

def mmul(a: list[list[float]], b: list[list[float]]) -> list[list[float]]:
    """Element-wise product of two matrices."""
    return [vmul(a[i], b[i]) for i in range(len(a))]

def mscale(a: list[list[float]], s: float) -> list[list[float]]:
    return [vscale(row, s) for row in a]
```

Products, norms and solving `a x = b`.

```algodown
def dot(a: list[float], b: list[float]) -> float:
    s = 0.0
    for i in range(len(a)):
        s += a[i] * b[i]
    return s

def norm(a: list[float]) -> float:
    """Euclidean length."""
    return sqrt(dot(a, a))

def column(m: list[list[float]], j: int) -> list[float]:
    return [row[j] for row in m]

def transpose(m: list[list[float]]) -> list[list[float]]:
    return [column(m, j) for j in range(len(m[0]))]

def matvec(m: list[list[float]], v: list[float]) -> list[float]:
    return [dot(row, v) for row in m]

def vecmat(v: list[float], m: list[list[float]]) -> list[float]:
    return [dot(v, column(m, j)) for j in range(len(m[0]))]

def matmul(a: list[list[float]], b: list[list[float]]) -> list[list[float]]:
    return [vecmat(row, b) for row in a]

def outer(a: list[float], b: list[float]) -> list[list[float]]:
    return [[x * y for y in b] for x in a]

def solve(a_in: list[list[float]], b_in: list[float]) -> list[float]:
    """x with a x = b, by Gaussian elimination with partial pivoting. Raises an error if a is singular."""
    a = copy(a_in)
    b = copy(b_in)
    n = len(b)
    for k in range(n):
        p = k
        for i in range(k + 1, n):
            if abs(a[i][k]) > abs(a[p][k]):
                p = i
        if a[p][k] == 0.0:
            raise Error("matrix is singular")
        if p != k:
            row = copy(a[k])
            a[k] = copy(a[p])
            a[p] = copy(row)
            t = b[k]
            b[k] = b[p]
            b[p] = t
        for i in range(k + 1, n):
            f = a[i][k] / a[k][k]
            for j in range(k, n):
                a[i][j] -= f * a[k][j]
            b[i] -= f * b[k]
    x = zeros_vec(n)
    for i in range(n - 1, -1, -1):
        s = b[i]
        for j in range(i + 1, n):
            s -= a[i][j] * x[j]
        x[i] = s / a[i][i]
    return x
```

Reductions.

```algodown
def cumsum(a: list[float]) -> list[float]:
    out: list[float] = []
    s = 0.0
    for x in a:
        s += x
        out.append(s)
    return out

def prod(a: list[float]) -> float:
    p = 1.0
    for x in a:
        p *= x
    return p

def mean(a: list[float]) -> float:
    return sum(a) / len(a)
```

## Main

The module's own test: it prints `linalg.txt` in every language.

```algodown
a = [[4.0, -2.0, 1.0], [-2.0, 4.0, -2.0], [1.0, -2.0, 4.0]]
b = [11.0, -16.0, 17.0]
print(solve(a, b))
print(matvec(a, [1.0, 2.0, 3.0]), vecmat([1.0, 2.0, 3.0], a))
print(matmul(a, eye(3)) == a, transpose([[1.0, 2.0], [3.0, 4.0]]))
print(dot([1.0, 2.0, 3.0], [4.0, 5.0, 6.0]), norm([3.0, 4.0]))
print(linspace(0.0, 1.0, 5), linspace(2.0, 3.0, 1))
print(vadd([1.0, 2.0], [3.0, 4.0]), vsub([1.0, 2.0], [3.0, 4.0]), vmul([1.0, 2.0], [3.0, 4.0]), vdiv([1.0, 2.0], [4.0, 8.0]))
print(vneg([1.0, -2.0]), vscale([1.0, 2.0], 0.5), vshift([1.0, 2.0], 1.0), vpow([2.0, 3.0], 2.0))
print(madd(ones_mat(2, 2), eye(2)), msub(zeros_mat(1, 2), ones_mat(1, 2)), mmul(eye(2), ones_mat(2, 2)))
print(mscale(eye(2), 3.0), outer([1.0, 2.0], [3.0, 4.0, 5.0]))
print(cumsum([1.0, 2.0, 3.5]), prod([1.5, 2.0, 4.0]), mean([1.0, 2.0, 4.5]), zeros_vec(2), ones_vec(3))
try:
    solve([[1.0, 2.0], [2.0, 4.0]], [1.0, 2.0])
except Error as e:
    print("error:", e.message)
```
