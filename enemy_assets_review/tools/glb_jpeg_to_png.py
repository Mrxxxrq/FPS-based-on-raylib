#!/usr/bin/env python3
"""Repack embedded JPEG images inside a GLB as PNG (research preview helper).

The project's raylib build has SUPPORT_FILEFORMAT_JPG disabled, so a GLB whose
textures are embedded JPEGs renders untextured. For the preview we append PNG
copies of the images to the binary chunk and point the image entries at them.
The geometry / skin / animations are untouched.

usage: python glb_jpeg_to_png.py in.glb out.glb
"""
import io
import json
import struct
import sys

from PIL import Image


def read_glb(path):
    data = open(path, "rb").read()
    magic, version, length = struct.unpack_from("<4sII", data, 0)
    assert magic == b"glTF"
    off = 12
    js = None
    bin_chunk = b""
    while off < length:
        clen, ctype = struct.unpack_from("<II", data, off)
        chunk = data[off + 8: off + 8 + clen]
        if ctype == 0x4E4F534A:
            js = json.loads(chunk.decode("utf-8"))
        elif ctype == 0x004E4942:
            bin_chunk = chunk
        off += 8 + clen
    return js, bytearray(bin_chunk)


def write_glb(path, js, bin_chunk):
    while len(bin_chunk) % 4:
        bin_chunk.append(0)
    js["buffers"][0]["byteLength"] = len(bin_chunk)
    jb = json.dumps(js, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    while len(jb) % 4:
        jb += b" "
    total = 12 + 8 + len(jb) + 8 + len(bin_chunk)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<II", len(jb), 0x4E4F534A))
        f.write(jb)
        f.write(struct.pack("<II", len(bin_chunk), 0x004E4942))
        f.write(bin_chunk)


def main(src, dst):
    js, bin_chunk = read_glb(src)
    bvs = js.setdefault("bufferViews", [])
    imgs = js.get("images", [])
    converted = 0
    for im in imgs:
        if "bufferView" not in im:
            continue
        mime = im.get("mimeType", "")
        if "jpeg" not in mime and "jpg" not in mime:
            continue
        bv = bvs[im["bufferView"]]
        raw = bytes(bin_chunk[bv.get("byteOffset", 0): bv.get("byteOffset", 0) + bv["byteLength"]])
        png = Image.open(io.BytesIO(raw)).convert("RGB")
        out = io.BytesIO()
        png.save(out, format="PNG", optimize=True)
        blob = out.getvalue()
        new_off = len(bin_chunk)
        bin_chunk.extend(blob)
        bvs.append({"buffer": 0, "byteOffset": new_off, "byteLength": len(blob)})
        im["bufferView"] = len(bvs) - 1
        im["mimeType"] = "image/png"
        converted += 1
    write_glb(dst, js, bin_chunk)
    print(f"{src}: converted {converted}/{len(imgs)} images -> {dst}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
