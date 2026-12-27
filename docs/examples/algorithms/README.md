# Algorithms

The algorithms of a first computer science course, from searching a list to shortest paths, as complete
Algodown programs. Each file explains its algorithms in prose (with their cost in `O(...)`), defines them, and
runs them on small examples in `## Main`. Compare the expected results in the Output sections.
Chapters 1–9 use numbered English steps. Try changing the list in
[Sorting](02_sorting.md) or the starting point in [Graph traversal](09_graph_traversal.md)
and predict the result. Chapters 10–17 show the alternate fenced notation.

After building the compiler and the C pack, run a chapter from the repository root.

```sh
algodown/build/algodown test docs/examples/algorithms/02_sorting.md --target c
```

The test compares every line with the answer in the document. Use `run` to
see what your own edited steps print.

[Current support](../../targets.md#features-by-target)

| File | Algorithms |
|---|---|
| [01 Searching](01_searching.md) | linear search, binary search (loop and recursive), lower bound, counting in a sorted list, integer square root, peak finding |
| [02 Sorting](02_sorting.md) | bubble, selection, insertion, merge sort, quick sort (in place), counting sort |
| [03 Recursion](03_recursion.md) | factorial, fast power, digit sum, reversing, palindromes, Towers of Hanoi, permutations, subsets, Ackermann |
| [04 Number theory](04_number_theory.md) | Euclid's gcd, lcm, primality, sieve of Eratosthenes, prime factors, modular exponentiation, number bases, Fibonacci, perfect numbers, Collatz |
| [05 Strings](05_strings.md) | palindromes, anagrams, naive and Knuth-Morris-Pratt search, run-length encoding, Caesar cipher, common prefix, word frequencies |
| [06 Stacks and queues](06_stacks_and_queues.md) | generic `Stack[T]` and `Queue[T]`, balanced brackets, shunting-yard, postfix evaluation, next greater element, Josephus |
| [07 Linked lists](07_linked_lists.md) | building and walking, reversing, middle (tortoise and hare), removing, merging sorted lists, k-th from the end |
| [08 Binary trees](08_binary_trees.md) | search tree insert and lookup, in/pre/post-order, level order, height, leaves, validation, lowest common ancestor |
| [09 Graph traversal](09_graph_traversal.md) | BFS, DFS (recursive and with a stack), shortest unweighted path, components, cycle detection, topological sort, bipartite check |
| [10 Shortest paths](10_shortest_paths.md) | Dijkstra, Bellman-Ford with negative cycle detection, Floyd-Warshall |
| [11 Dynamic programming](11_dynamic_programming.md) | memoized Fibonacci, stairs, coin change (fewest and ways), LCS, edit distance, 0/1 knapsack, longest increasing subsequence, Kadane, grid paths |
| [12 Backtracking](12_backtracking.md) | N-queens, subset sum, combinations, balanced parentheses, sudoku, word search |
| [13 Greedy](13_greedy.md) | activity selection, merging intervals, fractional knapsack, coin change (and where greedy fails), jump game, platforms, cookies |
| [14 Matrices and grids](14_matrices_and_grids.md) | transpose, multiplication, rotation, spiral order, determinant, Pascal's triangle, counting islands, maze BFS, Game of Life |
| [15 Heaps](15_heaps.md) | a binary min-heap class, heap sort, k largest, running median, merging k sorted lists |
| [16 Union-find](16_union_find.md) | disjoint sets with path compression and union by size, Kruskal's minimum spanning tree, redundant edges |
| [17 Two pointers and hashing](17_two_pointers_and_hashing.md) | two sum, pair sums, in-place dedupe, sliding windows, longest substring without repeats, most water, Dutch flag, anagram groups |

## Reading the steps

- **Who may change a list?** Quick sort declares `Changes *xs*.` Bubble
  sort starts with `Let *xs* be a copy of *items*.` The fenced spelling of
  a changeable input is `Mut[list[int]]`.
- **What happens when a child is missing?** Save the child with
  `Let *left* be the *left* of *node*.` Then check `If *left* is not nothing:`
  before following the link. A field can change between the check and use.
- **How do positions work?** Item 1 is the first item. The range from 1 to 5
  includes both 1 and 5. A fenced index starts at 0 and a fenced range
  excludes its upper bound.
- **Why split an operation into two steps?** Read a list before changing it.
  For example, save the last number in one step and append its successor in
  the next. This makes the evaluation order explicit.
