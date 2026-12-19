#!/usr/bin/env python3
"""bin/data/shaders/lqhq/*.png from scripts/lqhq/*.dat: the LQ2x, LQ3x, HQ2x and HQ3x filters' rules
as tables for lqhq.slang (bin/data/shaders/lqhq/README.md: the layout, the rules' author).

The .dat files are C: a switch over the 256 cases. Each is compiled with macros that note which
neighbours it blends, and run for every case. Needs a C++ compiler, numpy and Pillow.
"""
import os
import subprocess
import tempfile

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "bin", "data", "shaders", "lqhq")

PROGRAM = r'''
#include <stdio.h>
struct V { int w[9]; };
static V mix(int n, const int *i, const int *p)
{
    V v = {};
    int s = 0;
    for (int k = 0; k < n; k++) s += i[k];
    for (int k = 0; k < n; k++) v.w[p[k]] += i[k] * 16 / s;
    return v;
}
#define P(a, b) o[b][a]
#define MUR (beside & 1)
#define MDR (beside & 2)
#define MDL (beside & 4)
#define MUL (beside & 8)
#define I1(p0) ([] { int i[] = {16}, p[] = {p0}; return mix(1, i, p); }())
#define I2(i0, i1, p0, p1) ([] { int i[] = {i0, i1}, p[] = {p0, p1}; return mix(2, i, p); }())
#define I3(i0, i1, i2, p0, p1, p2) ([] { int i[] = {i0, i1, i2}, p[] = {p0, p1, p2}; return mix(3, i, p); }())
int main()
{
    for (int beside = 0; beside < 16; beside++)
        for (int around = 0; around < 256; around++) {
            V o[3][3] = {};
            switch (around) {
#include RULES
            }
            for (int y = 0; y < N; y++)
                for (int x = 0; x < N; x++)
                    for (int k = 0; k < 9; k++)
                        printf("%d ", o[y][x].w[k]);
        }
}
'''


def weights(name, n, tmp):
    src, exe = os.path.join(tmp, name + ".cpp"), os.path.join(tmp, name)
    with open(src, "w") as f:
        f.write(PROGRAM)
    rules = os.path.join(HERE, "lqhq", name + ".dat")
    subprocess.run(["c++", "-std=c++17", "-w", f"-DN={n}", f'-DRULES="{rules}"', src, "-o", exe], check=True)
    out = subprocess.run([exe], check=True, capture_output=True, text=True).stdout
    t = np.array(out.split(), int).reshape(16, 256, n, n, 9)
    assert (t.sum(-1) == 16).all(), name
    return t


def table(t, n):
    img = np.zeros((16 * n, 256 * n, 3), np.uint8)
    for beside, around, y, x in np.ndindex(t.shape[:4]):
        w = t[beside, around, y, x]
        order = [int(k) for k in np.argsort(-w, kind="stable") if w[k]]
        assert len(order) <= 3
        share = [int(w[k]) for k in order] + [0] * (3 - len(order))
        order += [4] * (3 - len(order))
        img[beside * n + y, around * n + x] = (order[0] + 9 * order[1], order[2] + 9 * share[1], share[2])
    return img


with tempfile.TemporaryDirectory() as tmp:
    for name, n in (("lq2x", 2), ("lq3x", 3), ("hq2x", 2), ("hq3x", 3)):
        Image.fromarray(table(weights(name, n, tmp), n)).save(os.path.join(OUT, name + ".png"), optimize=True)
