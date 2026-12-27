#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
import_castle_v1.py — one-off migration from the legacy representation
(40x36 ASCII grid + hard-coded placements in src/level.c) to the structured,
metre-based level format used by the v2 world (resources/levels/*.json).

The legacy inputs are snapshotted under tools/legacy/ so this migration stays
reproducible. The generated JSON then becomes the single source of truth and is
edited directly; this script is NOT part of the runtime or the normal build.

What the migration adds on top of a straight conversion:
  * taller, per-room ceilings (great hall 7.4 m, chapel 6.2 m, ...)
  * real 3D staircase from the gate up to the Obsidian Shrine (+2.8 m plateau)
  * dynamic doors as separate locked/animatable entities
  * deco timber ceiling beams, all world geometry in metres
  * data-driven lights / props / pickups / enemies / zones / landmarks

Usage:  python tools/import_castle_v1.py
"""
from __future__ import annotations

import json
import math
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LEGACY = ROOT / "tools" / "legacy"
OUT = ROOT / "resources" / "levels" / "obsidian_keep.json"

CELL = 2.2
PLATEAU = 2.8
WALL_TOP = 9.8
SHRINE_CEIL = PLATEAU + 6.4
FLOOR_T = 0.35
STAIR_STEPS = 12
Z_STAIR_TOP = 8 * CELL       # 17.6 — shrine plateau edge
Z_STAIR_BOT = 11 * CELL      # 24.2 — bottom of the flight


def f(x: float, nd: int = 3) -> float:
    v = round(float(x), nd)
    return 0.0 if v == 0 else v


def r3(x: float):
    return [f(x[0]), f(x[1]), f(x[2])]


def rgb(r: int, g: int, b: int):
    return [f(r / 255.0, 4), f(g / 255.0, 4), f(b / 255.0, 4)]


rows = (LEGACY / "castle_v1.map").read_text(encoding="utf-8").splitlines()
assert len(rows) == 36 and all(len(r) == 40 for r in rows), "legacy map must be 40x36"


def strip_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//[^\n]*", "", src)
    return src


level_src = strip_comments((LEGACY / "level_v1.c").read_text(encoding="utf-8"))


def body(start_marker: str, end_marker: str) -> str:
    i = level_src.index(start_marker)
    j = level_src.index(end_marker, i)
    return level_src[i:j]


geom = body("static void BuildLevelGeometry(void)", "static void SpawnAllEntities(void)")
spawn = body("static void SpawnAllEntities(void)", "void Level_OnPropDestroyed")

# ---------------------------------------------------------------------------
# palette (same values as the legacy level.c named colours)
# ---------------------------------------------------------------------------
LIGHT_COL = {
    "warm": (255, 182, 122),
    "warmHall": (255, 186, 130),
    "warmCursed": (255, 142, 104),
    "coolGlass": (132, 162, 255),
}
PROP_TINT = {
    "stoneTint": (206, 200, 194),
    "darkStoneTint": (168, 162, 190),
    "woodTint": (228, 214, 196),
    "pewTint": (214, 196, 172),
}


def parse_tint(token: str):
    token = token.strip()
    if token in PROP_TINT:
        return rgb(*PROP_TINT[token])
    m = re.match(r"\(Color\)\s*\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)", token)
    if m:
        return rgb(int(m.group(1)), int(m.group(2)), int(m.group(3)))
    raise ValueError("unknown tint " + token)


def num(tok: str) -> float:
    return float(tok.strip().rstrip("fF"))


# ---------------------------------------------------------------------------
# 1. shared grid → geometry helpers
# ---------------------------------------------------------------------------
FLOOR_CHARS = {".", ",", "_", "w", ";", ":", "r", "="}
WALL_CHARS = set("#HBCKWS")
DOOR_CHARS = {"D", "X"}
FLOOR_MAT = {
    ".": "floor_cobble", ",": "floor_flag", "_": "floor_wood", "w": "floor_wood_dark",
    ";": "floor_tile", ":": "floor_crypt", "r": "floor_carpet", "=": "floor_step",
}
WALL_MAT = {
    "#": "wall_stone", "H": "wall_stone_rough", "B": "wall_brick", "C": "wall_dark",
    "K": "wall_cursed", "W": "wall_window", "S": "wall_secret",
}


def cell_rect(x0, y0, x1, y1):
    """cell-aligned rectangle (exclusive x1/y1) → world min/max x/z"""
    return x0 * CELL, y0 * CELL, x1 * CELL, y1 * CELL


def greedy_rects(cells):
    """Cover a set of grid cells with few maximal rectangles."""
    remaining = set(cells)
    out = []
    ys = sorted({c[1] for c in remaining})
    xs = sorted({c[0] for c in remaining})
    for y in ys:
        for x in xs:
            if (x, y) not in remaining:
                continue
            x1 = x
            while (x1 + 1, y) in remaining:
                x1 += 1
            y1 = y
            while all((xx, y1 + 1) in remaining for xx in range(x, x1 + 1)):
                y1 += 1
            out.append((x, y, x1 + 1, y1 + 1))
            for yy in range(y, y1 + 1):
                for xx in range(x, x1 + 1):
                    remaining.discard((xx, yy))
    return out


def rects_by_key(mask):
    groups = {}
    for pos, key in mask.items():
        groups.setdefault(key, set()).add(pos)
    out = []
    for key in sorted(groups, key=repr):
        for rect in greedy_rects(groups[key]):
            out.append((key, rect))
    return out


def cell_char(cx, cy):
    if 0 <= cx < 40 and 0 <= cy < 36:
        return rows[cy][cx]
    return "#"


def ceiling_spec(cx, cy):
    """(height, ceiling material) for a normal roofed floor cell."""
    if 31 <= cx <= 37 and 13 <= cy <= 23:
        return 6.2, "ceil_stone"
    if 3 <= cx <= 9 and 14 <= cy <= 22:
        return 4.6, "ceil_wood"
    if 16 <= cx <= 23 and 29 <= cy <= 34:
        return 4.6, "ceil_wood"
    if 19 <= cx <= 20 and 25 <= cy <= 28:
        return 4.0, "ceil_stone"
    return 7.4, "ceil_stone"


def is_custom_floor(cx, cy):
    ch = rows[cy][cx]
    if ch == "=":           # staircase — generated as a parametric stairs brush
        return True
    if ch == ":":           # raised shrine plateau — one solid block at +2.8 m
        return True
    return ch not in FLOOR_CHARS


# ---------------------------------------------------------------------------
# 2. materials (PBR-lite parameters consumed by world.fs / prop.fs)
# ---------------------------------------------------------------------------
def mat(texture, uv=2.2, rough=0.82, metal=0.0, normal=0.8, emissive=0.0,
        tint=(1, 1, 1), fit=False):
    d = {
        "texture": texture, "uvMeters": uv, "roughness": rough, "metalness": metal,
        "normalStrength": normal, "emissive": emissive,
        "tint": [f(tint[0]), f(tint[1]), f(tint[2])],
    }
    if fit:
        d["uvFit"] = True
    return d


MATERIALS = {
    "floor_cobble":     mat("floor_cobble", 2.2, 0.86, 0.0, 0.8),
    "floor_flag":       mat("floor_flag", 2.4, 0.80, 0.0, 0.75),
    "floor_wood":       mat("floor_wood", 2.2, 0.70, 0.0, 0.65),
    "floor_wood_dark":  mat("floor_wood_dark", 2.0, 0.70, 0.0, 0.65),
    "floor_tile":       mat("floor_tile", 2.2, 0.64, 0.0, 0.65),
    "floor_crypt":      mat("floor_crypt", 2.4, 0.80, 0.0, 0.75),
    "floor_carpet":     mat("floor_carpet", 1.8, 0.96, 0.0, 0.22),
    "floor_step":       mat("floor_step", 2.0, 0.78, 0.0, 0.8),
    "ceil_stone":       mat("ceil_stone", 2.6, 0.92, 0.0, 0.55),
    "ceil_wood":        mat("ceil_wood", 2.4, 0.82, 0.0, 0.5),
    "wall_stone":       mat("wall_stone", 2.2, 0.86, 0.0, 0.85),
    "wall_stone_rough": mat("wall_stone_rough", 2.5, 0.90, 0.0, 0.9),
    "wall_brick":       mat("wall_brick", 2.2, 0.84, 0.0, 0.8),
    "wall_dark":        mat("wall_dark", 2.2, 0.80, 0.0, 0.75),
    "wall_cursed":      mat("wall_cursed", 2.2, 0.76, 0.0, 0.85),
    "wall_secret":      mat("wall_secret", 2.2, 0.84, 0.0, 0.8),
    "wall_window":      mat("wall_window", 1.0, 0.32, 0.0, 0.0, emissive=1.15,
                            tint=(0.55, 0.67, 1.0), fit=True),
    "door_wood":        mat("door_wood", 1.0, 0.62, 0.0, 0.75, tint=(0.90, 0.86, 0.80), fit=True),
    "door_gate":        mat("door_gate", 1.0, 0.52, 0.25, 0.8, tint=(0.86, 0.86, 0.92), fit=True),
    "crate":            mat("crate", 1.05, 0.78, 0.0, 0.7),
    "barrel":           mat("barrel", 1.0, 0.46, 0.38, 0.45),
    "beam_wood":        mat("floor_wood_dark", 1.5, 0.80, 0.0, 0.6, tint=(0.46, 0.36, 0.28)),
    "brazier_stone":    mat("floor_step", 2.0, 0.80, 0.0, 0.8, emissive=0.10, tint=(1.25, 1.08, 0.92)),
}

# ---------------------------------------------------------------------------
# 3. brushes: floors, ceilings, walls, lintels, thresholds, stairs, beams
# ---------------------------------------------------------------------------
brushes = []


def add_box(role, mn, mx, material, group, collide=True):
    brushes.append({
        "role": role, "type": "box", "min": r3(mn), "max": r3(mx),
        "material": material, "group": group, "collide": bool(collide),
    })


# --- flat floors (everything except '=' stairs and ':' shrine plateau)
flat_floor_mask = {}
for cy in range(36):
    for cx in range(40):
        ch = rows[cy][cx]
        if ch in FLOOR_CHARS and not is_custom_floor(cx, cy):
            flat_floor_mask[(cx, cy)] = FLOOR_MAT[ch]

for material, (x0, y0, x1, y1) in rects_by_key(flat_floor_mask):
    wx0, wz0, wx1, wz1 = cell_rect(x0, y0, x1, y1)
    add_box("floor", (wx0, -FLOOR_T, wz0), (wx1, 0.0, wz1), material, "floors")

# --- ceilings for those same cells (each room can have its own height)
ceil_mask = {}
for cy in range(36):
    for cx in range(40):
        ch = rows[cy][cx]
        if ch in FLOOR_CHARS and not is_custom_floor(cx, cy):
            ceil_mask[(cx, cy)] = ceiling_spec(cx, cy)
for (height, material), (x0, y0, x1, y1) in rects_by_key(ceil_mask):
    wx0, wz0, wx1, wz1 = cell_rect(x0, y0, x1, y1)
    add_box("ceiling", (wx0, height, wz0), (wx1, height + FLOOR_T, wz1), material,
            "ceilings_%gm" % height)

# --- raised shrine plateau (solid block from 0 to +2.8 m; top is walkable)
SHRINE = (15 * CELL, 1 * CELL, 25 * CELL, 8 * CELL)   # x0,z0,x1,z1  (33.0 .. 55.0, 2.2 .. 17.6)
add_box("floor", (SHRINE[0], 0.0, SHRINE[1]), (SHRINE[2], PLATEAU, SHRINE[3]), "floor_crypt",
        "shrine_plateau")
add_box("ceiling", (SHRINE[0], SHRINE_CEIL, SHRINE[1]), (SHRINE[2], SHRINE_CEIL + FLOOR_T, SHRINE[3]),
        "ceil_stone", "shrine_ceiling")

# --- great hall: a low two-material dais (stone step + raised carpet) gives the
#     flat old hall a real 3D centrepiece; 0.22 m < step height so everyone can walk on it
add_box("floor", (38.5, 0.0, 34.1), (49.5, 0.22, 45.1), "floor_flag", "hall_dais")
add_box("floor", (39.5, 0.22, 35.1), (48.5, 0.235, 44.1), "floor_carpet", "hall_dais")

# --- parametric staircase: x 41.8..46.2, z 17.6..24.2, rises northwards 0 → 2.8 m
brushes.append({
    "role": "floor", "type": "stairs", "min": r3((19 * CELL, 0.0, Z_STAIR_TOP)),
    "max": r3((21 * CELL, PLATEAU, Z_STAIR_BOT)), "material": "floor_step",
    "steps": STAIR_STEPS, "highSide": "north", "group": "shrine_stairs", "collide": True,
})
# stair shaft ceiling (between shrine ceiling and hall, above the gate)
add_box("ceiling", (19 * CELL, SHRINE_CEIL, Z_STAIR_TOP), (21 * CELL, SHRINE_CEIL + FLOOR_T, 12 * CELL),
        "ceil_stone", "stair_shaft_ceiling")

# --- wall boxes: greedy merge per material, skipping door leaves and windows
wall_mask = {}
window_cells = []
for cy in range(36):
    for cx in range(40):
        ch = rows[cy][cx]
        if ch in DOOR_CHARS:
            continue
        if ch == "W":
            window_cells.append((cx, cy))
        elif ch in WALL_MAT:
            wall_mask[(cx, cy)] = WALL_MAT[ch]

for material, (x0, y0, x1, y1) in rects_by_key(wall_mask):
    wx0, wz0, wx1, wz1 = cell_rect(x0, y0, x1, y1)
    add_box("solid", (wx0, 0.0, wz0), (wx1, WALL_TOP, wz1), material, "walls")

# Stained-glass windows: each cell is an individual tall emissive slab that fits the
# texture exactly; it stops at the chapel ceiling (6.2 m) and the ceiling hides the top.
for (cx, cy) in window_cells:
    wx0, wz0, wx1, wz1 = cell_rect(cx, cy, cx + 1, cy + 1)
    add_box("solid", (wx0, 0.0, wz0), (wx1, 6.2, wz1), "wall_window", "chapel_windows")

# --- lintels above the doors (old full-cell door blocks are replaced by thin dynamic doors)
add_box("solid", (19 * CELL, 4.2, 24 * CELL), (21 * CELL, WALL_TOP, 25 * CELL), "wall_stone",
        "lintel_front_door")
add_box("solid", (10 * CELL, 4.2, 17 * CELL), (11 * CELL, WALL_TOP, 19 * CELL), "wall_brick",
        "lintel_armory_door")
add_box("solid", (30 * CELL, 4.2, 17 * CELL), (31 * CELL, WALL_TOP, 19 * CELL), "wall_stone_rough",
        "lintel_chapel_door")
add_box("solid", (19 * CELL, 4.4, 11 * CELL), (21 * CELL, WALL_TOP, 12 * CELL), "wall_dark",
        "lintel_gate")

# --- walkable threshold floors where the old chunky door blocks used to be
add_box("floor", (19 * CELL, -FLOOR_T, 24 * CELL), (21 * CELL, 0.0, 25 * CELL), "floor_flag", "threshold_front")
add_box("floor", (10 * CELL, -FLOOR_T, 17 * CELL), (11 * CELL, 0.0, 19 * CELL), "floor_flag", "threshold_armory")
add_box("floor", (30 * CELL, -FLOOR_T, 17 * CELL), (31 * CELL, 0.0, 19 * CELL), "floor_flag", "threshold_chapel")
add_box("floor", (19 * CELL, -FLOOR_T, 11 * CELL), (21 * CELL, 0.0, 12 * CELL), "floor_flag", "threshold_gate")

# --- deco timber ceiling beams (trim: rendered, no collision, no raycast)
def beam(mn, mx, group):
    add_box("trim", mn, mx, "beam_wood", group, collide=False)


for zc in (30.8, 35.2, 39.6, 44.0, 48.4):
    beam((13 * CELL, 6.95, zc - 0.22), (27 * CELL, 7.4, zc + 0.22), "hall_beams")
for xc in (35.2, 52.8):
    beam((xc - 0.20, 6.6, 12 * CELL), (xc + 0.20, 6.96, 24 * CELL), "hall_beams")
for zc in (33.0, 39.0, 45.0, 51.0):
    beam((31 * CELL, 5.76, zc - 0.18), (38 * CELL, 6.2, zc + 0.18), "chapel_beams")
for zc in (33.0, 37.4, 41.8, 46.2):
    beam((3 * CELL, 4.2, zc - 0.16), (10 * CELL, 4.6, zc + 0.16), "armory_beams")
for zc in (65.2, 69.6, 74.0):
    beam((16 * CELL, 4.2, zc - 0.16), (24 * CELL, 4.6, zc + 0.16), "antechamber_beams")

# ---------------------------------------------------------------------------
# 4. doors (thin, animated, interactive entities — no longer grid cells)
# ---------------------------------------------------------------------------
doors = [
    {"id": "front_door", "label": "前庭木门", "kind": "wood",
     "min": r3((19 * CELL, 0.0, 25 * CELL)), "max": r3((21 * CELL, 4.2, 25 * CELL + 0.26)),
     "material": "door_wood", "swing": 1.0, "navCells": [[19, 24], [20, 24]]},
    {"id": "armory_door", "label": "军械库木门", "kind": "wood",
     "min": r3((11 * CELL, 0.0, 17 * CELL)), "max": r3((11 * CELL + 0.26, 4.2, 19 * CELL)),
     "material": "door_wood", "swing": 1.0, "navCells": [[10, 17], [10, 18]]},
    {"id": "chapel_door", "label": "礼拜堂木门", "kind": "wood",
     "min": r3((30 * CELL - 0.26, 0.0, 17 * CELL)), "max": r3((30 * CELL, 4.2, 19 * CELL)),
     "material": "door_wood", "swing": -1.0, "navCells": [[30, 17], [30, 18]]},
    {"id": "gate", "label": "圣所铁闸", "kind": "gate",
     "min": r3((19 * CELL, 0.0, 12 * CELL)), "max": r3((21 * CELL, 4.4, 12 * CELL + 0.28)),
     "material": "door_gate", "rise": 4.0, "navCells": [[19, 11], [20, 11]]},
]

# ---------------------------------------------------------------------------
# 5. lights / props / pickups / enemies parsed from the legacy placements
# ---------------------------------------------------------------------------


def lift_for_z(z_world: float) -> float:
    """Height added to legacy y values because the shrine now sits at +2.8 m."""
    if z_world <= Z_STAIR_TOP + 1e-4:       # shrine/shoulder area
        return PLATEAU
    return 0.0


def stair_height(z_world: float) -> float:
    if Z_STAIR_TOP <= z_world <= Z_STAIR_BOT:
        t = (Z_STAIR_BOT - z_world) / (Z_STAIR_BOT - Z_STAIR_TOP)
        return PLATEAU * t
    return 0.0


lights = []
props = []

# --- walls sconces ---------------------------------------------------------
for m in re.finditer(r"AddTorchOnWall\(([^)]*)\);", geom):
    a = [s.strip() for s in m.group(1).split(",")]
    fcx, fcz = int(a[0]), int(a[1])
    side = a[2]
    y, scale, intensity, radius = map(num, a[3:7])
    col = LIGHT_COL[a[7]]
    cx, cz = fcx + 0.5, fcz + 0.5
    if side == "SIDE_N":
        cz = fcz + 0.07
    elif side == "SIDE_S":
        cz = fcz + 0.93
    elif side == "SIDE_W":
        cx = fcx + 0.07
    else:
        cx = fcx + 0.93
    x, z = cx * CELL, cz * CELL
    if 17.6 <= z <= 24.2:                    # hanging on the stairwell walls
        y += stair_height(z)
    else:
        y += lift_for_z(z)
    lights.append({
        "style": "sconce", "pos": r3((x, y, z)), "color": rgb(*col),
        "radius": f(radius), "intensity": f(intensity), "scale": f(scale), "flicker": 0.14,
    })

# --- braziers (light + carved stone base prop) ------------------------------
for m in re.finditer(r"AddBrazier\(([^)]*)\);", geom):
    a = [s.strip() for s in m.group(1).split(",")]
    cx, cz = num(a[0]), num(a[1])
    scale, intensity, radius = map(num, a[2:5])
    col = LIGHT_COL[a[5]]
    x, z = cx * CELL, cz * CELL
    base_y = lift_for_z(z) + 0.05
    lights.append({
        "style": "brazier", "pos": r3((x, base_y, z)), "color": rgb(*col),
        "radius": f(radius), "intensity": f(intensity), "scale": f(scale), "flicker": 0.18,
    })
    props.append({
        "type": "brazier_base", "pos": r3((x, base_y - 0.05, z)),
        "size": r3((0.84 * scale, 1.12 * scale, 0.84 * scale)),
    })
    props.append({
        "type": "brazier_bowl", "pos": r3((x, base_y - 0.05 + 0.78 * scale, z)),
        "size": r3((1.08 * scale, 0.34 * scale, 1.08 * scale)),
    })

# --- extra fill lights (stained-glass moonlight, portal glow) ---------------
for m in re.finditer(r"AddExtraLight\(([^;]*)\);", geom):
    raw = m.group(1)
    mm = re.match(r"\s*([\d.]+)f?\s*,\s*([\d.]+)f?\s*,\s*([\d.]+)f?\s*,\s*(.+)$", raw)
    assert mm, raw
    cx, cz, y = num(mm.group(1)), num(mm.group(2)), num(mm.group(3))
    rest = mm.group(4)
    cm = re.match(r"(coolGlass|warm\w*)\s*,\s*([\d.]+)f?\s*,\s*([\d.]+)f?\s*$", rest)
    if cm:
        col = LIGHT_COL[cm.group(1)]
        radius, intensity = num(cm.group(2)), num(cm.group(3))
    else:
        cc = re.match(r"\(Color\)\s*\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)[^}]*\}\s*,\s*([\d.]+)f?\s*,\s*([\d.]+)f?\s*$", rest)
        assert cc, rest
        col = (int(cc.group(1)), int(cc.group(2)), int(cc.group(3)))
        radius, intensity = num(cc.group(4)), num(cc.group(5))
    x, z = cx * CELL, cz * CELL
    lights.append({
        "style": "fill", "pos": r3((x, y + lift_for_z(z), z)), "color": rgb(*col),
        "radius": f(radius), "intensity": f(intensity), "flicker": 0.0,
    })

# --- props: level instances only reference an archetype in defs/props.json ---------
def prop_y(y: float, z_world: float) -> float:
    return y + lift_for_z(z_world)


for m in re.finditer(r"\b(AddPillar|AddCrate|AddBarrel|AddBench|AddProp)\(([^)]*)\);", geom):
    fn, raw = m.group(1), m.group(2)
    a = [s.strip() for s in raw.split(",")]
    if fn == "AddPillar":
        cx, cz = num(a[0]), num(a[1])
        x, z = cx * CELL, cz * CELL
        props.append({"type": "pillar_hall" if z > 20 else "pillar_shrine", "pos": r3((x, prop_y(0.0, z), z))})
    elif fn == "AddCrate":
        cx, cz, y, size = num(a[0]), num(a[1]), num(a[2]), num(a[3])
        x, z = cx * CELL, cz * CELL
        props.append({"type": "crate", "pos": r3((x, prop_y(y, z), z)), "size": r3((size, size, size))})
    elif fn == "AddBarrel":
        cx, cz, d, h = num(a[0]), num(a[1]), num(a[2]), num(a[3])
        x, z = cx * CELL, cz * CELL
        props.append({"type": "barrel", "pos": r3((x, prop_y(0.0, z), z)), "size": r3((d, h, d))})
    elif fn == "AddBench":
        cx, cz, sx, sy, sz = map(num, a[:5])
        x, z = cx * CELL, cz * CELL
        props.append({"type": "bench", "pos": r3((x, prop_y(0.0, z), z)), "size": r3((sx, sy, sz))})
    elif fn == "AddProp":
        cx, cz, y, sx, sy, sz = map(num, a[:6])
        x, z = cx * CELL, cz * CELL
        if abs(sx - 1.0) < 1e-4 and abs(sy - 0.9) < 1e-4:
            typ = "plinth_small"
        elif abs(sx - 3.0) < 1e-4:
            typ = "altar_chapel"
        elif abs(sx - 2.2) < 1e-4:
            typ = "gunsmith_bench"
        else:
            raise ValueError("unmapped AddProp fixture: " + raw)
        props.append({"type": typ, "pos": r3((x, prop_y(y, z), z)), "size": r3((sx, sy, sz))})

# --- pickups ---------------------------------------------------------------
PICKUP_MAP = {
    "PICKUP_HEALTH_S": "health_s", "PICKUP_HEALTH_L": "health_l", "PICKUP_ARMOR": "armor",
    "PICKUP_AMMO_BULLETS": "ammo_bullets", "PICKUP_AMMO_SHELLS": "ammo_shells",
    "PICKUP_AMMO_SMG": "ammo_smg", "PICKUP_WEAPON_SHOTGUN": "weapon_shotgun",
    "PICKUP_WEAPON_SMG": "weapon_smg", "PICKUP_SIGIL": "sigil",
}
pickups = []
for m in re.finditer(r"Pickup_Spawn\(([^)]*)\);", spawn):
    a = [s.strip() for s in m.group(1).split(",")]
    kind = PICKUP_MAP[a[0]]
    cx, cz, base_y = num(a[1]), num(a[2]), num(a[3])
    x, z = cx * CELL, cz * CELL
    pickups.append({"kind": kind, "pos": r3((x, prop_y(base_y, z), z))})

# --- enemies (v2.4) --------------------------------------------------------------
# 旧的守卫 / 精锐 / 审判官（remote hitscan sprite）已被 3D 僵尸群取代。这里手写 18 个
# 出生点：6 种原型（walker / rotten / runner / bloated / brute / abomination）覆盖
# 近战挥击、疾行撕咬、砸地 AOE、远程喷吐四种打法；高台用 y=PLATEAU（2.8m）。
# 坐标沿用旧敌人的合法格心 (cx,cz)，新加的点也都在原有可行走区域内。
ZOMBIE_SPAWNS = [
    # 古堡大厅（6）
    ("walker", 18.5, 21.5, 0.0, 200.0),
    ("rotten", 22.5, 19.5, 0.0, 270.0),
    ("walker", 19.5, 16.5, 0.0, 90.0),
    ("runner", 17.5, 13.5, 0.0, 160.0),
    ("brute", 23.5, 15.5, 0.0, 210.0),
    ("bloated", 25.0, 20.45, 0.0, 300.0),
    # 军械库（3）
    ("walker", 7.5, 19.5, 0.0, 270.0),
    ("bloated", 5.5, 16.5, 0.0, 135.0),
    ("runner", 9.55, 15.9, 0.0, 180.0),
    # 沉钟礼拜堂（5）
    ("walker", 33.5, 16.5, 0.0, 170.0),
    ("runner", 35.5, 21.5, 0.0, 200.0),
    ("rotten", 33.5, 18.5, 0.0, 180.0),
    ("brute", 31.7, 22.7, 0.0, 300.0),
    ("bloated", 37.05, 19.55, 0.0, 250.0),
    # 黑曜圣所高台（4，含 BOSS 腐潮暴君 abomination）
    ("abomination", 19.5, 4.5, PLATEAU, 180.0),
    ("runner", 17.5, 5.5, PLATEAU, 130.0),
    ("bloated", 22.5, 5.5, PLATEAU, 230.0),
    ("walker", 21.4, 3.4, PLATEAU, 180.0),
]
enemies = [
    {"type": typ, "pos": r3((cx * CELL, y, cz * CELL)), "yawDeg": yaw}
    for typ, cx, cz, y, yaw in ZOMBIE_SPAWNS
]

# ---------------------------------------------------------------------------
# 6. zones / landmarks / atmosphere
# ---------------------------------------------------------------------------
zones = [
    {"name": "黑曜圣所", "min": r3((14 * CELL, 0.0, 0.0)), "max": r3((26 * CELL, 0.0, 8 * CELL))},
    {"name": "圣所石阶", "min": r3((18 * CELL, 0.0, 8 * CELL)), "max": r3((22 * CELL, 0.0, 12 * CELL))},
    {"name": "军械库", "min": r3((0.0, 0.0, 12 * CELL)), "max": r3((11 * CELL, 0.0, 25 * CELL))},
    {"name": "沉钟礼拜堂", "min": r3((30 * CELL, 0.0, 11 * CELL)), "max": r3((40 * CELL, 0.0, 26 * CELL))},
    {"name": "黑曜前庭", "min": r3((0.0, 0.0, 28 * CELL)), "max": r3((40 * CELL, 0.0, 36 * CELL))},
    {"name": "前庭走廊", "min": r3((18 * CELL, 0.0, 24 * CELL)), "max": r3((22 * CELL, 0.0, 28 * CELL))},
]
landmarks = [
    {"kind": "banner", "pos": r3((16.5 * CELL, 2.45, 12 * CELL - 0.14)), "size": [0.74, 1.48]},
    {"kind": "banner", "pos": r3((23.5 * CELL, 2.45, 12 * CELL - 0.14)), "size": [0.74, 1.48]},
    # The portal is a FIXED wall-mounted quad (not a camera-facing billboard): flush against the
    # shrine's north wall (inner face z = 2.2 m, +1 cm to avoid z-fighting) and yawDeg 0 = facing +Z,
    # the direction the player approaches from. Change yawDeg if you move it to another wall.
    {"kind": "portal", "pos": r3((20.0 * CELL, PLATEAU + 0.03, 1.0 * CELL + 0.01)), "size": [1.72, 2.30],
     "yawDeg": 0.0,
     "trigger": r3((20.0 * CELL, PLATEAU, 1.95 * CELL)), "triggerRadius": 1.05},
]

atmosphere = {
    "ambientSky": [0.19, 0.21, 0.30],
    "ambientGround": [0.09, 0.08, 0.10],
    "keyDir": [-0.30, 0.85, 0.42],
    "keyColor": [0.22, 0.25, 0.34],
    "fogColor": [0.034, 0.041, 0.082],
    "fogStart": 10.0, "fogEnd": 58.0, "fogDensity": 0.86, "exposure": 2.3,
}

level = {
    "format": "obsidian-keep-level",
    "version": 2,
    "name": "黑曜堡",
    "comment": " metres, +X east, +Y up, +Z south. Brushes are the source of truth; walls/floors/ceilings are solid boxes. Stairs are parametric (ramp collision + stepped render).",
    "cell": CELL,
    "grid": [40, 36],
    "spawn": {"pos": r3((19.5 * CELL, 0.0, 32.2 * CELL)), "yawDeg": 0.0},
    "atmosphere": atmosphere,
    "materials": MATERIALS,
    "brushes": brushes,
    "doors": doors,
    "lights": lights,
    "props": props,
    "pickups": pickups,
    "enemies": enemies,
    "zones": zones,
    "landmarks": landmarks,
}

OUT.parent.mkdir(parents=True, exist_ok=True)
OUT.write_text(json.dumps(level, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")

print(f"wrote {OUT.relative_to(ROOT)}")
print(f"  brushes={len(brushes)} (floors={sum(1 for b in brushes if b['role']=='floor')}, "
      f"ceilings={sum(1 for b in brushes if b['role']=='ceiling')}, "
      f"solid={sum(1 for b in brushes if b['role']=='solid')}, "
      f"trim={sum(1 for b in brushes if b['role']=='trim')})")
print(f"  doors={len(doors)} lights={len(lights)} props={len(props)} "
      f"pickups={len(pickups)} enemies={len(enemies)} materials={len(MATERIALS)}")
