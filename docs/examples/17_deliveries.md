---
project: deliveries
---

# How many jars and bottles did each shop order?

Each shop orders boxes of three kinds. Read across a shop's row to find
how many boxes it ordered. Read down an item's column to find how many
of that item each box holds.

| Shop | A | B | C |
|---|---:|---:|---:|
| North | 2 | 1 | 0 |
| South | 1 | 0 | 3 |

| Box | Jars | Bottles |
|---|---:|---:|
| A | 6 | 2 |
| B | 0 | 4 |
| C | 2 | 1 |

North needs 2 × 6 + 1 × 0 + 0 × 2 = 12 jars. South needs
1 × 2 + 0 × 4 + 3 × 1 = 5 bottles.

## Functions

### prepare orders

| input | type |
|---|---|
| boxes | matrix of numbers with *shops* rows and *kinds* columns |
| contents | matrix of numbers with *kinds* rows and *items* columns |

Gives a matrix of numbers with *shops* rows and *items* columns.

1. Return the matrix product of *boxes* and *contents*.

### combine orders

| input | type |
|---|---|
| orders | matrix of numbers with *shops* rows and *items* columns |

Gives a vector of *items* numbers.

1. Return the sum of *orders* over *shops*.

## Main

1. Let *boxes* be the matrix [[2.0, 1.0, 0.0], [1.0, 0.0, 3.0]].
2. Let *contents* be the matrix [[6.0, 2.0], [0.0, 4.0], [2.0, 1.0]].
3. Let *orders* be prepare orders(*boxes*, *contents*).
4. Print "Each shop:", *orders*.
5. Let *totals* be combine orders(*orders*).
6. Print "Both shops:", *totals*.
7. Let *twice* be map each(*orders*, the function that maps *x* to 2.0 × *x*).
8. Print "Twice the order:", *twice*.
9. Print "Items in all:", the sum of *totals*.

## Output

```text
Each shop: [[12.0, 8.0], [12.0, 5.0]]
Both shops: [24.0, 13.0]
Twice the order: [[24.0, 16.0], [24.0, 10.0]]
Items in all: 37.0
```
