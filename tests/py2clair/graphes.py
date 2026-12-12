from collections import defaultdict, Counter, deque
import heapq

def bfs(graphe, depart):
    vus = {depart}
    file = deque([depart])
    ordre = []
    while file:
        n = file.popleft()
        ordre.append(n)
        for v in graphe[n]:
            if v not in vus:
                vus.add(v)
                file.append(v)
    return ordre

def dijkstra(graphe, source):
    dist = {source: 0}
    tas = [(0, source)]
    while tas:
        d, n = heapq.heappop(tas)
        if d > dist.get(n, 10 ** 9):
            continue
        for v, w in graphe[n]:
            nd = d + w
            if nd < dist.get(v, 10 ** 9):
                dist[v] = nd
                heapq.heappush(tas, (nd, v))
    return dist

g = {"a": ["b", "c"], "b": ["d"], "c": ["d", "e"], "d": [], "e": ["a"]}
print(bfs(g, "a"))
gp = {"a": [("b", 4), ("c", 1)], "b": [("d", 1)], "c": [("b", 2), ("d", 5)], "d": []}
print(dijkstra(gp, "a"))
mots = "a b a c b a d".split()
c = Counter(mots)
print(c["a"], c["z"], c.most_common(2))
groupes = defaultdict(list)
for m in mots:
    groupes[len(m)].append(m)
print(dict(groupes))
compte = defaultdict(int)
for m in mots:
    compte[m] += 1
print(sorted(compte.items()))
s = set()
for x in [3, 1, 3, 2, 1]:
    s.add(x)
print(s, len(s), 2 in s, sorted(s))
a = {1, 2, 3}
b = {2, 3, 4}
print(a | b, a & b, a - b)
pile = []
for ch in "(()())":
    if ch == "(":
        pile.append(ch)
    else:
        pile.pop()
print("équilibré" if not pile else "non")
