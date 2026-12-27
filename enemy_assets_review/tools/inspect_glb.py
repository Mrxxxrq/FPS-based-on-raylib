#!/usr/bin/env python3
"""Read-only GLB inspector used for the v2.4 enemy-asset shortlist.

Pure standard library: parses the JSON chunk of a .glb and reports the things
that matter for raylib 6.5 (`LoadModel` / `LoadModelAnimations`):
  * animation clip names + durations (s)
  * skinned mesh? joint count?
  * triangle count, embedded textures, approximate bounds
  * node / mesh names

Usage: python inspect_glb.py file1.glb [file2.glb ...]
"""
import json
import struct
import sys
import os


def load_glb(path):
    with open(path, "rb") as f:
        data = f.read()
    magic, version, length = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF":
        raise ValueError("not a GLB file")
    off = 12
    js = None
    bin_chunk = None
    while off < length:
        clen, ctype = struct.unpack_from("<II", data, off)
        chunk = data[off + 8: off + 8 + clen]
        if ctype == 0x4E4F534A:
            js = json.loads(chunk.decode("utf-8"))
        elif ctype == 0x004E4942:
            bin_chunk = chunk
        off += 8 + clen   # chunkLength already includes 4-byte padding
    return version, length, js


def acc_minmax(g, idx):
    a = g.get("accessors", [])[idx]
    return a.get("min"), a.get("max"), a.get("count")


def describe(path):
    try:
        version, length, g = load_glb(path)
    except Exception as e:  # noqa: BLE001
        print(f"!! {path}: {e}")
        return
    print("=" * 100)
    print(f"FILE {os.path.basename(path)}  size={length} bytes  glTF v{version}  generator={g.get('asset', {}).get('generator')}")
    nodes = g.get("nodes", [])
    meshes = g.get("meshes", [])
    skins = g.get("skins", [])
    anims = g.get("animations", [])
    mats = g.get("materials", [])
    texs = g.get("textures", [])
    imgs = g.get("images", [])
    print(f"nodes={len(nodes)} meshes={len(meshes)} skins={len(skins)} animations={len(anims)} materials={len(mats)} textures={len(texs)} images={len(imgs)}")
    # triangle counts and bounds from POSITION accessors
    tris = 0
    verts = 0
    lo = [1e9, 1e9, 1e9]
    hi = [-1e9, -1e9, -1e9]
    prim_count = 0
    has_skin_attr = []
    all_targets = 0
    for mi, m in enumerate(meshes):
        for p in m.get("primitives", []):
            prim_count += 1
            attrs = p.get("attributes", {})
            if "indices" in p:
                cnt = g["accessors"][p["indices"]].get("count", 0)
                tris += cnt // 3
            elif "POSITION" in attrs:
                tris += g["accessors"][attrs["POSITION"]].get("count", 0) // 3
            if "POSITION" in attrs:
                a = g["accessors"][attrs["POSITION"]]
                verts += a.get("count", 0)
                if a.get("min"):
                    lo = [min(lo[i], a["min"][i]) for i in range(3)]
                    hi = [max(hi[i], a["max"][i]) for i in range(3)]
            if "targets" in p:
                all_targets += len(p["targets"])
            has_skin_attr.append("JOINTS_0" in attrs and "WEIGHTS_0" in attrs)
    print(f"primitives={prim_count} vertices={verts} triangles={tris} morphTargets={all_targets} skinnedPrimitives={sum(has_skin_attr)}")
    if prim_count:
        print("local bounds (accessor min/max, no node transforms): min=(%.3f, %.3f, %.3f) max=(%.3f, %.3f, %.3f)" % (*lo, *hi))
    if skins:
        for si, s in enumerate(skins):
            joints = s.get("joints", [])
            jn = [nodes[j].get("name", "?") for j in joints]
            print(f"skin[{si}] joints={len(joints)} skeletonRoot={nodes[s['skeleton']].get('name') if 'skeleton' in s else None}")
            print("   bones:", ", ".join(jn[:24]) + (" ..." if len(jn) > 24 else ""))
    if anims:
        print(f"animations ({len(anims)}):")
        for ai, a in enumerate(anims):
            dur = 0.0
            for s in a.get("samplers", []):
                mn, mx, _ = acc_minmax(g, s["input"])
                if mx:
                    dur = max(dur, float(mx[0]))
            print(f"   [{ai:2}] {a.get('name', '(unnamed)'):32s} duration={dur:6.3f}s channels={len(a.get('channels', []))}")
    else:
        print("animations: NONE")
    for mi, m in enumerate(meshes):
        print(f"   mesh[{mi}] {m.get('name')}")
    if imgs:
        total = 0
        for im in imgs:
            bv = g.get("bufferViews", [])[im["bufferView"]] if "bufferView" in im else None
            sz = bv.get("byteLength", 0) if bv else 0
            total += sz
            print(f"   image {im.get('name')} {im.get('mimeType')} bytes={sz} uri={'embedded' if 'uri' not in im else im['uri'][:60]}")
        print(f"   embedded image bytes total={total}")
    # root-level transform info
    root = g.get("scenes", [{}])[g.get("scene", 0)].get("nodes", [])
    for r in root[:6]:
        n = nodes[r]
        print(f"   root node '{n.get('name')}' scale={n.get('scale')} rot={n.get('rotation')} trans={n.get('translation')}")
    exts = g.get("extensionsUsed", [])
    if exts:
        print("extensionsUsed:", ", ".join(exts))
    req = g.get("extensionsRequired", [])
    if req:
        print("extensionsRequired:", ", ".join(req))


if __name__ == "__main__":
    for p in sys.argv[1:]:
        describe(p)
