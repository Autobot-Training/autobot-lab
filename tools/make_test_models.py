#!/usr/bin/env python3
"""Makes the 3D models that ai/TESTPAD.md imports. Needs only Python.

    python3 tools/make_test_models.py FOLDER

The files take about 330 MB together. Delete the folder when you are done.
"""
import os
import struct
import sys
import zlib


def stl(path, triangles, size=1.0):
    """A bumpy square plate with exactly this many triangles."""
    side = int((triangles / 2) ** 0.5) + 1
    step = size / side

    def point(x, y):
        return struct.pack("<3f", x * step, y * step, size * 0.1 * ((x * 7 + y * 13) % 5) / 5)

    left = triangles
    with open(path, "wb") as out:
        out.write(b"Boron test model".ljust(80) + struct.pack("<I", triangles))
        for y in range(side):
            low, high = [point(x, y) for x in range(side + 1)], [point(x, y + 1) for x in range(side + 1)]
            row = []
            for x in range(side):
                for corners in (low[x] + low[x + 1] + high[x], low[x + 1] + high[x + 1] + high[x]):
                    if left:
                        row.append(b"\0" * 12 + corners + b"\0\0")
                        left -= 1
            out.write(b"".join(row))


def pieces(path, count):
    """Small boxes in rows, each a piece of its own."""
    faces = ((1, 3, 4, 2), (5, 6, 8, 7), (1, 2, 6, 5), (3, 7, 8, 4), (1, 5, 7, 3), (2, 4, 8, 6))
    with open(path, "w") as out:
        for i in range(count):
            x, y = i % 20, i // 20
            out.write("o Box_%d\n" % (i + 1))
            for c in range(8):
                out.write("v %g %g %g\n" % (x + 0.6 * (c & 1), 0.6 * (c >> 2), y + 0.6 * (c >> 1 & 1)))
            for face in faces:
                out.write("f %s\n" % " ".join(str(i * 8 + corner) for corner in face))


def picture(folder, side):
    """A plate with a picture of side x side pixels: red, green, blue and yellow quarters."""
    half = side // 2
    top = b"\0" + b"\xd0\x30\x30" * half + b"\x30\xb0\x40" * (side - half)
    bottom = b"\0" + b"\x30\x50\xd0" * half + b"\xe0\xc0\x30" * (side - half)
    pack = zlib.compressobj(1)
    data = b"".join(pack.compress(top if y < half else bottom) for y in range(side)) + pack.flush()

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    with open(os.path.join(folder, "large_picture.png"), "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)) + chunk(b"IDAT", data) + chunk(b"IEND", b""))
    with open(os.path.join(folder, "large_picture.mtl"), "w") as out:
        out.write("newmtl skin\nmap_Kd large_picture.png\n")
    with open(os.path.join(folder, "large_picture.obj"), "w") as out:
        out.write("mtllib large_picture.mtl\nv 0 0 0\nv 2 0 0\nv 2 2 0\nv 0 2 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl skin\nf 1/1 2/2 3/3 4/4\n")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    folder = sys.argv[1]
    os.makedirs(folder, exist_ok=True)

    def at(name):
        return os.path.join(folder, name)

    stl(at("good.stl"), 1200, 1000)               # 1 m in millimetres: no warning
    stl(at("tiny.stl"), 1200, 2)                  # 2 mm: warns about the size, not in metres
    stl(at("many_triangles.stl"), 1_200_000, 1000)  # warns
    stl(at("too_many_triangles.stl"), 5_000_001, 1000)  # refused
    pieces(at("many_pieces.obj"), 250)            # warns while the pieces stay separate
    picture(folder, 5000)                         # is shown smaller
    with open(at("too_large.glb"), "wb") as out:  # refused; empty inside, so most systems need no space for it
        out.write(b"glTF")
        out.truncate(501_000_000)
    print("Made the test models in " + os.path.abspath(folder))


if __name__ == "__main__":
    main()
