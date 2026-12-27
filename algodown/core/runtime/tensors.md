---
project: tensor_loops
---

# Vectors and matrices in row order

The checker keeps the dimensions. These loops implement the operations
after shape checking. A vector uses one row. Keeping the two sizes lets
us tell a matrix with no rows from a matrix with no columns.

## Class: MdTensorStorage

| field | type |
|---|---|
| height | int |
| width | int |
| entries | list[float] |

## Functions

### md tensor check size

| input | type |
|---|---|
| height | whole number |
| width | whole number |

1. Check that *height* ≥ 0 and *width* ≥ 0; otherwise stop with "negative tensor size".
2. Check that *height* ≤ 2147483647 and *width* ≤ 2147483647; otherwise stop with "tensor dimension overflow".
3. If *width* > 0:
   1. Check that *height* ≤ ⌊2147483647 / *width*⌋; otherwise stop with "tensor size overflow".

### md tensor zeros

| input | type |
|---|---|
| height | whole number |
| width | whole number |

Gives MdTensorStorage.

1. Call md tensor check size(*height*, *width*).
2. Let *entries*, list of numbers, be [].
3. Repeat *height* × *width* times:
   1. Append 0.0 to *entries*.
4. Return MdTensorStorage(*height*, *width*, a copy of *entries*).

### md tensor vector

| input | type |
|---|---|
| values | list of numbers |

Gives MdTensorStorage.

1. Call md tensor check size(1, the length of *values*).
2. Return MdTensorStorage(1, the length of *values*, a copy of *values*).

### md tensor matrix

| input | type |
|---|---|
| rows | list of lists of numbers |

Gives MdTensorStorage.

1. Let *height* be the length of *rows*.
2. Let *width* be 0.
3. If *height* > 0:
   1. Set *width* to the length of (item 1 of *rows*).
4. Call md tensor check size(*height*, *width*).
5. For each *row* in *rows*:
   1. Check that the length of *row* = *width*; otherwise stop with "ragged matrix".
6. Let *entries*, list of numbers, be [].
7. For each *row* in *rows*:
   1. Extend *entries* with *row*.
8. Return MdTensorStorage(*height*, *width*, a copy of *entries*).

### md tensor size

| input | type |
|---|---|
| grid | MdTensorStorage |
| axis | whole number |

Gives a whole number.

1. If *axis* = 0, return the *height* of *grid*.
2. Return the *width* of *grid*.

### md tensor require

| input | type |
|---|---|
| grid | MdTensorStorage |
| axis | whole number |
| expected | whole number |
| message | text |

Gives MdTensorStorage.

1. Check that md tensor size(*grid*, *axis*) = *expected*; otherwise stop with *message*.
2. Return *grid*.

### md tensor map

| input | type |
|---|---|
| grid | MdTensorStorage |
| transform | function from number to number |

Gives MdTensorStorage.

1. Let *entries*, list of numbers, be [].
2. For each *value* in the *entries* of *grid*:
   1. Append transform(*value*) to *entries*.
3. Return MdTensorStorage(the *height* of *grid*, the *width* of *grid*, a copy of *entries*).

### md tensor total

| input | type |
|---|---|
| grid | MdTensorStorage |

Gives a number.

1. Let *total* be 0.0.
2. For each *value* in the *entries* of *grid*:
   1. Increase *total* by *value*.
3. Return *total*.

### md tensor reduce

| input | type |
|---|---|
| grid | MdTensorStorage |
| axis | whole number |

Gives MdTensorStorage.

1. Let *kept* be md tensor size(*grid*, 1 - *axis*).
2. Let *removed* be md tensor size(*grid*, *axis*).
3. Let *entries*, list of numbers, be [].
4. For *i* from 1 to *kept*:
   1. Let *total* be 0.0.
   2. For *j* from 1 to *removed*:
      1. Let *position* be (*i* - 1) × *removed* + *j*.
      2. If *axis* = 0:
         1. Set *position* to (*j* - 1) × *kept* + *i*.
      3. Increase *total* by item *position* of (the *entries* of *grid*).
   3. Append *total* to *entries*.
5. Return MdTensorStorage(1, *kept*, a copy of *entries*).

### md tensor product

| input | type |
|---|---|
| left | MdTensorStorage |
| right | MdTensorStorage |

Gives MdTensorStorage.

1. Let *height* be the *height* of *left*.
2. Let *shared* be the *width* of *left*.
3. Let *width* be the *width* of *right*.
4. Check that *shared* = the *height* of *right*; otherwise stop with "matrix product dimensions disagree".
5. Call md tensor check size(*height*, *width*).
6. Let *entries*, list of numbers, be [].
7. If *width* > 0:
   1. For *i* from 1 to *height*:
      1. For *j* from 1 to *width*:
         1. Let *total* be 0.0.
         2. For *k* from 1 to *shared*:
            1. Let *a* be item ((*i* - 1) × *shared* + *k*) of (the *entries* of *left*).
            2. Let *b* be item ((*k* - 1) × *width* + *j*) of (the *entries* of *right*).
            3. Let *product* be *a* × *b*.
            4. Increase *total* by *product*.
         3. Append *total* to *entries*.
8. Return MdTensorStorage(*height*, *width*, a copy of *entries*).

### md tensor values

| input | type |
|---|---|
| grid | MdTensorStorage |

Gives a list of numbers.

1. Return a copy of (the *entries* of *grid*).

### md tensor rows

| input | type |
|---|---|
| grid | MdTensorStorage |

Gives a list of lists of numbers.

1. Let *rows*, list of lists of numbers, be [].
2. Let *position* be 1.
3. For *i* from 1 to the *height* of *grid*:
   1. Let *row*, list of numbers, be [].
   2. For *j* from 1 to the *width* of *grid*:
      1. Append item *position* of (the *entries* of *grid*) to *row*.
      2. Increase *position* by 1.
   3. Append a copy of *row* to *rows*.
4. Return *rows*.
