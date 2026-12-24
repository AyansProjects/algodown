---
project: oop_principles
---

# The principles of object-oriented programming

A shop sells books and square tiles. Every shape can calculate its area.
Every item for sale can supply a price and a label. A tile does both.

- **Abstraction** lets each shape decide how to calculate its area.
- **Inheritance** lets a square reuse the area calculation for a rectangle.
- **Polymorphism** lets one function total the areas of many different shapes.
- **Encapsulation** keeps the inventory's list private.
- **Composition** lets an inventory hold anything with the *Priced* interface.
- **Generics** let one shelf definition work with books or numbers.

## Interface: Priced

### price

Gives a number.

### label

Gives text.

## Abstract class: Shape

| field | type | default |
|---|---|---|
| name | text | "shape" |

### area

It is abstract.

Gives a number.

### describe

Gives text.

1. Return "{the *name* of *self*} with area {*self*.area() to 2 decimal places}".

## Class: Circle extends Shape

| field | type | rule |
|---|---|---|
| radius | number | >= 0 |

### area

Gives a number.

1. Let *radius* be the *radius* of *self*.
2. Return 3.141592653589793 × *radius* × *radius*.

## Class: Rectangle extends Shape

| field | type | rule |
|---|---|---|
| width | number | >= 0 |
| height | number | >= 0 |

### area

Gives a number.

1. Return the *width* of *self* × the *height* of *self*.

## Class: Square extends Rectangle implements Priced

### of

It is static.

| input | type |
|---|---|
| side | number |

Gives a Square.

1. Return Square(*side*, *side*, "square").

### describe

Gives text.

1. Return "tile: " + `super().describe()`.

### price

Gives a number.

1. Return *self*.area() × 4.0.

### label

Gives text.

1. Return "{the *width* of *self* to 1 decimal place}m tile".

## Record: Book implements Priced

| field | type |
|---|---|
| title | text |
| cost | number |

### price

Gives a number.

1. Return the *cost* of *self*.

### label

Gives text.

1. Return the *title* of *self*.

## Class: Inventory

| field | type | default |
|---|---|---|
| _items | list of Priced | [] |

### add

| input | type |
|---|---|
| item | Priced |

Gives nothing.

1. Append *item* to the *_items* of *self*.

### value

Gives a number.

1. Let *total* be 0.0.
2. For each *item* in the *_items* of *self*:
   1. Increase *total* by *item*.price().
3. Return *total*.

### labels

Gives a list of text.

1. Return the list of *item*.label() for each *item* in the *_items* of *self*.

## Class: Shelf[T]

| field | type | default |
|---|---|---|
| _items | list of T | [] |

### put

| input | type |
|---|---|
| item | T |

Gives nothing.

1. Append *item* to the *_items* of *self*.

### latest

Gives T or nothing.

1. If the length of the *_items* of *self* = 0, return nothing.
2. Return the last item of the *_items* of *self*.

### size

Gives a whole number.

1. Return the length of the *_items* of *self*.

## Functions

### total area

| input | type |
|---|---|
| shapes | list of Shape |

Gives a number.

1. Let *total* be 0.0.
2. For each *shape* in *shapes*:
   1. Increase *total* by *shape*.area().
3. Return *total*.

## Main

1. Let *shapes*, list of Shape, be [Circle(1.0, "circle"), Rectangle(2.0, 3.0, "rectangle"), Square.of(2.0)].
2. For each *shape* in *shapes*:
   1. Print *shape*.describe().
3. Print "total area {total area(*shapes*) to 3 decimal places}".
4. Let *goods* be Inventory().
5. Call *goods*.add(Book("Structure and Interpretation", 45.0)).
6. Call *goods*.add(Square.of(1.5)).
7. Call *goods*.add(Square.of(0.5)).
8. Print *goods*.labels(), *goods*.value().
9. Let *books*, Shelf of Book, be Shelf().
10. Call *books*.put(Book("Gödel, Escher, Bach", 20.0)).
11. Call *books*.put(Book("The Art of Computer Programming", 190.0)).
12. Let *numbers*, Shelf of integers, be Shelf().
13. Print *books*.size(), *books*.latest(), *numbers*.latest().

## Output

Expected output

```text
circle with area 3.14
rectangle with area 6.00
tile: square with area 4.00
total area 13.142
['Structure and Interpretation', '1.5m tile', '0.5m tile'] 55.0
2 Book(title='The Art of Computer Programming', cost=190.0) None
```
