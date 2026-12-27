---
project: tensor_fenced
---

## Functions

```algodown
def multiply(a: Matrix[m, k], b: Matrix[k, n]) -> Matrix[m, n]:
    return matrix_product(a, b)

def totals(a: Matrix[m, n]) -> Vector[n]:
    return tensor_sum(a, 0)
```

## Main

```algodown
x = matrix([[1.0, 2.0, 3.0], [4.0, 5.0, 6.0]])
y = matrix([[2.0], [0.0], [-1.0]])
product = multiply(x, y)
print(product)
print(totals(x))
print(map_each(vector([2.0, 3.0]), lambda v: v + 1.0))
print(tensor_sum(product, -1))
```

## Output

```text
[[-1.0], [2.0]]
[5.0, 7.0, 9.0]
[3.0, 4.0]
[-1.0, 2.0]
```
