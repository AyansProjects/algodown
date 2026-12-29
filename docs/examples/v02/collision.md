---
project: collision
algodown: 0.2
---

# A collision keeps its momentum

Two carts meet on a level track and stay together. Momentum is the same before and after, and some kinetic energy
becomes heat.

## Class: Cart

| field | type | unit |
|---|---|---|
| mass | number | kg |
| velocity | number | m/s |

### momentum

Gives a number in kg·m/s.

Defined by *self*.mass × *self*.velocity.

#### Tests

| self.mass | self.velocity | expected |
|---|---|---|
| 2 | 3 | 6 |
| 2 | -3 | -6 |

### energy

Gives a number in J.

Defined by 0.5 × *self*.mass × *self*.velocity^2.

## Function: join

| input | type |
|---|---|
| a | Cart |
| b | Cart |

Gives a Cart.

1. Let *mass* be *a*.mass + *b*.mass.
2. Return Cart(*mass*, (*a*.momentum() + *b*.momentum()) / *mass*).

## Test: Momentum is conserved

1. For each *speed* in [-2.0, 0.0, 0.5, 4.0]:
   1. Let *a* be Cart(1.5, *speed*).
   2. Let *b* be Cart(0.5, 1.0).
   3. Let *joined* be join(*a*, *b*).
   4. Check that *joined*.momentum() = *a*.momentum() + *b*.momentum() ± 0.000001.
   5. Check that *joined*.energy() ≤ *a*.energy() + *b*.energy().
