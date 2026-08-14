#!/usr/bin/env python3
"""Extract Q2RTX's CC0 16-bit blue-noise texture array from blue_noise.pkz."""

from __future__ import annotations

import argparse
import pathlib
import struct
import zlib
import zipfile


PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
BLUE_NOISE_RESOLUTION = 256
BLUE_NOISE_IMAGES = 128
BLUE_NOISE_CHANNELS = 4


def paeth(left: int, above: int, upper_left: int) -> int:
    prediction = left + above - upper_left
    left_distance = abs(prediction - left)
    above_distance = abs(prediction - above)
    upper_left_distance = abs(prediction - upper_left)
    if left_distance <= above_distance and left_distance <= upper_left_distance:
        return left
    if above_distance <= upper_left_distance:
        return above
    return upper_left


def decode_rgba16_png(data: bytes) -> bytes:
    """Return unfiltered big-endian RGBA16 scanline data."""
    if not data.startswith(PNG_SIGNATURE):
        raise ValueError("Q2RTX blue-noise member is not a PNG")
    cursor = len(PNG_SIGNATURE)
    compressed = bytearray()
    width = height = bit_depth = color_type = interlace = None
    while cursor + 12 <= len(data):
        length = struct.unpack_from(">I", data, cursor)[0]
        kind = data[cursor + 4 : cursor + 8]
        payload_start = cursor + 8
        payload_end = payload_start + length
        if payload_end + 4 > len(data):
            raise ValueError("Q2RTX blue-noise PNG chunk is truncated")
        payload = data[payload_start:payload_end]
        if kind == b"IHDR":
            width, height, bit_depth, color_type, compression, filtering, interlace = (
                struct.unpack(">IIBBBBB", payload)
            )
            if compression != 0 or filtering != 0:
                raise ValueError("Q2RTX blue-noise PNG uses unsupported compression")
        elif kind == b"IDAT":
            compressed.extend(payload)
        elif kind == b"IEND":
            break
        cursor = payload_end + 4

    if (
        width != BLUE_NOISE_RESOLUTION
        or height != BLUE_NOISE_RESOLUTION
        or bit_depth != 16
        or color_type != 6
        or interlace != 0
    ):
        raise ValueError(
            "Q2RTX blue-noise PNG is not non-interlaced 256x256 RGBA16"
        )
    bytes_per_pixel = 8
    row_bytes = width * bytes_per_pixel
    filtered = zlib.decompress(bytes(compressed))
    expected = height * (row_bytes + 1)
    if len(filtered) != expected:
        raise ValueError("Q2RTX blue-noise PNG has an invalid scanline payload")

    decoded = bytearray(height * row_bytes)
    source = 0
    for y in range(height):
        filter_type = filtered[source]
        source += 1
        row_start = y * row_bytes
        for x in range(row_bytes):
            value = filtered[source + x]
            left = decoded[row_start + x - bytes_per_pixel] if x >= bytes_per_pixel else 0
            above = decoded[row_start + x - row_bytes] if y > 0 else 0
            upper_left = (
                decoded[row_start + x - row_bytes - bytes_per_pixel]
                if y > 0 and x >= bytes_per_pixel
                else 0
            )
            if filter_type == 1:
                value = (value + left) & 0xFF
            elif filter_type == 2:
                value = (value + above) & 0xFF
            elif filter_type == 3:
                value = (value + ((left + above) >> 1)) & 0xFF
            elif filter_type == 4:
                value = (value + paeth(left, above, upper_left)) & 0xFF
            elif filter_type != 0:
                raise ValueError("Q2RTX blue-noise PNG uses an unsupported filter")
            decoded[row_start + x] = value
        source += row_bytes
    return bytes(decoded)


def extract(archive_path: pathlib.Path, output_path: pathlib.Path) -> None:
    layer_size = BLUE_NOISE_RESOLUTION * BLUE_NOISE_RESOLUTION * 2
    output = bytearray(
        layer_size * BLUE_NOISE_IMAGES * BLUE_NOISE_CHANNELS
    )
    with zipfile.ZipFile(archive_path) as archive:
        for image_index in range(BLUE_NOISE_IMAGES):
            member = (
                "blue_noise/256_256/"
                f"HDR_RGBA_{image_index:04d}.png"
            )
            pixels = decode_rgba16_png(archive.read(member))
            for channel in range(BLUE_NOISE_CHANNELS):
                destination = (
                    (image_index * BLUE_NOISE_CHANNELS + channel) * layer_size
                )
                for pixel in range(BLUE_NOISE_RESOLUTION * BLUE_NOISE_RESOLUTION):
                    source = pixel * 8 + channel * 2
                    # PNG is network byte order; Vulkan R16 upload is native LE.
                    output[destination + pixel * 2] = pixels[source + 1]
                    output[destination + pixel * 2 + 1] = pixels[source]
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(output)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("archive", type=pathlib.Path)
    parser.add_argument("output", type=pathlib.Path)
    arguments = parser.parse_args()
    extract(arguments.archive, arguments.output)
    print(f"Extracted Q2RTX blue noise to {arguments.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
