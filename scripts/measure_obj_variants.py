"""Measure per-object bounding boxes and grounding stats for plant OBJs
whose plants are stored as separate `o` objects.
"""
import sys


def load(path):
    # OBJ vertex indices are global to the file; each `o` object owns
    # only its faces, which reference the shared vertex pool.
    objects = {}
    order = []
    vertices = []
    with open(path, "r", errors="ignore") as f:
        for line in f:
            if line.startswith("o "):
                name = line.split()[1]
                objects[name] = []
                order.append(name)
            elif line.startswith("v "):
                p = line.split()
                vertices.append((float(p[1]), float(p[2]), float(p[3])))
            elif line.startswith("f ") and order:
                idx = [int(t.split("/")[0]) for t in line.split()[1:]]
                fixed = [i - 1 if i > 0 else len(vertices) + i for i in idx]
                for k in range(1, len(fixed) - 1):
                    objects[order[-1]].append((fixed[0], fixed[k], fixed[k + 1]))
    return {name: (vertices, faces) for name, faces in objects.items()}


def component_quantile_shift(vertices, faces, frac=20):
    parent = list(range(len(faces)))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    owner = {}
    for fi, face in enumerate(faces):
        for v in face:
            if v in owner:
                a, b = find(owner[v]), find(fi)
                if a != b:
                    parent[b] = a
            else:
                owner[v] = fi

    ys = {}
    for fi, face in enumerate(faces):
        bucket = ys.setdefault(find(fi), [])
        for v in face:
            bucket.append(vertices[v][1])

    shifts = {}
    for root, bucket in ys.items():
        bucket.sort()
        shifts[root] = bucket[min(len(bucket) - 1, len(bucket) // frac)]
    return find, owner, shifts


def report(path):
    print(f"file: {path}")
    objects = load(path)
    for name, (pool, faces) in objects.items():
        used = sorted({v for face in faces for v in face})
        remap = {g: i for i, g in enumerate(used)}
        verts = [pool[g] for g in used]
        local_faces = [
            tuple(remap[v] for v in face) for face in faces
        ]
        all_ys = [v[1] for v in verts]
        xs = [v[0] for v in verts]
        zs = [v[2] for v in verts]
        find, owner, shifts = component_quantile_shift(verts, local_faces)
        ncomp = len(shifts)
        aligned = [v[1] - shifts[find(owner[i])] for i, v in enumerate(verts)]
        print(
            f"  {name}: verts={len(verts):5d} faces={len(faces):5d} "
            f"components={ncomp:2d} "
            f"bbox x[{min(xs):+.3f},{max(xs):+.3f}] "
            f"y[{min(all_ys):+.3f},{max(all_ys):+.3f}] "
            f"z[{min(zs):+.3f},{max(zs):+.3f}] "
            f"size=({max(xs)-min(xs):.3f} x {max(all_ys)-min(all_ys):.3f} "
            f"x {max(zs)-min(zs):.3f}) "
            f"aligned y[{min(aligned):+.3f},{max(aligned):+.3f}]"
        )


if __name__ == "__main__":
    for p in sys.argv[1:]:
        report(p)
