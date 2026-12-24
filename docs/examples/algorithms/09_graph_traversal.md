---
project: graph_traversal
---

# Graph traversal

A table gives the neighbours of each vertex. Start at A. Breadth-first
search visits both B and C before moving further away. Depth-first search
follows B to D before trying another branch.

```text
D ─ B ─ A ─ C
    │       │
    E ───── F
```

## Functions

### breadth first

| input | type |
|---|---|
| graph | table from text to (list of text) |
| start | text |

Gives a list of text.

> Add a vertex to the queue when it is first discovered. Read the queue from left to right with a position that advances once per vertex.

1. Let *seen* be {*start*}.
2. Let *queue* be [*start*].
3. Let *position* be 1.
4. While *position* ≤ the length of *queue*:
   1. Let *v* be item *position* of *queue*.
   2. Increase *position* by 1.
   3. For each *w* in the value for *v* in *graph*:
      1. If *w* is not in *seen*:
         1. Add *w* to *seen*.
         2. Append *w* to *queue*.
5. Return *queue*.

### visit

| input | type |
|---|---|
| graph | table from text to (list of text) |
| v | text |
| seen | set of text |
| order | list of text |

Gives nothing.

Changes *seen* and *order*.

> Record the vertex before visiting its neighbours so that a cycle cannot send us round again.

1. Add *v* to *seen*.
2. Append *v* to *order*.
3. For each *w* in the value for *v* in *graph*:
   1. If *w* is not in *seen*:
      1. Call visit(*graph*, *w*, *seen*, *order*).

### depth first

| input | type |
|---|---|
| graph | table from text to (list of text) |
| start | text |

Gives a list of text.

> Follow each path as far as it goes. Recursive calls remember where to resume.

1. Let *seen*, set of text, be set().
2. Let *order*, list of text, be [].
3. Call visit(*graph*, *start*, *seen*, *order*).
4. Return *order*.

### depth first with stack

| input | type |
|---|---|
| graph | table from text to (list of text) |
| start | text |

Gives a list of text.

> Push neighbours in reverse order so that the first neighbour comes off the stack first.

1. Let *seen*, set of text, be set().
2. Let *order*, list of text, be [].
3. Let *stack* be [*start*].
4. While the length of *stack* > 0:
   1. Let *v* be *stack*.pop().
   2. If *v* is in *seen*, go on to the next *v*.
   3. Add *v* to *seen*.
   4. Append *v* to *order*.
   5. Let *neighbours* be a copy of the value for *v* in *graph*.
   6. Reverse *neighbours*.
   7. For each *w* in *neighbours*:
      1. If *w* is not in *seen*, append *w* to *stack*.
5. Return *order*.

### shortest path

| input | type |
|---|---|
| graph | table from text to (list of text) |
| start | text |
| goal | text |

Gives a list of text.

> A breadth-first search finds a path with the fewest edges. Remember the first route into each vertex and follow those links backwards from the goal.

1. Let *parent* be {*start* ↦ *start*}.
2. Let *queue* be [*start*].
3. Let *position* be 1.
4. While *position* ≤ the length of *queue*:
   1. Let *v* be item *position* of *queue*.
   2. Increase *position* by 1.
   3. If *v* = *goal*, stop the loop.
   4. For each *w* in the value for *v* in *graph*:
      1. If *w* is not in *parent*:
         1. Set the value for *w* in *parent* to *v*.
         2. Append *w* to *queue*.
5. If *goal* is not in *parent*, return [].
6. Let *path* be [*goal*].
7. Let *current* be *goal*.
8. While *current* ≠ *start*:
   1. Set *current* to the value for *current* in *parent*.
   2. Append *current* to *path*.
9. Reverse *path*.
10. Return *path*.

### components

| input | type |
|---|---|
| graph | table from text to (list of text) |

Gives a list of lists of text.

> In an undirected graph each new search finds one more connected component.

1. Let *seen*, set of text, be set().
2. Let *groups*, list of lists of text, be [].
3. For each *v* in *graph*:
   1. If *v* is not in *seen*:
      1. Let *part*, list of text, be [].
      2. Call visit(*graph*, *v*, *seen*, *part*).
      3. Append sorted(*part*) to *groups*.
4. Return *groups*.

### cycle from

| input | type |
|---|---|
| graph | table from text to (list of text) |
| v | text |
| state | table from text to whole number |

Gives true or false.

Changes *state*.

> State 0 means unseen, 1 means on the current path and 2 means finished. An edge back to state 1 closes a directed cycle.

1. Set the value for *v* in *state* to 1.
2. For each *w* in the value for *v* in *graph*:
   1. If the value for *w* in *state* = 1, return true.
   2. If the value for *w* in *state* = 0:
      1. Let *found* be cycle from(*graph*, *w*, *state*).
      2. If *found*, return true.
3. Set the value for *v* in *state* to 2.
4. Return false.

### has cycle

| input | type |
|---|---|
| graph | table from text to (list of text) |

Gives true or false.

> Start another search wherever the earlier searches have yet to reach.

1. Let *state*, table from text to whole number, be {}.
2. For each *v* in *graph*:
   1. Set the value for *v* in *state* to 0.
3. For each *v* in *graph*:
   1. If the value for *v* in *state* = 0:
      1. Let *found* be cycle from(*graph*, *v*, *state*).
      2. If *found*, return true.
4. Return false.

### topological sort

| input | type |
|---|---|
| graph | table from text to (list of text) |

Gives a list of text.

> Pick the alphabetically first course whose prerequisites are complete. If courses remain when the ready list empties, a cycle blocks them.

1. Let *incoming*, table from text to whole number, be {}.
2. For each *v* in *graph*:
   1. Set the value for *v* in *incoming* to 0.
3. For each *v* in *graph*:
   1. For each *w* in the value for *v* in *graph*:
      1. Increase the value for *w* in *incoming* by 1.
4. Let *ready*, list of text, be [].
5. For each *v* in *graph*:
   1. If the value for *v* in *incoming* = 0, append *v* to *ready*.
6. Let *order*, list of text, be [].
7. While the length of *ready* > 0:
   1. Sort *ready*.
   2. Let *v* be *ready*.pop(0).
   3. Append *v* to *order*.
   4. For each *w* in the value for *v* in *graph*:
      1. Decrease the value for *w* in *incoming* by 1.
      2. If the value for *w* in *incoming* = 0, append *w* to *ready*.
8. If the length of *order* ≠ the length of *graph*, stop with the error "the graph has a cycle".
9. Return *order*.

### is bipartite

| input | type |
|---|---|
| graph | table from text to (list of text) |

Gives true or false.

> Try to colour neighbouring vertices differently using only two colours. In a triangle the last edge forces a conflict.

1. Let *colour*, table from text to whole number, be {}.
2. For each *start* in *graph*:
   1. If *start* is in *colour*, go on to the next *start*.
   2. Set the value for *start* in *colour* to 0.
   3. Let *queue* be [*start*].
   4. While the length of *queue* > 0:
      1. Let *v* be *queue*.pop(0).
      2. Let *current* be the value for *v* in *colour*.
      3. For each *w* in the value for *v* in *graph*:
         1. If *w* is not in *colour*:
            1. Set the value for *w* in *colour* to 1 - *current*.
            2. Append *w* to *queue*.
         2. Otherwise, if the value for *w* in *colour* = *current*:
            1. Return false.
3. Return true.

## Main

1. Let *city* be {"A" ↦ ["B", "C"], "B" ↦ ["A", "D", "E"], "C" ↦ ["A", "F"],
   "D" ↦ ["B"], "E" ↦ ["B", "F"], "F" ↦ ["C", "E"]}.
2. Print "BFS from A:          ", breadth first(*city*, "A").
3. Print "DFS from A:          ", depth first(*city*, "A").
4. Print "DFS without recursion:", depth first with stack(*city*, "A").
5. Print "shortest A to F:     ", shortest path(*city*, "A", "F").
6. Print "shortest D to F:     ", shortest path(*city*, "D", "F").
7. Let *islands* be {"a" ↦ ["b"], "b" ↦ ["a"], "c" ↦ [], "d" ↦ ["e"], "e" ↦ ["d", "f"], "f" ↦ ["e"]}.
8. Print "components:", components(*islands*).
9. Let *courses* be {"algebra" ↦ ["calculus"], "calculus" ↦ ["physics", "statistics"],
   "programming" ↦ ["algorithms"], "algorithms" ↦ ["statistics"], "physics" ↦ [], "statistics" ↦ []}.
10. Print "course order:", topological sort(*courses*).
11. Print "cycle in courses?", has cycle(*courses*).
12. Let *loop* be {"x" ↦ ["y"], "y" ↦ ["z"], "z" ↦ ["x"]}.
13. Print "cycle in x -> y -> z -> x?", has cycle(*loop*).
14. Try:
    1. Print topological sort(*loop*).
15. If that fails with error *e*:
    1. Print "error:", *e*.message.
16. Let *square* be {"1" ↦ ["2", "4"], "2" ↦ ["1", "3"], "3" ↦ ["2", "4"], "4" ↦ ["3", "1"]}.
17. Let *triangle* be {"1" ↦ ["2", "3"], "2" ↦ ["1", "3"], "3" ↦ ["1", "2"]}.
18. Print "bipartite: square", is bipartite(*square*), " triangle", is bipartite(*triangle*).

## Output

Expected output

```text
BFS from A:           ['A', 'B', 'C', 'D', 'E', 'F']
DFS from A:           ['A', 'B', 'D', 'E', 'F', 'C']
DFS without recursion: ['A', 'B', 'D', 'E', 'F', 'C']
shortest A to F:      ['A', 'C', 'F']
shortest D to F:      ['D', 'B', 'E', 'F']
components: [['a', 'b'], ['c'], ['d', 'e', 'f']]
course order: ['algebra', 'calculus', 'physics', 'programming', 'algorithms', 'statistics']
cycle in courses? False
cycle in x -> y -> z -> x? True
error: the graph has a cycle
bipartite: square True  triangle False
```
