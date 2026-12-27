---
project: union_find
---

# Union-find and minimum spanning trees

A disjoint-set (union-find) structure tracks which items are in the same group, and merges groups, in almost
constant time per operation thanks to two tricks: path compression and union by size. Kruskal's algorithm
uses it to build a minimum spanning tree.

## Class: DisjointSet

| field  | type      | default |
|--------|-----------|---------|
| parent | list[int] | []      |
| size   | list[int] | []      |

```algodown
@static
def of(n: int) -> DisjointSet:
    return DisjointSet([i for i in range(n)], [1 for _ in range(n)])

def find(self, x: int) -> int:
    root = x
    while self.parent[root] != root:
        root = self.parent[root]
    node = x
    while self.parent[node] != root:
        up = self.parent[node]
        self.parent[node] = root
        node = up
    return root

def union(self, a: int, b: int) -> bool:
    ra = self.find(a)
    rb = self.find(b)
    if ra == rb:
        return False
    if self.size[ra] < self.size[rb]:
        tmp = ra
        ra = rb
        rb = tmp
    self.parent[rb] = ra
    self.size[ra] += self.size[rb]
    return True

def connected(self, a: int, b: int) -> bool:
    return self.find(a) == self.find(b)
```

## Record: Edge

| field  | type |
|--------|------|
| a      | int  |
| b      | int  |
| weight | int  |

## Function: kruskal

Take edges from cheapest to dearest; keep an edge if it joins two different groups (otherwise it would close
a cycle). `O(E log E)`.

```algodown
def kruskal(n: int, edges: list[Edge]) -> list[Edge]:
    groups = DisjointSet.of(n)
    tree: list[Edge] = []
    for e in sorted(edges, key=lambda e: e.weight):
        if groups.union(e.a, e.b):
            tree.append(e)
    return tree
```

## Function: count_groups

```algodown
def count_groups(n: int, pairs: list[tuple[int, int]]) -> int:
    groups = DisjointSet.of(n)
    count = n
    for a, b in pairs:
        if groups.union(a, b):
            count -= 1
    return count
```

## Function: redundant_edge

The first edge that closes a cycle: in a network, a cable you could remove.

```algodown
def redundant_edge(n: int, pairs: list[tuple[int, int]]) -> tuple[int, int]:
    groups = DisjointSet.of(n)
    for a, b in pairs:
        if not groups.union(a, b):
            return (a, b)
    return (-1, -1)
```

## Main

```algodown
names = ["Ada", "Bo", "Cy", "Di", "Ed", "Flo"]
friends = DisjointSet.of(6)
friends.union(0, 1)
friends.union(2, 3)
friends.union(1, 3)
print("Ada and Di connected?", friends.connected(0, 3), " Ada and Ed?", friends.connected(0, 4))
print("friend groups:", count_groups(6, [(0, 1), (2, 3), (1, 3), (4, 5)]))
cables = [Edge(0, 1, 4), Edge(0, 2, 3), Edge(1, 2, 1), Edge(1, 3, 2), Edge(2, 3, 4), Edge(3, 4, 2),
          Edge(4, 5, 6), Edge(3, 5, 7)]
tree = kruskal(6, cables)
print("cheapest network:")
for e in tree:
    print(f"  {names[e.a]} - {names[e.b]}: {e.weight}")
print("total cost:", sum([e.weight for e in tree]))
print("redundant cable:", redundant_edge(5, [(0, 1), (1, 2), (2, 3), (1, 3), (3, 4)]))
```

## Output

Expected output

```text
Ada and Di connected? True  Ada and Ed? False
friend groups: 2
cheapest network:
  Bo - Cy: 1
  Bo - Di: 2
  Di - Ed: 2
  Ada - Cy: 3
  Ed - Flo: 6
total cost: 14
redundant cable: (1, 3)
```
