---
project: shortest_paths
---

# Shortest paths in weighted graphs

Roads with lengths: each edge has a weight. Dijkstra's algorithm handles non-negative weights; Bellman-Ford
also handles negative ones and detects negative cycles; Floyd-Warshall finds every pair at once.

## Record: Edge

| field  | type |
|--------|------|
| source | str  |
| target | str  |
| weight | int  |

## Constants

- INFINITY: int = 1000000000

## Function: dijkstra

Settle the closest unsettled vertex, then try to improve its neighbours through it. With a plain list this
is `O(V²)`; a heap (see [heaps](15_heaps.md)) makes it `O(E log V)`. Returns the distances and, for each
vertex, the one before it on a shortest path.

```algodown
def dijkstra(vertices: list[str], edges: list[Edge], start: str) -> tuple[dict[str, int], dict[str, str]]:
    dist: dict[str, int] = {}
    previous: dict[str, str] = {}
    for v in vertices:
        dist[v] = INFINITY
    dist[start] = 0
    settled: set[str] = set()
    while len(settled) < len(vertices):
        best = ""
        for v in vertices:
            if v not in settled and (best == "" or dist[v] < dist[best]):
                best = v
        if dist[best] == INFINITY:
            break
        settled.add(best)
        for e in edges:
            if e.source == best and dist[best] + e.weight < dist[e.target]:
                dist[e.target] = dist[best] + e.weight
                previous[e.target] = best
    return dist, previous
```

## Function: path_to

Walk the `previous` links back from the goal.

```algodown
def path_to(previous: dict[str, str], start: str, goal: str) -> list[str]:
    path = [goal]
    v = goal
    while v != start:
        if v not in previous:
            return []
        v = previous[v]
        path.append(v)
    path.reverse()
    return path
```

## Function: bellman_ford

Relax every edge `V - 1` times; if a further round still improves something, there is a negative cycle.
`O(V·E)`.

```algodown
def bellman_ford(vertices: list[str], edges: list[Edge], start: str) -> dict[str, int]:
    dist: dict[str, int] = {}
    for v in vertices:
        dist[v] = INFINITY
    dist[start] = 0
    for _ in range(len(vertices) - 1):
        for e in edges:
            if dist[e.source] != INFINITY and dist[e.source] + e.weight < dist[e.target]:
                dist[e.target] = dist[e.source] + e.weight
    for e in edges:
        if dist[e.source] != INFINITY and dist[e.source] + e.weight < dist[e.target]:
            raise Error("negative cycle")
    return dist
```

## Function: floyd_warshall

All pairs: allow vertex `k` as a stop on the way, for `k` = 0, 1, 2, ... `O(V³)`.

```algodown
def floyd_warshall(n: int, edges: list[tuple[int, int, int]]) -> list[list[int]]:
    d = [[0 if i == j else INFINITY for j in range(n)] for i in range(n)]
    for a, b, w in edges:
        d[a][b] = w
    for k in range(n):
        for i in range(n):
            for j in range(n):
                if d[i][k] + d[k][j] < d[i][j]:
                    d[i][j] = d[i][k] + d[k][j]
    return d
```

## Function: show

```algodown
def show(value: int) -> str:
    text = "inf" if value >= INFINITY else str(value)
    return " " * (5 - len(text)) + text
```

## Main

```algodown
towns = ["Amber", "Birch", "Cedar", "Dune", "Elm"]
roads = [
    Edge("Amber", "Birch", 4), Edge("Amber", "Cedar", 2), Edge("Cedar", "Birch", 1),
    Edge("Birch", "Dune", 5), Edge("Cedar", "Dune", 8), Edge("Cedar", "Elm", 10),
    Edge("Dune", "Elm", 2),
]
dist, previous = dijkstra(towns, roads, "Amber")
for town in towns:
    print(f"Amber -> {town}: {dist[town]} via", path_to(previous, "Amber", town))
with_refund = roads + [Edge("Elm", "Birch", -9)]
try:
    print(bellman_ford(towns, with_refund, "Amber"))
except Error as e:
    print("Bellman-Ford:", e.message)
discount = roads + [Edge("Birch", "Elm", -4)]
print("Bellman-Ford with a negative road Birch -> Elm:", bellman_ford(towns, discount, "Amber"))
table = floyd_warshall(4, [(0, 1, 5), (0, 3, 10), (1, 2, 3), (2, 3, 1)])
print("all pairs:")
for row in table:
    print("".join([show(v) for v in row]))
```

## Output

Expected output

```text
Amber -> Amber: 0 via ['Amber']
Amber -> Birch: 3 via ['Amber', 'Cedar', 'Birch']
Amber -> Cedar: 2 via ['Amber', 'Cedar']
Amber -> Dune: 8 via ['Amber', 'Cedar', 'Birch', 'Dune']
Amber -> Elm: 10 via ['Amber', 'Cedar', 'Birch', 'Dune', 'Elm']
Bellman-Ford: negative cycle
Bellman-Ford with a negative road Birch -> Elm: {'Amber': 0, 'Birch': 3, 'Cedar': 2, 'Dune': 8, 'Elm': -1}
all pairs:
    0    5    8    9
  inf    0    3    4
  inf  inf    0    1
  inf  inf  inf    0
```
