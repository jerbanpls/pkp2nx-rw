#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""o2n_turn of the lighting shaders' edits (custom_shaders/*.edit) against the
two rotations by angles that it stands for."""
import glob
import math
import os
import random
import re
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FUNCTION = re.compile(r"void o2n_turn\(.*?\n\{\n(.*?)\n\}\n", re.S)


def functions():
    out = []
    for path in glob.glob(os.path.join(ROOT, "games", "pokopia", "custom_shaders", "*.edit")):
        with open(path) as stream:
            out += FUNCTION.findall(stream.read())
    return out


def ours(body, view, axis):
    """Runs the function's lines."""
    names = dict(zip(("x", "y", "z", "lx", "ly", "lz"), view + axis), sqrt=math.sqrt, max=max,
                 fma=lambda a, b, c: a * b + c, inversesqrt=lambda a: 1.0 / math.sqrt(a))
    for line in body.split("\n"):
        name, value = line.removeprefix("precise float ").rstrip(";").split(" = ")
        if choice := re.fullmatch(r"(.*) \? (.*) : (.*)", value):
            value = "(%s) if %s else (%s)" % (choice[2], choice[1], choice[3])
        names[name] = eval(value, names)
    return [names[n] for n in ("rx", "ry", "rz")]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def rotated(vector, axis, angle):
    """By an angle about an axis, which may be of any length."""
    part = (1.0 - math.cos(angle)) * sum(map(lambda a, b: a * b, axis, vector))
    return [v * math.cos(angle) + side * math.sin(angle) + a * part
            for v, side, a in zip(vector, cross(axis, vector), axis)]


def by_angles(view, axis):
    x, y, z = view
    up = [-x * y, x * x + z * z, -z * y]
    first = rotated([-a for a in axis], cross(up, axis), math.asin(y))
    return rotated(first, up, math.atan2(-x, -z) if x or z else 0.0)


def direction(rand):
    while True:
        one = [rand.uniform(-1, 1) for _ in range(3)]
        size = math.sqrt(sum(a * a for a in one))
        if 0.1 < size <= 1.0:
            return [a / size for a in one]


class Turn(unittest.TestCase):
    def test_the_three_are_one(self):
        self.assertEqual(len(functions()), 3)
        self.assertEqual(len(set(functions())), 1)

    def test_same_as_by_angles(self):
        rand = random.Random(1)
        views = [direction(rand) for _ in range(500)]
        views += [[0.0, 1.0, 0.0], [0.0, -1.0, 0.0], [1.0, 0.0, 0.0], [0.0, 0.0, 1.0],
                  [0.0, 0.0, -1.0]]
        for view in views:
            axis = direction(rand)
            for one, two in zip(ours(functions()[0], view, axis), by_angles(view, axis)):
                self.assertAlmostEqual(one, two, 7, (view, axis))


if __name__ == "__main__":
    unittest.main()
