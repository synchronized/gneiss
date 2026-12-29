# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

"""将源皮肤、轨道和逆绑定矩阵统一映射到有稳定身份的父先子后顺序。"""

import hashlib
import math
import struct
import uuid


def resolve(schema, nodes, joints, inverse, influences):
    names = {nodes[j]["name"]: j for j in joints}
    ids = [uuid.UUID(row["id"]) for row in schema]
    order = [names[row["name"]] for row in schema]
    if (len(set(order)) != len(order) or len(names) != len(joints)
            or set(order) != set(joints) or len(set(ids)) != len(ids)
            or any(not key.int for key in ids)):
        raise ValueError("关节身份遗漏或重复")

    parents = {}
    for i, node in enumerate(nodes):
        for child in node.get("children", []):
            if child in parents:
                raise ValueError("节点有多个父节点")
            parents[child] = i

    compact = {node: i for i, node in enumerate(order)}
    remap = [compact[j] for j in joints]
    binding = dict(zip(joints, inverse, strict=True))
    signature = hashlib.sha256(b"Knight-layout-v1")
    hierarchy = []
    for i, node in enumerate(order):
        parent = compact.get(parents.get(node), -1)
        if parent >= i or (parent < 0 and i != 0):
            raise ValueError("关节父子顺序不兼容")
        hierarchy.append(parent)
        matrix = binding[node]
        if not all(map(math.isfinite, matrix)):
            raise ValueError("逆绑定矩阵无效")
        signature.update(ids[i].bytes + struct.pack("<i16f", parent, *matrix))

    weights = [tuple(remap[j] for j in row) for row in influences]
    return order, hierarchy, [binding[j] for j in order], weights, signature.hexdigest()
