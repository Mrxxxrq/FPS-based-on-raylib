"""Build runtime weapon art from third-party source sprites.

Everything in this folder is *adaptation only*: nearest-neighbour upscaling,
cropping, alpha extraction and layout into game-sized canvases.  No pixel art
is authored here.

Sources (see ../freedoom_src/COPYING.md and ../fx_src/SOURCES.md):
  * Freedoom weapon sprites (BSD-3-Clause) - pistol / shotgun / chaingun
  * OpenGameArt CC0 effect sprites - bullet hole, muzzle star, blood splat
  * Kenney Particle Pack (CC0) - smoke puff particles

Run from the project root:
    python resources/weapon/tools/prepare_assets.py
"""
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent
WEAPON = HERE.parent
RES = WEAPON.parent
SRC_FD = WEAPON / "freedoom_src"
SRC_FX = WEAPON / "fx_src"


def upscale_nearest(src: Path, factor: int) -> Image.Image:
    im = Image.open(src).convert("RGBA")
    return im.resize((im.width * factor, im.height * factor), Image.Resampling.NEAREST)


def fit_canvas(im: Image.Image, cw: int, ch: int, resample=Image.Resampling.LANCZOS, zoom: float = 1.0) -> Image.Image:
    """Scale a cut-out into a transparent cw x ch canvas, bottom-centre aligned."""
    scale = min(cw / im.width, ch / im.height) * zoom
    nw, nh = max(1, round(im.width * scale)), max(1, round(im.height * scale))
    scaled = im.resize((nw, nh), resample)
    out = Image.new("RGBA", (cw, ch), (0, 0, 0, 0))
    out.alpha_composite(scaled, ((cw - nw) // 2, ch - nh))
    return out


def build_views():
    # scale factors chosen for the 1280x800 game window (pixel art stays crisp)
    jobs = [
        ("pisga0.png", "view_pistol.png", 6),
        ("pisgb0.png", "view_pistol_fire.png", 6),
        ("shtgb0.png", "view_shotgun.png", 5),
        ("shtga0.png", "view_shotgun_fire.png", 5),
        ("chgga0.png", "view_smg.png", 5),
        ("chggb0.png", "view_smg_b.png", 5),
    ]
    for src, dst, factor in jobs:
        out = upscale_nearest(SRC_FD / src, factor)
        out.save(RES / "sprites" / dst)
        print("view ", dst, out.size)


def build_icons():
    W, H = 112, 56
    # HUD thumbnails: whole Freedoom frames fitted to the 112x56 HUD slot.
    for src, dst in [("pisga0.png", "weapon_pistol.png"), ("shtga0.png", "weapon_shotgun.png"), ("chgga0.png", "weapon_smg.png")]:
        icon = Image.open(SRC_FD / src).convert("RGBA")
        fit_canvas(icon, W, H, Image.Resampling.LANCZOS).save(RES / "ui" / dst)
    print("icons 112x56")


def build_fx():
    fx_dir = RES / "sprites"
    # Bullet-hole decal: 512 -> 256 with alpha kept intact.
    hole = Image.open(SRC_FX / "bullet_hole.png").convert("RGBA").resize((256, 256), Image.Resampling.LANCZOS)
    hole.save(fx_dir / "decal_bullet_hole.png")

    # Blood burst sprite for enemy hits.
    blood = Image.open(SRC_FX / "blood_splat.png").convert("RGBA")
    blood = blood.resize((256, 256), Image.Resampling.LANCZOS)
    blood.save(fx_dir / "fx_blood_splat.png")

    # Muzzle star: pick the 6-point star cell from the CC0 4-cell sheet and
    # turn its black matte into clean alpha (white RGB + luminance alpha).
    sheet = Image.open(SRC_FX / "muzzleFlash0.png").convert("RGB")
    cell = sheet.crop((128, 0, 256, 128))
    rgb = cell.split()
    lum = max(rgb, key=lambda ch: ch.getextrema()[1])  # brightest channel
    alpha = lum.point(lambda v: 0 if v < 10 else min(255, int((v - 10) * 1.55)))
    star = Image.merge("RGBA", (Image.new("L", cell.size, 255),) * 3 + (alpha,))
    star.save(fx_dir / "fx_muzzle_star.png")

    # Kenney particle source -> white 128x128 smoke puff, alpha lifted so the
    # runtime tint colour stays fully controllable (same trick as the star).
    sm = Image.open(SRC_FX / "kenney" / "smoke_05.png").convert("RGBA").resize((128, 128), Image.Resampling.LANCZOS)
    sa = sm.split()[3].point(lambda v: min(255, int(v * 1.32)))
    smoke = Image.merge("RGBA", (Image.new("L", sm.size, 255),) * 3 + (sa,))
    smoke.save(fx_dir / "fx_smoke.png")
    print("fx sprites built")


if __name__ == "__main__":
    build_views()
    build_icons()
    build_fx()
