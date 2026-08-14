#!/usr/bin/env python3
"""Regression coverage for the hand-authored AB3D2 PBR sheet pipeline."""

from __future__ import annotations

import hashlib
import os
import pathlib
import shutil
import tempfile
import unittest

from PIL import Image, ImageDraw

import build_native_rtx_materials as native
import build_q2rtx_pbr_from_sheets as sheets


MODULE_ROOT = pathlib.Path(__file__).resolve().parents[1]
REPO_ROOT = pathlib.Path(
    os.environ.get("AB3D2_HOST_ROOT", MODULE_ROOT.parent / "alienbreed3d2")
).resolve()
FLOOR_SOURCE = REPO_ROOT / "amiga" / "media" / "includes" / "floortile"
FLOOR_REMAP = (
    REPO_ROOT / "amiga" / "media" / "includes" / "newtexturemaps.pal"
)
DISPLAY_PALETTE = REPO_ROOT / "amiga" / "media" / "includes" / "256pal"


class PbrSheetSplitTests(unittest.TestCase):
    def test_dark_channels_share_bright_panel_bounds(self) -> None:
        image = Image.new("RGB", (200, 240), (0, 0, 0))
        draw = ImageDraw.Draw(image)
        # The top row deliberately crosses the arithmetic image midpoint. The
        # dark maps contain real black border texels which must not be cropped.
        draw.rectangle((10, 15, 94, 124), fill=(5, 5, 5))
        draw.rectangle((105, 15, 189, 124), fill=(128, 128, 255))
        draw.rectangle((10, 145, 94, 214), fill=(3, 3, 3))
        draw.rectangle((105, 145, 189, 214), fill=(110, 110, 110))
        draw.line((50, 15, 50, 124), fill=(230, 20, 20), width=2)
        draw.line((55, 145, 55, 214), fill=(230, 230, 230), width=2)

        maps = sheets.split_2x2(image)

        self.assertEqual(maps["albedo"].size, (85, 110))
        self.assertEqual(maps["normal"].size, (85, 110))
        self.assertEqual(maps["metalness"].size, (85, 70))
        self.assertEqual(maps["roughness"].size, (85, 70))
        self.assertEqual(maps["albedo"].getpixel((0, 0)), (5, 5, 5))
        self.assertEqual(maps["albedo"].getpixel((84, 109)), (5, 5, 5))
        self.assertEqual(maps["metalness"].getpixel((0, 0)), (3, 3, 3))

    def test_committed_sheets_keep_registered_panel_extents(self) -> None:
        expected = {
            "brownspeakers": {
                "albedo": (702, 547),
                "normal": (702, 547),
                "metalness": (702, 436),
                "roughness": (702, 436),
            },
            "floor_0201": {
                "albedo": (586, 567),
                "normal": (586, 567),
                "metalness": (586, 567),
                "roughness": (586, 567),
            },
            "rocky": {
                "albedo": (860, 378),
                "normal": (860, 378),
                "metalness": (860, 377),
                "roughness": (860, 377),
            },
            "technolights": {
                "albedo": (730, 466),
                "normal": (730, 466),
                "metalness": (730, 459),
                "roughness": (730, 459),
            },
        }
        for name, expected_sizes in expected.items():
            with self.subTest(material=name):
                maps = sheets.split_sheet(
                    REPO_ROOT / "textures_pbr" / f"{name}.png"
                )
                self.assertEqual(
                    {key: value.size for key, value in maps.items()},
                    expected_sizes,
                )


class NativeMaterialBuildTests(unittest.TestCase):
    def test_emissive_mask_preserves_all_authored_light_colours(self) -> None:
        albedo = Image.new("RGBA", (5, 1))
        albedo.putdata(
            [
                (220, 30, 20, 255),
                (30, 220, 20, 255),
                (20, 30, 220, 255),
                (220, 220, 220, 255),
                (40, 40, 40, 255),
            ]
        )

        emissive = sheets.emissive_from_albedo("technolights", albedo)

        self.assertTrue(
            all(max(emissive.getpixel((x, 0))[:3]) > 0 for x in range(4))
        )
        self.assertEqual(emissive.getpixel((4, 0))[:3], (0, 0, 0))

        floor = Image.new("RGBA", (2, 1))
        floor.putdata([(60, 60, 60, 255), (40, 40, 40, 255)])
        floor_emissive = sheets.emissive_from_albedo("floor_0101", floor)
        self.assertNotEqual(floor_emissive.getpixel((0, 0))[:3], (0, 0, 0))
        self.assertEqual(floor_emissive.getpixel((1, 0))[:3], (0, 0, 0))

    def test_source_slot_and_aspect_catalog(self) -> None:
        self.assertEqual(native.MATERIAL_SPECS["brownpipes"].layer, 1)
        self.assertEqual(native.MATERIAL_SPECS["technolights"].layer, 6)
        self.assertTrue(native.MATERIAL_SPECS["technolights"].emissive)
        self.assertEqual(native.MATERIAL_SPECS["floor_0201"].layer, 25)
        self.assertEqual(native.MATERIAL_SPECS["floor_0201"].source_size, (64, 64))
        self.assertEqual(native.MATERIAL_SPECS["gieger"].source_size, (642, 128))
        self.assertEqual(native.MATERIAL_SPECS["rocky"].source_size, (513, 128))
        expected_walls = {
            1: ("brownpipes", (258, 128)),
            2: ("hullmetal", (258, 128)),
            3: ("technotritile", (258, 128)),
            4: ("brownspeakers", (129, 128)),
            5: ("chevrondoor", (129, 128)),
            6: ("technolights", (258, 128)),
            7: ("redhullmetal", (129, 128)),
            8: ("alienredwall", (258, 128)),
            9: ("gieger", (642, 128)),
            10: ("rocky", (513, 128)),
            11: ("steampunk", (513, 128)),
        }
        for layer, (name, size) in expected_walls.items():
            self.assertEqual(native.MATERIAL_SPECS[name].layer, layer)
            self.assertEqual(native.MATERIAL_SPECS[name].source_size, size)

    def test_packed_maps_are_complete_and_channel_packed(self) -> None:
        maps = sheets.split_sheet(REPO_ROOT / "textures_pbr" / "rocky.png")
        base, normal, emissive, logical_size = native.packed_maps(
            maps, "rocky", native.MATERIAL_SPECS["rocky"].source_size
        )
        expected_size = native.TEXTURE_WIDTH * native.TEXTURE_HEIGHT * 4
        self.assertEqual(len(base), expected_size)
        self.assertEqual(len(normal), expected_size)
        self.assertEqual(len(emissive), expected_size)
        self.assertGreater(len(set(base[3::4])), 16)
        self.assertGreater(len(set(normal[3::4])), 16)
        self.assertEqual(set(emissive), {0})
        self.assertEqual(logical_size, (2052, 512))

    def test_packed_maps_preserve_declared_colour_spaces(self) -> None:
        maps = {
            "albedo": Image.new("RGB", (8, 8), (128, 64, 32)),
            "normal": Image.new("RGB", (8, 8), (140, 116, 40)),
            "roughness": Image.new("L", (8, 8), 64),
            "metalness": Image.new("L", (8, 8), 192),
        }
        base, normal, emissive, logical_size = native.packed_maps(
            maps, "rocky", native.MATERIAL_SPECS["rocky"].source_size
        )
        self.assertEqual(tuple(base[:4]), (128, 64, 32, 64))
        self.assertEqual(tuple(normal[:4]), (140, 116, 96, 192))
        self.assertEqual(set(emissive), {0})
        self.assertEqual(logical_size, (2052, 512))

    def test_native_array_tiles_are_exact_q2rtx_material_images(self) -> None:
        for name in ("technolights", "floor_0201"):
            with self.subTest(material=name):
                spec = native.MATERIAL_SPECS[name]
                maps = sheets.split_sheet(
                    REPO_ROOT / "textures_pbr" / f"{name}.png"
                )
                base, normal, emissive, logical_size = native.packed_maps(
                    maps, name, spec.source_size
                )
                q2_maps = sheets.conform_maps_to_wal(
                    maps, spec.source_size, native.Q2RTX_PBR_SCALE
                )
                q2_albedo = q2_maps["albedo"].convert("RGBA")
                expected_base = sheets.pack_base(
                    q2_albedo, q2_maps["roughness"]
                )
                expected_normal = sheets.pack_normal(
                    q2_maps["normal"], q2_maps["metalness"], q2_albedo
                )
                expected_emissive = (
                    sheets.emissive_from_albedo(name, q2_albedo)
                    if spec.emissive
                    else Image.new("RGBA", logical_size, (0, 0, 0, 0))
                )
                box = (0, 0, logical_size[0], logical_size[1])

                for packed, expected in (
                    (base, expected_base),
                    (normal, expected_normal),
                ):
                    array_layer = Image.frombytes(
                        "RGBA",
                        (native.TEXTURE_WIDTH, native.TEXTURE_HEIGHT),
                        packed,
                    )
                    self.assertEqual(array_layer.crop(box).tobytes(), expected.tobytes())
                emissive_layer = Image.frombytes(
                    "RGBA",
                    (native.TEXTURE_WIDTH, native.TEXTURE_HEIGHT),
                    emissive,
                )
                expected_array_emissive = expected_emissive.resize(
                    (native.TEXTURE_WIDTH, native.TEXTURE_HEIGHT),
                    Image.Resampling.LANCZOS,
                )
                self.assertEqual(
                    emissive_layer.tobytes(), expected_array_emissive.tobytes()
                )
                if logical_size[0] * 2 <= native.TEXTURE_WIDTH:
                    layer = Image.frombytes(
                        "RGBA",
                        (native.TEXTURE_WIDTH, native.TEXTURE_HEIGHT),
                        base,
                    )
                    repeated = layer.crop(
                        (logical_size[0], 0, logical_size[0] * 2, logical_size[1])
                    )
                    self.assertEqual(repeated.tobytes(), expected_base.tobytes())

    def test_emissive_array_has_content_through_every_runtime_mip(self) -> None:
        spec = native.MATERIAL_SPECS["technolights"]
        maps = sheets.split_sheet(
            REPO_ROOT / "textures_pbr" / "technolights.png"
        )
        _base, _normal, emissive, _logical_size = native.packed_maps(
            maps, "technolights", spec.source_size
        )
        level = Image.frombytes(
            "RGBA", (native.TEXTURE_WIDTH, native.TEXTURE_HEIGHT), emissive
        )

        for mip in range(12):
            with self.subTest(mip=mip, size=level.size):
                self.assertIsNotNone(level.convert("RGB").getbbox())
            if mip != 11:
                level = level.resize(
                    (max(1, level.width // 2), max(1, level.height // 2)),
                    Image.Resampling.BOX,
                )

    def test_source_floor_light_uses_the_authored_panel_mask(self) -> None:
        emissive = native.source_floor_emissive(
            FLOOR_SOURCE, FLOOR_REMAP, DISPLAY_PALETTE
        )
        lit = sum(
            1 for red, green, blue, _alpha in emissive.getdata()
            if red or green or blue
        )

        self.assertEqual(emissive.size, (64, 64))
        self.assertEqual(lit, 3541)
        self.assertEqual(emissive.getpixel((31, 31))[:3], (0, 0, 0))
        self.assertNotEqual(emissive.getpixel((8, 8))[:3], (0, 0, 0))

    def test_missing_declared_sheet_is_a_build_error(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / "source"
            source.mkdir()
            for name in native.MATERIAL_SPECS:
                if name != "technolights":
                    shutil.copy2(
                        REPO_ROOT / "textures_pbr" / f"{name}.png",
                        source / f"{name}.png",
                    )
            with self.assertRaisesRegex(FileNotFoundError, "technolights"):
                native.build(
                    source,
                    REPO_ROOT / "fonts",
                    FLOOR_SOURCE,
                    FLOOR_REMAP,
                    DISPLAY_PALETTE,
                    root / "output",
                )

    def test_manifest_preserves_q2rtx_material_factors(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory)
            native.build(
                REPO_ROOT / "textures_pbr",
                REPO_ROOT / "fonts",
                FLOOR_SOURCE,
                FLOOR_REMAP,
                DISPLAY_PALETTE,
                output,
            )
            manifest = (output / "manifest.txt").read_text(encoding="ascii")
            blue_noise = (output / "blue_noise.r16").read_bytes()
            floor_emissive = (output / "21_emissive.rgba").read_bytes()

        self.assertIn("package v7", manifest)
        self.assertIn("texture_size=2568x512", manifest)
        self.assertIn(
            "source_emissive=21,floor_0101,21_emissive.rgba,srgb,"
            "200.00,64,64",
            manifest,
        )
        self.assertGreater(sum(floor_emissive[0::4]), 0)
        self.assertIn(0, floor_emissive[0::4])
        self.assertIn(
            "material=6,technolights,06_base.rgba,srgb,06_base.rgba,a,"
            "06_normal.rgba,linear,0.60,06_normal.rgba,a,"
            "06_emissive.rgba,srgb,200.00,1.30,0.65,light,1032,512",
            manifest,
        )
        self.assertIn(
            "blue_noise=blue_noise.r16,256,256,512,linear", manifest
        )
        self.assertEqual(len(blue_noise), 256 * 256 * 512 * 2)
        self.assertEqual(
            hashlib.sha256(blue_noise).hexdigest(),
            native.BLUE_NOISE_SHA256,
        )
        self.assertIn(
            "material=25,floor_0201,25_base.rgba,srgb,25_base.rgba,a,"
            "25_normal.rgba,linear,0.60,25_normal.rgba,a,"
            "25_emissive.rgba,srgb,0.00,1.40,0.15,regular,256,256",
            manifest,
        )


if __name__ == "__main__":
    unittest.main()
