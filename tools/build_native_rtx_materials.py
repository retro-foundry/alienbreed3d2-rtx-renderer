#!/usr/bin/env python3
"""Build Q2RTX-compatible material and sampling data for the native renderer."""

from __future__ import annotations

import argparse
import hashlib
import pathlib
import shutil
from dataclasses import dataclass
from typing import Dict, Tuple

from PIL import Image

from build_q2rtx_pbr_from_sheets import (
    conform_maps_to_wal,
    emissive_from_albedo,
    material_factors,
    pack_base,
    pack_normal,
    split_sheet,
)
TEXTURE_WIDTH = 2568
TEXTURE_HEIGHT = 512
Q2RTX_PBR_SCALE = 4
BLUE_NOISE_SIZE = 256
BLUE_NOISE_LAYERS = 512
BLUE_NOISE_BYTES_PER_SAMPLE = 2
BLUE_NOISE_SHA256 = "582a012ad33cbac972c636d0a4a3824866584759543d391f39c4daab08513e6c"
BLUE_NOISE_SOURCE = (
    pathlib.Path(__file__).resolve().parents[1]
    / "third_party"
    / "q2rtx_blue_noise"
    / "blue_noise_256x256x512.r16"
)
SOURCE_EMISSIVE_LAYER = 21
SOURCE_EMISSIVE_NAME = "floor_0101"


def require_unpacked_source(path: pathlib.Path) -> bytes:
    """Read the host's authoritative raw include, rejecting =SB= archives.

    The renderer consumes the three unpacked files shipped in the maintained
    AB3D2 source tree. Packed-media decoding belongs to the game port rather
    than this renderer module, so a packed input is an explicit build error.
    """
    data = path.read_bytes()
    if data.startswith(b"=SB="):
        raise ValueError(
            f"RTX material input must be unpacked by the host first: {path}"
        )
    return data


def read_ab3d2_palette(path: pathlib.Path) -> list[tuple[int, int, int]]:
    data = require_unpacked_source(path)
    if len(data) < 256 * 6:
        raise ValueError(f"source display palette is malformed: {path}")
    palette = []
    for index in range(256):
        offset = index * 6
        channels = tuple(
            min(int.from_bytes(data[offset + channel:offset + channel + 2], "big"), 255)
            for channel in (0, 2, 4)
        )
        palette.append(channels)
    return palette
SOURCE_EMISSIVE_TILE_OFFSET = 0x0101
SOURCE_EMISSIVE_FACTOR = 200.0


@dataclass(frozen=True)
class NativeMaterialSpec:
    layer: int
    source_size: Tuple[int, int]
    emissive: bool = False


# The wall dimensions are the decoded AB3D2 .256wad dimensions used by
# tools/ab3d_levels_to_quake.py.  The flat is one logical 64x64 floortile.
# They are presentation metadata only; the numeric slots remain the source
# GLFT wall IDs and Draw_Flats byte offsets submitted in SceneMaterial.
MATERIAL_SPECS: Dict[str, NativeMaterialSpec] = {
    "brownpipes": NativeMaterialSpec(1, (258, 128)),
    "hullmetal": NativeMaterialSpec(2, (258, 128)),
    "technotritile": NativeMaterialSpec(3, (258, 128)),
    "brownspeakers": NativeMaterialSpec(4, (129, 128)),
    "chevrondoor": NativeMaterialSpec(5, (129, 128)),
    "technolights": NativeMaterialSpec(6, (258, 128), True),
    "redhullmetal": NativeMaterialSpec(7, (129, 128)),
    "alienredwall": NativeMaterialSpec(8, (258, 128)),
    "gieger": NativeMaterialSpec(9, (642, 128)),
    "rocky": NativeMaterialSpec(10, (513, 128)),
    "steampunk": NativeMaterialSpec(11, (513, 128)),
    # Wall slots occupy 0..15. Floor 0x0201 is row 2, column 1.
    "floor_0201": NativeMaterialSpec(16 + 2 * 4 + 1, (64, 64)),
    # Retained for an authored level override if it is selected by source data.
    "brownwithyellowstripes": NativeMaterialSpec(36, (258, 128)),
}


def tile_to_array(image: Image.Image) -> bytes:
    """Repeat one exact logical Q2 texture across a fixed array layer."""
    source = image.convert("RGBA")
    if source.width <= 0 or source.height <= 0:
        raise ValueError("native RTX logical material tile is empty")
    if source.width > TEXTURE_WIDTH or source.height > TEXTURE_HEIGHT:
        raise ValueError(
            f"native RTX logical material tile {source.size} exceeds "
            f"the {TEXTURE_WIDTH}x{TEXTURE_HEIGHT} array layer"
        )
    result = Image.new("RGBA", (TEXTURE_WIDTH, TEXTURE_HEIGHT))
    for y in range(0, TEXTURE_HEIGHT, source.height):
        for x in range(0, TEXTURE_WIDTH, source.width):
            result.paste(source, (x, y))
    return result.tobytes()


def emissive_to_array(image: Image.Image) -> bytes:
    """Fill an array layer with one normalized emissive texture.

    Unlike base and normal data, emissive data must not be represented by a
    fractional sequence of non-power-of-two repeats.  Vulkan generates the
    mip chain over the complete array layer; scaling the sparse light mask to
    that layer gives every mip a complete periodic image, matching Q2RTX's
    one-image-per-material mip generation.
    """
    source = image.convert("RGBA")
    if source.width <= 0 or source.height <= 0:
        raise ValueError("native RTX emissive material is empty")
    return source.resize(
        (TEXTURE_WIDTH, TEXTURE_HEIGHT), Image.Resampling.LANCZOS
    ).tobytes()


def source_floor_emissive(
    floor_path: pathlib.Path,
    remap_path: pathlib.Path,
    display_palette_path: pathlib.Path,
) -> Image.Image:
    """Decode the source floor_0101 light at its authored bright palette row."""
    floor_data = require_unpacked_source(floor_path)
    remap = require_unpacked_source(remap_path)
    display_palette = read_ab3d2_palette(display_palette_path)
    tile_size = 64
    tile_row_stride = 1024
    bright_row_offset = 32 * 256

    if len(floor_data) < tile_size * tile_row_stride:
        raise ValueError(f"source floor atlas is malformed: {floor_path}")
    if len(remap) < bright_row_offset + 256:
        raise ValueError(f"source floor palette is malformed: {remap_path}")
    if display_palette is None or len(display_palette) != 256:
        raise ValueError(
            f"source display palette is malformed: {display_palette_path}"
        )
    albedo = Image.new("RGBA", (tile_size, tile_size))
    pixels = []
    for y in range(tile_size):
        for x in range(tile_size):
            source_offset = (
                SOURCE_EMISSIVE_TILE_OFFSET + y * tile_row_stride + x * 4
            ) % len(floor_data)
            source_index = floor_data[source_offset]
            display_index = remap[bright_row_offset + source_index]
            red, green, blue = display_palette[display_index]
            pixels.append((red, green, blue, 255))
    albedo.putdata(pixels)
    return emissive_from_albedo(SOURCE_EMISSIVE_NAME, albedo)


def packed_maps(
    maps: Dict[str, Image.Image], name: str, source_size: Tuple[int, int]
) -> Tuple[bytes, bytes, bytes, Tuple[int, int]]:
    source_width, source_height = source_size
    if source_width <= 0 or source_height <= 0:
        raise ValueError(f"native RTX material {name} has invalid source dimensions")
    # Build exactly the same logical images as the comparison Q2RTX package.
    # A Vulkan array requires uniform dimensions, so repeat each exact tile
    # across its fixed layer rather than stretching it to the widest material.
    logical_size = (
        source_width * Q2RTX_PBR_SCALE,
        source_height * Q2RTX_PBR_SCALE,
    )
    conformed = conform_maps_to_wal(
        maps, (source_width, source_height), Q2RTX_PBR_SCALE
    )
    albedo = conformed["albedo"].convert("RGBA")
    base = pack_base(albedo, conformed["roughness"])
    normal = pack_normal(conformed["normal"], conformed["metalness"], albedo)
    if MATERIAL_SPECS[name].emissive:
        emissive = emissive_from_albedo(name, albedo)
    else:
        emissive = Image.new("RGBA", logical_size, (0, 0, 0, 0))
    return (
        tile_to_array(base),
        tile_to_array(normal),
        emissive_to_array(emissive),
        logical_size,
    )


def build_ui_atlas(fonts_dir: pathlib.Path, output_dir: pathlib.Path) -> None:
    atlas = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
    sources = (
        (fonts_dir / "ascii_font" / "ascii_font_green_black_atlas_v2.png", (0, 0), True),
        (fonts_dir / "health_digits.png", (0, 128), False),
        (fonts_dir / "ammo_digits.png", (0, 144), False),
    )
    for path, position, mask in sources:
        if not path.is_file():
            raise FileNotFoundError(f"required UI atlas is missing: {path}")
        image = Image.open(path).convert("RGBA")
        if mask:
            pixels = []
            for red, green, blue, alpha in image.getdata():
                if alpha and (red or green or blue):
                    pixels.append((255, 255, 255, alpha))
                else:
                    pixels.append((0, 0, 0, alpha))
            image.putdata(pixels)
        atlas.alpha_composite(image, position)
    (output_dir / "ui_atlas.rgba").write_bytes(atlas.tobytes())


def build_blue_noise(output_dir: pathlib.Path) -> None:
    """Stage Q2RTX textures.c:load_blue_noise's exact CC0 R16 array."""
    expected_size = (
        BLUE_NOISE_SIZE
        * BLUE_NOISE_SIZE
        * BLUE_NOISE_LAYERS
        * BLUE_NOISE_BYTES_PER_SAMPLE
    )
    if not BLUE_NOISE_SOURCE.is_file():
        raise FileNotFoundError(
            f"required Q2RTX blue-noise array is missing: {BLUE_NOISE_SOURCE}"
        )
    source = BLUE_NOISE_SOURCE.read_bytes()
    if len(source) != expected_size:
        raise ValueError(
            f"Q2RTX blue-noise array has {len(source)} bytes, expected {expected_size}"
        )
    digest = hashlib.sha256(source).hexdigest()
    if digest != BLUE_NOISE_SHA256:
        raise ValueError(
            f"Q2RTX blue-noise array checksum is {digest}, expected {BLUE_NOISE_SHA256}"
        )
    (output_dir / "blue_noise.r16").write_bytes(source)


def build(
    source_dir: pathlib.Path,
    fonts_dir: pathlib.Path,
    floor_path: pathlib.Path,
    floor_remap_path: pathlib.Path,
    display_palette_path: pathlib.Path,
    output_dir: pathlib.Path,
) -> None:
    if output_dir.exists():
        shutil.rmtree(output_dir)
    output_dir.mkdir(parents=True)
    manifest = [
        "# AB3D2 native RTX PBR material package v7",
        f"texture_size={TEXTURE_WIDTH}x{TEXTURE_HEIGHT}",
        "# source_emissive=layer,name,map,colour-space,emissive-factor,"
        "logical-width,logical-height",
        f"source_emissive={SOURCE_EMISSIVE_LAYER},{SOURCE_EMISSIVE_NAME},"
        f"{SOURCE_EMISSIVE_LAYER:02d}_emissive.rgba,srgb,"
        f"{SOURCE_EMISSIVE_FACTOR:.2f},64,64",
        "# material=layer,name,base-map,base-colour-space,roughness-map,"
        "roughness-channel,normal-map,normal-colour-space,normal-scale,"
        "metalness-map,metalness-channel,emissive-map,emissive-colour-space,"
        "emissive-factor,base-factor,specular-factor,material-kind,"
        "logical-width,logical-height",
    ]
    for name, spec in sorted(
        MATERIAL_SPECS.items(), key=lambda item: item[1].layer
    ):
        layer = spec.layer
        source = source_dir / f"{name}.png"
        if not source.is_file():
            raise FileNotFoundError(f"required PBR sheet is missing: {source}")
        base, normal, emissive, logical_size = packed_maps(
            split_sheet(source), name, spec.source_size
        )
        (output_dir / f"{layer:02d}_base.rgba").write_bytes(base)
        (output_dir / f"{layer:02d}_normal.rgba").write_bytes(normal)
        (output_dir / f"{layer:02d}_emissive.rgba").write_bytes(emissive)
        specular_factor, base_factor = material_factors(name)
        emissive_factor = 200.0 if spec.emissive else 0.0
        material_kind = "light" if spec.emissive else "regular"
        base_map = f"{layer:02d}_base.rgba"
        normal_map = f"{layer:02d}_normal.rgba"
        emissive_map = f"{layer:02d}_emissive.rgba"
        manifest.append(
            f"material={layer},{name},{base_map},srgb,{base_map},a,"
            f"{normal_map},linear,0.60,{normal_map},a,{emissive_map},srgb,"
            f"{emissive_factor:.2f},{base_factor:.2f},"
            f"{specular_factor:.2f},{material_kind},"
            f"{logical_size[0]},{logical_size[1]}"
        )
    source_emissive = source_floor_emissive(
        floor_path, floor_remap_path, display_palette_path
    )
    (output_dir / f"{SOURCE_EMISSIVE_LAYER:02d}_emissive.rgba").write_bytes(
        emissive_to_array(source_emissive)
    )
    build_ui_atlas(fonts_dir, output_dir)
    build_blue_noise(output_dir)
    manifest.append(
        f"blue_noise=blue_noise.r16,{BLUE_NOISE_SIZE},{BLUE_NOISE_SIZE},"
        f"{BLUE_NOISE_LAYERS},linear"
    )
    manifest.append("ui_atlas=ui_atlas.rgba,256,256")
    (output_dir / "manifest.txt").write_text("\n".join(manifest) + "\n", encoding="ascii")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-dir", type=pathlib.Path, required=True)
    parser.add_argument("--fonts-dir", type=pathlib.Path, required=True)
    parser.add_argument("--floor-source", type=pathlib.Path, required=True)
    parser.add_argument("--floor-remap", type=pathlib.Path, required=True)
    parser.add_argument("--display-palette", type=pathlib.Path, required=True)
    parser.add_argument("--output-dir", type=pathlib.Path, required=True)
    args = parser.parse_args()
    build(
        args.source_dir,
        args.fonts_dir,
        args.floor_source,
        args.floor_remap,
        args.display_palette,
        args.output_dir,
    )
    print(f"Built native RTX material package in {args.output_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
