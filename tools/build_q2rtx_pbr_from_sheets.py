#!/usr/bin/env python3
"""Build Q2RTX packed PBR textures from hand-authored texture sheets."""

from __future__ import annotations

import argparse
import pathlib
import sys
from typing import Dict, List, Sequence, Tuple

from PIL import Image

import generate_q2rtx_pbr as walpbr


VERTICAL_SHEETS = {"gieger", "steampunk"}
EMISSIVE_TEXTURES = {"technolights", "floor_0101"}
LEVEL_NAMES = tuple(f"level_{letter}" for letter in "abcdefghijklmnop")
CONTENT_THRESHOLD = 24
PANEL_COL_ACTIVE_FRACTION = 0.08
SHEET_ROW_ACTIVE_FRACTION = 0.20


def active_row_bands(sheet: Image.Image) -> List[Tuple[int, int]]:
    rgb = sheet.convert("RGB")
    width, height = rgb.size
    pixels = rgb.load()
    bands: List[Tuple[int, int]] = []
    start = None
    for y in range(height):
        active = sum(1 for x in range(width) if max(pixels[x, y]) > CONTENT_THRESHOLD)
        is_active = active / max(width, 1) > SHEET_ROW_ACTIVE_FRACTION
        if is_active and start is None:
            start = y
        if (not is_active or y == height - 1) and start is not None:
            end = y - 1 if not is_active else y
            if end - start > 10:
                bands.append((start, end + 1))
            start = None
    return bands


def active_column_bounds(
    sheet: Image.Image,
    row_band: Tuple[int, int],
    x_begin: int,
    x_end: int,
) -> Tuple[int, int]:
    rgb = sheet.convert("RGB")
    pixels = rgb.load()
    y_begin, y_end = row_band
    active_columns: List[int] = []
    for x in range(x_begin, x_end):
        active = sum(
            1
            for y in range(y_begin, y_end)
            if max(pixels[x, y]) > CONTENT_THRESHOLD
        )
        if active / max(y_end - y_begin, 1) > PANEL_COL_ACTIVE_FRACTION:
            active_columns.append(x)
    if not active_columns:
        raise ValueError(
            f"PBR sheet panel in rows {y_begin}:{y_end} has no content columns"
        )
    return min(active_columns), max(active_columns) + 1


def split_2x2(sheet: Image.Image) -> Dict[str, Image.Image]:
    """Cut a labelled 2x2 sheet without deriving each channel's crop from it.

    Normal and roughness panels cover their complete panel rectangles, while a
    legitimate albedo or metalness map can be almost black.  Use those two
    coverage maps to define the matching left-hand rectangles.  Cropping each
    channel independently made dark material regions disappear and admitted
    labels whenever a panel crossed the image's arithmetic midpoint.
    """
    width, _height = sheet.size
    row_bands = active_row_bands(sheet)
    if len(row_bands) != 2:
        raise ValueError(
            f"2x2 PBR sheet must contain exactly two panel rows, found {len(row_bands)}"
        )
    mid_x = width // 2
    right_half_width = width - mid_x
    result: Dict[str, Image.Image] = {}
    for row_band, left_key, right_key in (
        (row_bands[0], "albedo", "normal"),
        (row_bands[1], "metalness", "roughness"),
    ):
        right_x0, right_x1 = active_column_bounds(
            sheet, row_band, mid_x, width
        )
        right_local_x0 = right_x0 - mid_x
        right_local_x1 = right_x1 - mid_x
        # The authored sheet compositor mirrors the outer and centre gutters
        # around the two equal-width panels.  This retains black albedo and
        # metalness texels instead of mistaking them for unused sheet space.
        left_x0 = right_half_width - right_local_x1
        left_x1 = mid_x - right_local_x0
        y0, y1 = row_band
        if left_x0 < 0 or left_x1 <= left_x0 or right_x1 <= right_x0:
            raise ValueError("2x2 PBR sheet panel bounds are invalid")
        result[left_key] = sheet.crop((left_x0, y0, left_x1, y1))
        result[right_key] = sheet.crop((right_x0, y0, right_x1, y1))
    return result


def split_vertical(sheet: Image.Image) -> Dict[str, Image.Image]:
    bands = active_row_bands(sheet)
    if len(bands) != 4:
        raise ValueError(
            f"vertical PBR sheet must contain exactly four panel rows, found {len(bands)}"
        )
    x0, x1 = active_column_bounds(sheet, bands[1], 0, sheet.width)
    keys = ("albedo", "normal", "metalness", "roughness")
    return {
        key: sheet.crop((x0, y0, x1, y1))
        for key, (y0, y1) in zip(keys, bands)
    }


def split_sheet(path: pathlib.Path) -> Dict[str, Image.Image]:
    sheet = Image.open(path).convert("RGBA")
    if path.stem.lower() in VERTICAL_SHEETS:
        return split_vertical(sheet)
    return split_2x2(sheet)


def resize_like(image: Image.Image, target: Image.Image, mode: int) -> Image.Image:
    if image.size == target.size:
        return image.convert("RGBA")
    return image.convert("RGBA").resize(target.size, mode)


def crop_to_aspect(image: Image.Image, aspect: float) -> Image.Image:
    if aspect <= 0:
        return image
    width, height = image.size
    current = width / max(height, 1)
    if abs(current - aspect) < 0.001:
        return image
    if current > aspect:
        new_width = max(1, round(height * aspect))
        left = max(0, (width - new_width) // 2)
        return image.crop((left, 0, left + new_width, height))
    new_height = max(1, round(width / aspect))
    top = max(0, (height - new_height) // 2)
    return image.crop((0, top, width, top + new_height))


def conform_maps_to_wal(
    maps: Dict[str, Image.Image],
    wal_size: Tuple[int, int],
    scale: int,
) -> Dict[str, Image.Image]:
    wal_width, wal_height = wal_size
    target_size = (wal_width * scale, wal_height * scale)
    target_aspect = wal_width / max(wal_height, 1)
    return {
        key: crop_to_aspect(image, target_aspect).convert("RGBA").resize(target_size, Image.Resampling.LANCZOS)
        for key, image in maps.items()
    }


def greyscale_values(image: Image.Image) -> List[int]:
    return list(image.convert("L").getdata())


def pack_base(albedo: Image.Image, roughness: Image.Image) -> Image.Image:
    rgba = albedo.convert("RGBA")
    rough = greyscale_values(resize_like(roughness, rgba, Image.Resampling.LANCZOS))
    out = Image.new("RGBA", rgba.size)
    out.putdata([(r, g, b, a) for (r, g, b, _old_a), a in zip(rgba.getdata(), rough)])
    return out


def pack_normal(normal: Image.Image, metalness: Image.Image, target: Image.Image) -> Image.Image:
    normal_rgba = resize_like(normal, target, Image.Resampling.LANCZOS)
    metal = greyscale_values(resize_like(metalness, target, Image.Resampling.LANCZOS))
    out = Image.new("RGBA", target.size)
    out.putdata([(r, g, max(96, b), a) for (r, g, b, _old_a), a in zip(normal_rgba.getdata(), metal)])
    return out


def greyscale_rgba(image: Image.Image, target: Image.Image) -> Image.Image:
    values = greyscale_values(resize_like(image, target, Image.Resampling.LANCZOS))
    out = Image.new("RGBA", target.size)
    out.putdata([(v, v, v, 255) for v in values])
    return out


def emissive_from_albedo(name: str, albedo: Image.Image) -> Image.Image:
    rgba = albedo.convert("RGBA")
    pixels = []
    for r, g, b, _a in rgba.getdata():
        bright = max(r, g, b)
        if name == "floor_0101":
            keep = b >= max(r, g) * 0.85 and bright > 40
        else:
            # The technolights sheet contains red, blue, and green illuminated
            # controls.  The original two-way hue test silently discarded the
            # green controls, leaving their surfaces dark in both generated
            # material packages.
            keep = bright > 56 and (
                b > r * 1.05
                or r > g * 1.15
                or g > max(r, b) * 1.05
                or (r > 190 and g > 190 and b > 190)
            )
        if keep:
            pixels.append((min(255, r * 2), min(255, g * 2), min(255, b * 2), 255))
        else:
            pixels.append((0, 0, 0, 255))
    out = Image.new("RGBA", rgba.size)
    out.putdata(pixels)
    return out


def write_tga(path: pathlib.Path, image: Image.Image) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    image.convert("RGBA").save(path, format="TGA")


def material_factors(name: str) -> Tuple[float, float]:
    lowered = name.lower()
    if lowered.startswith("floor_") or lowered in {"rocky", "stonewall", "brownstonestep"}:
        return 0.15, 1.4
    if "metal" in lowered or "techno" in lowered or "door" in lowered or "pipe" in lowered:
        return 0.65, 1.3
    return 0.35, 1.35


def write_materials(path: pathlib.Path, names: Sequence[str]) -> None:
    lines = [
        "# Generated by tools/build_q2rtx_pbr_from_sheets.py",
        "# Base alpha stores roughness; normal alpha stores metalness.",
        "",
    ]
    for name in sorted(names):
        specular, base_factor = material_factors(name)
        lines.append(f"ab3d2/{name},")
        lines.append(f"textures/ab3d2/{name}:")
        lines.append(f"    texture_base overrides/ab3d2/{name}.tga")
        lines.append(f"    texture_normals overrides/ab3d2/{name}_n.tga")
        if name in EMISSIVE_TEXTURES:
            lines.append(f"    texture_emissive overrides/ab3d2/{name}_light.tga")
            lines.append("    is_light 1")
            lines.append("    emissive_factor 200")
            lines.append("    bsp_radiance 200")
        lines.append("    metalness_factor 1.0")
        lines.append(f"    specular_factor {specular:.2f}")
        lines.append(f"    base_factor {base_factor:.2f}")
        lines.append("    bump_scale 0.6")
        lines.append("")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines), encoding="ascii")


def write_map_materials(out_root: pathlib.Path, names: Sequence[str]) -> None:
    material_path = out_root / "baseq2" / "materials" / "ab3d2_pbr.mat"
    material_text = material_path.read_text(encoding="ascii")
    maps_dir = out_root / "baseq2" / "maps"
    maps_dir.mkdir(parents=True, exist_ok=True)
    for level_name in LEVEL_NAMES:
        (maps_dir / f"{level_name}.mat").write_text(material_text, encoding="ascii")


def build(source_dir: pathlib.Path, out_root: pathlib.Path, wal_dir: pathlib.Path, scale: int) -> int:
    override_dir = out_root / "baseq2" / "overrides" / "ab3d2"
    flat_override_dir = out_root / "baseq2" / "overrides"
    texture_dir = out_root / "baseq2" / "textures" / "ab3d2"
    material_path = out_root / "baseq2" / "materials" / "ab3d2_pbr.mat"
    names: List[str] = []
    for sheet_path in sorted(source_dir.glob("*.png")):
        name = sheet_path.stem.lower()
        wal_path = wal_dir / f"{name}.wal"
        if not wal_path.exists():
            print(f"Skipping {sheet_path.name}: no matching WAL at {wal_path}", file=sys.stderr)
            continue
        wal = walpbr.read_wal(wal_path)
        maps = split_sheet(sheet_path)
        maps = conform_maps_to_wal(maps, (wal.width, wal.height), scale)
        albedo = maps["albedo"].convert("RGBA")
        base = pack_base(albedo, maps["roughness"])
        normal = pack_normal(maps["normal"], maps["metalness"], albedo)
        roughness = greyscale_rgba(maps["roughness"], albedo)
        metalness = greyscale_rgba(maps["metalness"], albedo)
        for directory in (override_dir, flat_override_dir, texture_dir):
            write_tga(directory / f"{name}.tga", base)
            write_tga(directory / f"{name}_n.tga", normal)
        write_tga(override_dir / f"{name}_r.tga", roughness)
        write_tga(override_dir / f"{name}_m.tga", metalness)
        if name in EMISSIVE_TEXTURES:
            light = emissive_from_albedo(name, albedo)
            for directory in (override_dir, flat_override_dir, texture_dir):
                write_tga(directory / f"{name}_light.tga", light)
        names.append(name)
    write_materials(material_path, names)
    write_map_materials(out_root, names)
    return len(names)


def main() -> int:
    parser = argparse.ArgumentParser(description="Build Q2RTX packed PBR maps from texture sheets")
    parser.add_argument("--source-dir", type=pathlib.Path, default=pathlib.Path("textures_pbr"))
    parser.add_argument("--out-root", type=pathlib.Path, default=pathlib.Path("q2rtx_pbr"))
    parser.add_argument("--wal-dir", type=pathlib.Path, default=pathlib.Path("build/quake2_assets/baseq2/textures/ab3d2"))
    parser.add_argument("--scale", type=int, default=4, help="Integer upscale factor relative to the original WAL dimensions")
    args = parser.parse_args()
    count = build(args.source_dir, args.out_root, args.wal_dir, max(1, args.scale))
    print(f"Built {count} packed PBR texture sets -> {args.out_root / 'baseq2' / 'overrides' / 'ab3d2'}")
    print(f"Generated material file -> {args.out_root / 'baseq2' / 'materials' / 'ab3d2_pbr.mat'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
