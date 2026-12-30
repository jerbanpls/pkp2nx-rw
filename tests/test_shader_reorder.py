#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
"""The @reorder step of shader edits (tools/shaders/o2n_shb_reorder.py): the
new order computes the same, and keeps fewer values through the loops."""
import os
import re
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "shaders"))
import o2n_shb_reorder as order  # noqa: E402
from o2n_shb_edit import EditError, apply_edit  # noqa: E402

# in_attr0 to in_attr3 are the inputs, out_attr0 the result.
BODY = """\
temp_0 = in_attr0;
temp_1 = in_attr1;
temp_2 = temp_0 > temp_1;
temp_3 = 5.0;
temp_4 = 0.0;
if (temp_2)
{
    temp_4 = temp_0 * 3.0;
    temp_3 = temp_4 + in_attr2;
}
temp_5 = temp_1 + 7.0;
if (!temp_2)
{
    temp_3 = temp_5 - temp_4;
    fun1(temp_3, temp_5, temp_6);
    temp_3 = temp_6 + temp_3;
}
temp_7 = texelFetch(in_attr3);
temp_8 = temp_7 * temp_3;
temp_9 = (-(temp_0)) + 1.0;
temp_10 = temp_0 * 0.5;
temp_11 = temp_9 * temp_10;
temp_12 = 0.0;
temp_13 = temp_11 + 2.0;
if (temp_13 > 0.0)
{
    do
    {
        temp_12 = temp_12 + 1.0;
        temp_14 = temp_12 * temp_9 + temp_10;
        if (temp_11 > temp_14)
        {
            temp_14 = temp_14 + temp_1;
        }
        temp_1 = temp_14 * 0.25;
    }
    while (temp_12 < temp_0 * temp_0 + temp_9);
}
temp_15 = temp_8 + temp_5 * temp_1;
out_attr0 = temp_15 + temp_13 + temp_4;
"""


def shader(body, kind="precise float"):
    names = sorted(set(order.NAME.findall(body)), key=lambda name: int(name[5:]))
    return "".join(["void main()\n{\n"] + ["    %s %s;\n" % (kind, name) for name in names] +
                   ["    %s\n" % line for line in body.splitlines()] + ["}\n"])


def tree(glsl):
    lines = glsl.rstrip("\n").split("\n")
    start = lines.index("void main()") + 2
    while order.DECLARE.match(lines[start]):
        start += 1
    return order.parse(lines, start, 1)[0]


def run(nodes, names):
    """Does what the shader does. A value read before it is written is an error."""
    def value(text):
        return eval(re.sub(r"!(?=[(t])", " not ", text), {"texelFetch": lambda x: x * 9.0}, names)
    for node in nodes:
        if isinstance(node, order.If):
            run(node.then if value(node.test) else node.other, names)
        elif isinstance(node, order.Loop):
            run(node.body, names)
            while value(node.tail[len("while "):-1]):
                run(node.body, names)
        elif node.startswith("fun1("):
            one, two, result = node[len("fun1("):-2].split(", ")
            names[result] = value(one) * value(two)
        else:
            name, text = node[:-1].split(" = ", 1)
            names[name] = value(text)
    return names


def kept(glsl):
    """The values made above the loops and read in or below them, without
    those that are made again there."""
    nodes = tree(glsl)
    loop = order.first_loop(nodes)
    made = set().union(*(order.traffic(node)[1] for node in nodes[:loop]))
    read = set().union(*(order.traffic(node)[0] for node in nodes[loop:]))
    return {name for name in made & read if int(name[5:]) < order.IN_LOOPS}


class Reorder(unittest.TestCase):
    def test_same_result(self):
        old = shader(BODY)
        new = order.reorder(old)
        for case in range(256):
            inputs = {"in_attr%d" % n: (case >> 2 * n & 3) * 1.25 - 1.5 for n in range(4)}
            self.assertEqual(run(tree(old), dict(inputs))["out_attr0"],
                             run(tree(new), dict(inputs))["out_attr0"], inputs)

    def test_fewer_values_wait(self):
        old = shader(BODY)
        self.assertEqual((len(kept(old)), len(kept(order.reorder(old)))), (10, 5))

    def test_every_name_is_declared_once(self):
        new = order.reorder(shader(BODY))
        declared = re.findall(r"^    precise float (temp_\d+);$", new, re.M)
        self.assertEqual(len(declared), len(set(declared)))
        self.assertEqual(set(declared) | set(order.NAME.findall(BODY)),
                         set(order.NAME.findall(new)))

    def test_paths_of_one_test(self):
        nodes = tree(shader("if (temp_0)\n{\n    temp_1 = 2.0;\n}\ntemp_2 = temp_1;\n"
                            "if (!temp_0)\n{\n    temp_2 = 3.0;\n}\n"))
        order.join_paths(nodes)
        self.assertEqual(order.show(nodes, 0), [
            "if (temp_0)", "{", "    temp_1 = 2.0;", "    temp_2 = temp_1;", "}",
            "else", "{", "    temp_2 = temp_1;", "    temp_2 = 3.0;", "}"])

    def test_paths_that_change_their_test_stay(self):
        body = ("if (temp_0)\n{\n    temp_0 = false;\n}\n"
                "if (!temp_0)\n{\n    temp_2 = 3.0;\n}\n")
        nodes = tree(shader(body))
        order.join_paths(nodes)
        self.assertEqual("\n".join(order.show(nodes, 0)) + "\n", body)

    def test_what_nothing_reads_goes(self):
        nodes = tree(shader("temp_0 = in_attr0;\ntemp_1 = temp_0;\ntemp_1 = 2.0;\n"
                            "if (temp_0 > 0.0)\n{\n    temp_2 = temp_0;\n}\n"
                            "temp_3 = 0.0;\ntemp_4 = 1.0;\n"
                            "do\n{\n    out_attr1 = temp_3;\n    temp_3 = temp_1;\n"
                            "    temp_5 = temp_4;\n}\nwhile (temp_3 < 1.0);\n"
                            "fun1(1.0, temp_6);\n"))
        self.assertEqual(order.show(order.drop_unread(nodes, set())[0], 0), [
            "temp_1 = 2.0;", "temp_3 = 0.0;", "do", "{", "    out_attr1 = temp_3;",
            "    temp_3 = temp_1;", "}", "while (temp_3 < 1.0);"])

    def test_a_result_in_an_argument_is_a_write(self):
        self.assertEqual(order.traffic("fun1(temp_1 * 2.0, temp_2);"),
                         ({"temp_1", "temp_2"}, {"temp_2"}))

    def test_shaders_it_does_not_know(self):
        loop = "do\n{\n    temp_0 = 1.0;\n}\nwhile (temp_0 < 1.0);\n"
        for body in ("temp_0 = 1.0;\n",
                     "discard;\n" + loop,
                     "out_attr0 = 1.0;\n" + loop,
                     loop + "imageStore(temp_0);\n",
                     "temp_80000 = 1.0;\n" + loop,
                     "for (;;)\n{\n}\n" + loop):
            with self.assertRaises(order.ReorderError):
                order.reorder(shader(body))
        with self.assertRaises(order.ReorderError):
            order.reorder("void other()\n{\n}\n")


class Step(unittest.TestCase):
    def test_step(self):
        old = shader(BODY)
        self.assertEqual(apply_edit(old, "# why\n@reorder\n"), order.reorder(old))

    def test_after_the_other_steps(self):
        old = shader(BODY)
        self.assertEqual(
            apply_edit(old, "@replace temp_3 = 5.0;\nif (true)\n{\ntemp_3 = 6.0;\n}\n@reorder\n"),
            order.reorder(old.replace("temp_3 = 5.0;",
                                      "if (true)\n    {\n        temp_3 = 6.0;\n    }")))

    def test_does_not_fit(self):
        for text in ("@reorder\n", "@reorder\ntemp_0 = 1.0;\n", "@reorder now\n"):
            with self.assertRaises(EditError):
                apply_edit(shader("temp_0 = 1.0;\n"), text)


if __name__ == "__main__":
    unittest.main()
