# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

import unittest

from layout import resolve


class Layout(unittest.TestCase):
    schema = [{"name": name, "id": f"{i + 1:032x}"} for i, name in enumerate("abc")]
    nodes = [dict(name="a", children=[1, 2]), dict(name="b"), dict(name="c")]
    matrices = [[float(i)] * 16 for i in range(3)]

    def original(self):
        return resolve(self.schema, self.nodes, [0, 1, 2], self.matrices, [(1, 2, 0, 0)])

    def test_reorder(self):
        self.assertEqual(self.original(), resolve(
            self.schema, self.nodes, [2, 1, 0], self.matrices[::-1], [(1, 0, 2, 2)]))

    def test_changes(self):
        signature = self.original()[-1]
        changed = [dict(name="a", children=[1]), dict(name="b", children=[2]), self.nodes[2]]
        self.assertNotEqual(signature, resolve(self.schema, changed, [0, 1, 2], self.matrices, [])[-1])
        self.assertNotEqual(signature, resolve(self.schema, self.nodes, [0, 1, 2], self.matrices[::-1], [])[-1])
        duplicate = [dict(row, id="1" * 32) for row in self.schema]
        with self.assertRaises(ValueError):
            resolve(duplicate, self.nodes, [0, 1, 2], self.matrices, [])
        with self.assertRaises(ValueError):
            resolve(self.schema[::-1], self.nodes, [0, 1, 2], self.matrices, [])


if __name__ == "__main__":
    unittest.main()
