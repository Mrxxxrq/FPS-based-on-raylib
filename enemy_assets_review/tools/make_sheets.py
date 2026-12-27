#!/usr/bin/env python3
"""Render candidate enemy stills with raylib and build contact sheets (research only).

Requires: bin/Release/preview_raylib.exe (built from tools/preview_raylib.c)
and Pillow. Run from the repository root:  python enemy_assets_review/tools/make_sheets.py [key ...]
"""
import os
import subprocess
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
REVIEW = ROOT / "enemy_assets_review"
PREV = REVIEW / "previews"
RAW = PREV / "raw"
PREV.mkdir(parents=True, exist_ok=True)
RAW.mkdir(parents=True, exist_ok=True)
EXE = ROOT / "bin" / "Release" / "preview_raylib.exe"
Q = "enemy_assets_review/quaternius/"
K = "enemy_assets_review/kaykit/"
V = "enemy_assets_review/vinish/"

# key -> (title, subtitle, model, [(anim or '-', clip, time, caption, yaw), ...])
SHEETS = {
    "q_skeleton": ("Quaternius 路 Animated Monster Pack 鈥?Skeleton", "Animated Monster Pack (CC0) 路 1810 tris 路 12 bones 路 5 clips 路 no Hit/Pain clip", Q + "quaternius_skeleton.glb", [
        ("-", "Skeleton_Idle", 0.8, "Idle", 0), ("-", "Skeleton_Running", 0.25, "Running", 0), ("-", "Skeleton_Attack", 0.45, "Attack", 0),
        ("-", "Skeleton_Death", 0.30, "Death", 0), ("-", "Skeleton_Spawn", 1.3, "Spawn", 0),
    ]),
    "q_bat": ("Quaternius 路 Animated Monster Pack 鈥?Bat", "CC0 路 1046 tris 路 23 bones 路 5 clips (Attack / Attack2 / Hit / Death / Flying)", Q + "quaternius_bat.glb", [
        ("-", "Bat_Flying", 0.4, "Flying", 0), ("-", "Bat_Attack", 0.4, "Attack", 0), ("-", "Bat_Attack2", 0.6, "Attack2", 0),
        ("-", "Bat_Hit", 0.5, "Hit", 0), ("-", "Bat_Death", 0.8, "Death", 0),
    ]),
    "q_dragon": ("Quaternius 路 Animated Monster Pack 鈥?Dragon", "CC0 路 1344 tris 路 27 bones 路 5 clips (Attack / Attack2 / Hit / Death / Flying)", Q + "quaternius_dragon.glb", [
        ("-", "Dragon_Flying", 0.5, "Flying", 0), ("-", "Dragon_Attack", 0.45, "Attack", 0), ("-", "Dragon_Attack2", 0.8, "Attack2", 0),
        ("-", "Dragon_Hit", 0.6, "Hit", 0), ("-", "Dragon_Death", 0.8, "Death", 0),
    ]),
    "q_slime": ("Quaternius 路 Animated Monster Pack 鈥?Slime", "CC0 路 1440 tris 路 12 bones 路 4 clips (Idle / Walk / Attack / Death; no Hit)", Q + "quaternius_slime.glb", [
        ("-", "Slime_Idle", 0.5, "Idle", 0), ("-", "Slime_Walk", 0.4, "Walk", 0), ("-", "Slime_Attack", 0.35, "Attack", 0),
        ("-", "Slime_Death", 0.3, "Death", 0),
    ]),
    "q_zombie": ("Quaternius 路 Animated Zombie Pack 鈥?Zombie", "CC0 路 2116 tris 路 41 bones 路 6 clips (Idle / Walk / Run / Attack / Bite / Crawl; no Hit)", Q + "quaternius_zombie.glb", [
        ("-", "ZombieIdle", 1.0, "Idle", 0), ("-", "ZombieRun", 0.3, "Run", 0), ("-", "ZombieAttack", 1.2, "Attack", 0),
        ("-", "ZombieBite", 1.6, "Bite", 0), ("-", "ZombieCrawl", 1.2, "Crawl", 0),
    ]),
    "q_knight": ("Quaternius 路 Knight Character 鈥?Knight", "CC0 路 956 tris 路 31 bones 路 12 clips (Idle / Run / Walking / swordAttackJump / Roll / Death; no Hit)", Q + "quaternius_knight.glb", [
        ("-", "Idle", 0.6, "Idle", 0), ("-", "Run", 0.3, "Run", 0), ("-", "swordAttackJump", 0.6, "swordAttackJump", 0),
        ("-", "Roll", 0.5, "Roll", 0), ("-", "Death", 0.8, "Death", 0),
    ]),
    "k_warrior": ("KayKit Skeletons 鈥?Skeleton_Warrior", "CC0 路 5934 tris 路 23 bones 路 textured 路 library clips remapped by bone name", K + "Skeleton_Warrior.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A (General)", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Walking_A", 0.3, "Walking_A (MovementBasic)", 0),
        (K + "Rig_Medium_CombatMelee.glb", "Melee_2H_Attack_Chop", 0.55, "Melee_2H_Attack_Chop", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "k_mage": ("KayKit Skeletons 鈥?Skeleton_Mage", "CC0 路 4588 tris 路 23 bones 路 textured 路 weapon meshes are separate KayKit assets (not attached here)", K + "Skeleton_Mage.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Walking_A", 0.3, "Walking_A", 0),
        (K + "Rig_Medium_CombatRanged.glb", "Ranged_Magic_Shoot", 0.45, "Ranged_Magic_Shoot", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "k_rogue": ("KayKit Skeletons 鈥?Skeleton_Rogue", "CC0 路 5278 tris 路 23 bones 路 textured 路 library clips remapped by bone name", K + "Skeleton_Rogue.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Medium_CombatMelee.glb", "Melee_1H_Attack_Stab", 0.6, "Melee_1H_Attack_Stab", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "k_golem": ("KayKit Skeletons 鈥?Skeleton_Golem", "CC0 路 5822 tris 路 23 bones 路 4.2 m tall 路 Rig_Large clips (Melee_2H_Attack = heavy slam)", K + "Skeleton_Golem.glb", [
        (K + "Rig_Large_General.glb", "Idle_A", 0.5, "Idle_A (Rig_Large)", 0),
        (K + "Rig_Large_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Large_CombatMelee.glb", "Melee_2H_Attack", 0.7, "Melee_2H_Attack", 0),
        (K + "Rig_Large_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Large_General.glb", "Death_A", 0.8, "Death_A", 0),
    ]),
    "k_necromancer": ("KayKit Skeletons 鈥?Necromancer", "CC0 路 6032 tris 路 23 bones 路 Rig_Medium spell / summon clips", K + "Necromancer.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Walking_A", 0.3, "Walking_A", 0),
        (K + "Rig_Medium_CombatRanged.glb", "Ranged_Magic_Summon", 1.6, "Ranged_Magic_Summon", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "v_walker": ("vinish.dev 鈥?Zombie Walker (CC BY 4.0)", "83,292 tris 路 66 bones (Mixamo names) 路 9 embedded textures 路 8 clips: Idle / Walk / Run / Attack / Bite / Hit / Death / Scream", V + "zombie-walker-png.glb", [
        ("-", "Idle", 0.8, "Idle", 0), ("-", "Walk", 0.5, "Walk", 0), ("-", "Attack", 0.6, "Attack", 0),
        ("-", "Bite", 0.8, "Bite", 0), ("-", "Hit", 0.35, "Hit", 0), ("-", "Death", 1.5, "Death", 0),
    ]),
    # ---- KayKit Mystery Monthly characters (same CC0 collection, Rig_Medium / Rig_Large library clips) ----
    "k_blackknight": ("KayKit Mystery Monthly 鈥?Black Knight", "CC0 路 8696 tris 路 23 bones 路 Rig_Large 路 4.69 m tall 路 1 embedded texture", K + "BlackKnight.glb", [
        (K + "Rig_Large_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Large_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Large_CombatMelee.glb", "Melee_2H_Attack", 0.7, "Melee_2H_Attack", 0),
        (K + "Rig_Large_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Large_General.glb", "Death_A", 0.8, "Death_A", 0),
    ]),
    "k_vampire": ("KayKit Mystery Monthly 鈥?Vampire", "CC0 路 6004 tris 路 23 bones 路 Rig_Medium 路 1 embedded texture", K + "Vampire.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Medium_CombatMelee.glb", "Melee_1H_Attack_Slice_Diagonal", 0.5, "Melee_1H_Attack_Slice_Diagonal", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "k_witch": ("KayKit Mystery Monthly 鈥?Witch", "CC0 路 6210 tris 路 23 bones 路 Rig_Medium 路 1 embedded texture", K + "Witch.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Walking_A", 0.3, "Walking_A", 0),
        (K + "Rig_Medium_CombatRanged.glb", "Ranged_Magic_Shoot", 0.45, "Ranged_Magic_Shoot", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "k_orcbrute": ("KayKit Mystery Monthly 鈥?Orc Brute", "CC0 路 12314 tris 路 23 bones 路 Rig_Large 路 4.19 m tall 路 1 embedded texture", K + "OrcBrute.glb", [
        (K + "Rig_Large_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Large_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Large_CombatMelee.glb", "Melee_2H_Attack", 0.7, "Melee_2H_Attack", 0),
        (K + "Rig_Large_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Large_General.glb", "Death_A", 0.8, "Death_A", 0),
    ]),
    "k_monstrosity": ("KayKit Mystery Monthly 鈥?Monstrosity", "CC0 路 10898 tris 路 23 bones 路 Rig_Large 路 4.11 m tall 路 1 embedded texture", K + "Monstrosity.glb", [
        (K + "Rig_Large_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Large_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Large_CombatMelee.glb", "Melee_Unarmed_Smash", 1.2, "Melee_Unarmed_Smash", 0),
        (K + "Rig_Large_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Large_General.glb", "Death_A", 0.8, "Death_A", 0),
    ]),
    "k_marksman": ("KayKit Mystery Monthly 鈥?Marksman", "CC0 路 7655 tris 路 23 bones 路 Rig_Medium 路 3 embedded textures", K + "Marksman.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Medium_CombatRanged.glb", "Ranged_2H_Shoot", 0.45, "Ranged_2H_Shoot", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "k_werewolf": ("KayKit Mystery Monthly 鈥?Werewolf (wolf form)", "CC0 路 3684 tris 路 23 bones 路 Rig_Medium 路 1 embedded texture", K + "Werewolf_Wolf.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Running_A", 0.3, "Running_A", 0),
        (K + "Rig_Medium_CombatMelee.glb", "Melee_1H_Attack_Stab", 0.6, "Melee_1H_Attack_Stab", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
    "k_tiefling": ("KayKit Mystery Monthly 鈥?Tiefling", "CC0 路 9040 tris 路 23 bones 路 Rig_Medium 路 1 embedded texture", K + "Tiefling.glb", [
        (K + "Rig_Medium_General.glb", "Idle_A", 0.5, "Idle_A", 0),
        (K + "Rig_Medium_MovementBasic.glb", "Walking_A", 0.3, "Walking_A", 0),
        (K + "Rig_Medium_CombatRanged.glb", "Ranged_Magic_Raise", 0.9, "Ranged_Magic_Raise", 0),
        (K + "Rig_Medium_General.glb", "Hit_A", 0.25, "Hit_A", 0),
        (K + "Rig_Medium_General.glb", "Death_A", 0.6, "Death_A", 0),
    ]),
}

# crop box inside the 1280x800 render to focus on the model
CROP = (300, 70, 980, 750)   # 680 x 680
TILE = 400
COLS = 3
BAR = 34
TITLE_H = 58


def load_font(size, bold=False):
    for name in (("arialbd.ttf" if bold else "arial.ttf"), "segoeui.ttf"):
        p = Path("C:/Windows/Fonts") / name
        if p.exists():
            return ImageFont.truetype(str(p), size)
    return ImageFont.load_default()


def render_key(key):
    title, subtitle, model, frames = SHEETS[key]
    manifest = REVIEW / "tools" / f"_manifest_{key}.txt"
    by_anim = {}
    for i, (anim, clip, t, cap, yaw) in enumerate(frames):
        by_anim.setdefault(anim, []).append((i, clip, t, yaw))
    raw_files = [None] * len(frames)
    for anim, items in by_anim.items():
        lines = []
        for i, clip, t, yaw in items:
            out = f"raw/{key}_{i}.png"
            raw_files[i] = RAW / f"{key}_{i}.png"
            lines.append(f"{clip}|{t}|{yaw}|{out}")
        manifest.write_text("\n".join(lines) + "\n", encoding="ascii")
        anim_arg = "-" if anim == "-" else anim
        r = subprocess.run([str(EXE), model, anim_arg, str(PREV), str(manifest)], cwd=str(ROOT), capture_output=True, text=True, timeout=240)
        for ln in r.stdout.splitlines():
            if ln.startswith(("shot ", "MISSING", "DONE", "ERROR", "model=", "animations=", "animations valid", "remap")):
                print("   ", ln)
        if r.returncode != 0:
            print("!! render failed", key, anim, r.returncode, r.stderr[-500:])
    # compose
    n = len(frames)
    rows = (n + COLS - 1) // COLS
    W = COLS * TILE
    H = TITLE_H + rows * (TILE + BAR)
    sheet = Image.new("RGB", (W, H), (18, 20, 28))
    d = ImageDraw.Draw(sheet)
    d.text((16, 8), title, font=load_font(22, True), fill=(238, 240, 246))
    d.text((16, 36), subtitle, font=load_font(13), fill=(160, 168, 186))
    for i, (anim, clip, t, cap, yaw) in enumerate(frames):
        p = raw_files[i]
        if p is None or not p.exists():
            continue
        im = Image.open(p).convert("RGB")
        im = im.crop(CROP).resize((TILE, TILE), Image.LANCZOS)
        x = (i % COLS) * TILE
        y = TITLE_H + (i // COLS) * (TILE + BAR)
        d.rectangle([x + 3, y + 3, x + TILE - 4, y + TILE - 4], outline=(44, 49, 62), width=1)
        sheet.paste(im, (x, y))
        d.text((x + 10, y + TILE + 8), f"{cap}   t={t:.2f}s", font=load_font(15), fill=(220, 226, 238))
    out = PREV / f"sheet_{key}.png"
    sheet.save(out, optimize=True)
    print("SHEET", out.relative_to(ROOT), sheet.size)


if __name__ == "__main__":
    keys = sys.argv[1:] or list(SHEETS.keys())
    for k in keys:
        if k not in SHEETS:
            print("unknown key", k)
            continue
        print("==", k)
        render_key(k)


