---
project: stacks_and_queues
---

# Stacks and queues

A **stack** returns the last item added, like a pile of plates.
A **queue** returns the first, like a line at a counter. Put A and B
into each. The stack gives back B first and the queue gives back A.

## Class: Stack[T]

| field | type | default |
|---|---|---|
| items | list of T | [] |

### push

| input | type |
|---|---|
| x | T |

Gives nothing.

1. Append *x* to the *items* of *self*.

### pop

Gives T.

1. If *self*.is_empty(), stop with the error "pop from an empty stack".
2. Return *self*.items.pop().

### peek

Gives T.

1. Return the last item of *self*.items.

### is empty

Gives true or false.

1. Return *self*.size() = 0.

### size

Gives a whole number.

1. Return the length of *self*.items.

## Class: Queue[T]

New arrivals go into the inbox. When the outbox empties, move the inbox into
it in reverse order. The oldest arrival comes out first. Each item crosses
once, so the amortised cost of each operation is O(1).

| field | type | default |
|---|---|---|
| inbox | list of T | [] |
| outbox | list of T | [] |

### enqueue

| input | type |
|---|---|
| x | T |

Gives nothing.

1. Append *x* to the *inbox* of *self*.

### dequeue

Gives T.

1. If the length of *self*.outbox = 0:
   1. While the length of *self*.inbox > 0:
      1. Let *next* be *self*.inbox.pop().
      2. Append *next* to the *outbox* of *self*.
2. If the length of *self*.outbox = 0, stop with the error "dequeue from an empty queue".
3. Return *self*.outbox.pop().

### size

Gives a whole number.

1. Return the length of *self*.inbox + the length of *self*.outbox.

## Functions

### is balanced

| input | type |
|---|---|
| text | text |

Gives true or false.

> Every closing bracket must match the most recent unmatched opening bracket.

1. Let *pairs* be {")" ↦ "(", "]" ↦ "[", "}}" ↦ "{{"}.
2. Let *stack*, Stack of text, be Stack().
3. For each *mark* in *text*:
   1. If *mark* is in "([{{":
      1. Call *stack*.push(*mark*).
   2. Otherwise, if *mark* is in *pairs*:
      1. If *stack*.is_empty(), return false.
      2. If *stack*.pop() ≠ the value for *mark* in *pairs*, return false.
4. Return *stack*.is_empty().

### precedence

| input | type |
|---|---|
| symbol | text |

Gives a whole number.

> Multiplication and division come before addition and subtraction.

1. If *symbol* = "+" or *symbol* = "-", return 1.
2. If *symbol* = "*" or *symbol* = "/", return 2.
3. Return 0.

### to postfix

| input | type |
|---|---|
| tokens | list of text |

Gives a list of text.

> Dijkstra’s shunting-yard algorithm moves each operator after its operands. For example, 3 + 4 × 2 becomes 3 4 2 × +.

1. Let *result*, list of text, be [].
2. Let *operators*, Stack of text, be Stack().
3. For each *token* in *tokens*:
   1. If *token* = "(":
      1. Call *operators*.push(*token*).
   2. Otherwise, if *token* = ")":
      1. While *operators*.peek() ≠ "(":
         1. Append *operators*.pop() to *result*.
      2. Call *operators*.pop().
   3. Otherwise, if precedence(*token*) > 0:
      1. While not *operators*.is_empty() and precedence(*operators*.peek()) ≥ precedence(*token*):
         1. Append *operators*.pop() to *result*.
      2. Call *operators*.push(*token*).
   4. Otherwise:
      1. Append *token* to *result*.
4. While not *operators*.is_empty():
   1. Append *operators*.pop() to *result*.
5. Return *result*.

### evaluate postfix

| input | type |
|---|---|
| tokens | list of text |

Gives a number.

> Push each number. When an operator arrives, take the right operand first. The order matters for subtraction and division.

1. Let *values*, Stack of numbers, be Stack().
2. For each *token* in *tokens*:
   1. If precedence(*token*) > 0:
      1. Let *right* be *values*.pop().
      2. Let *left* be *values*.pop().
      3. If *token* = "+":
         1. Call *values*.push(*left* + *right*).
      4. Otherwise, if *token* = "-":
         1. Call *values*.push(*left* - *right*).
      5. Otherwise, if *token* = "*":
         1. Call *values*.push(*left* × *right*).
      6. Otherwise:
         1. Call *values*.push(*left* / *right*).
   2. Otherwise:
      1. Call *values*.push(*token* as a number).
3. Return *values*.pop().

### next greater

| input | type |
|---|---|
| xs | list of whole numbers |

Gives a list of whole numbers.

> Keep the positions still waiting for a larger neighbour to their right. Each enters and leaves the stack at most once, so the whole scan takes O(n) time.

1. Let *n* be the length of *xs*.
2. Let *result* be *n* copies of -1.
3. Let *waiting*, Stack of whole numbers, be Stack().
4. For *i* from 1 to *n*:
   1. While not *waiting*.is_empty():
      1. Let *j* be *waiting*.peek().
      2. If item *j* of *xs* ≥ item *i* of *xs*, stop the loop.
      3. Set item *j* of *result* to item *i* of *xs*.
      4. Call *waiting*.pop().
   2. Call *waiting*.push(*i*).
5. Return *result*.

### hot potato

| input | type |
|---|---|
| names | list of text |
| k | whole number |

Gives text.

> Pass the potato *k* times. The next player leaves. Repeat until one player remains.

1. Let *players*, Queue of text, be Queue().
2. For each *name* in *names*:
   1. Call *players*.enqueue(*name*).
3. While *players*.size() > 1:
   1. Repeat *k* times:
      1. Let *next* be *players*.dequeue().
      2. Call *players*.enqueue(*next*).
   2. Call *players*.dequeue().
4. Return *players*.dequeue().

## Main

1. For each *text* in ["([]{{}})", "([)]", "((", ""]:
   1. Print repr(*text*), "balanced:", is balanced(*text*).
2. Let *expression* be "( 3 + 4 ) * 2 - 10 / 4".split().
3. Let *postfix* be to postfix(*expression*).
4. Print "postfix:", " ".join(*postfix*), "=", evaluate postfix(*postfix*).
5. Print "next greater of [4, 5, 2, 25, 7, 8]:", next greater([4, 5, 2, 25, 7, 8]).
6. Print "hot potato winner:", hot potato(["Ada", "Bill", "Chen", "Dee", "Eve", "Fay"], 7).
7. Let *empty*, Stack of whole numbers, be Stack().
8. Try:
   1. Call *empty*.pop().
9. If that fails with error *e*:
   1. Print "error:", *e*.message.

## Output

Expected output

```text
'([]{})' balanced: True
'([)]' balanced: False
'((' balanced: False
'' balanced: True
postfix: 3 4 + 2 * 10 4 / - = 11.5
next greater of [4, 5, 2, 25, 7, 8]: [5, 25, 25, -1, 8, -1]
hot potato winner: Chen
error: pop from an empty stack
```
