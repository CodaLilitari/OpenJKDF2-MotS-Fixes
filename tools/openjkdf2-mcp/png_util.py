"""Bounded PPM and Indy BMP readers, PNG encoder and header validator."""
from __future__ import annotations

import base64
import hashlib
import os
from pathlib import Path
import re
import stat
import struct
import uuid
import zlib
from typing import Any

MAX_WIDTH = 4096
MAX_HEIGHT = 2160
MAX_PPM_BYTES = MAX_WIDTH * MAX_HEIGHT * 3 + 4096
MAX_PNG_BYTES = 16 * 1024 * 1024
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


class ImageError(ValueError):
    """Raised when an input image is malformed or exceeds bounds."""


def parse_indy_bmp(data: bytes) -> tuple[int, int, bytes]:
    """Read the 24-bit, uncompressed, bottom-up BMP written by the Indy game module."""
    if len(data) < 54 or data[:2] != b"BM":
        raise ImageError("Missing Indy BMP header")
    size, reserved, offset, dib, width, height, planes, bpp, compression, declared = struct.unpack_from(
        "<IIIIiiHHII", data, 2)
    if (size != len(data) or reserved or offset != 54 or dib != 40 or planes != 1 or bpp != 24
            or compression or not 1 <= width <= MAX_WIDTH or not 1 <= height <= MAX_HEIGHT):
        raise ImageError("Unsupported Indy BMP layout")
    stride = (width * 3 + 3) & ~3
    if size != offset + height * stride or declared not in (0, height * stride):
        raise ImageError("Inconsistent Indy BMP pixel size")
    rgb = bytearray(width * height * 3)
    for y in range(height):
        start = offset + (height - 1 - y) * stride
        row = data[start:start + width * 3]
        dst = y * width * 3
        for channel in range(3):
            rgb[dst + channel:dst + width * 3:3] = row[2 - channel::3]
    return width, height, bytes(rgb)


def parse_ppm(data: bytes) -> tuple[int, int, bytes]:
    """Parse a binary P6 RGB8 PPM into (width, height, raw_rgb_bytes)."""
    position = 0
    whitespace = b" \t\r\n\v\f"
    length = len(data)

    def token() -> bytes:
        nonlocal position
        while position < length:
            if position >= 4096:
                raise ImageError("PPM header exceeds 4096-byte limit")
            if data[position] in whitespace:
                position += 1
            elif data[position] == 35:  # '#'
                end = data.find(b"\n", position, 4096)
                if end == -1:
                    raise ImageError("Unterminated PPM header comment")
                position = end + 1
            else:
                break
        start = position
        while position < length and data[position] not in whitespace + b"#":
            position += 1
            if position >= 4096:
                raise ImageError("PPM header exceeds 4096-byte limit")
        if position == start:
            raise ImageError("Incomplete PPM header")
        return data[start:position]

    if token() != b"P6":
        raise ImageError("Capture must be a binary P6 RGB PPM")
    dims = (token(), token(), token())
    if not all(re.fullmatch(rb"[0-9]+", item) for item in dims):
        raise ImageError("Invalid PPM dimensions or sample range")
    width, height, maximum = (int(item) for item in dims)
    if not 1 <= width <= MAX_WIDTH or not 1 <= height <= MAX_HEIGHT or maximum != 255:
        raise ImageError("PPM dimensions or sample range exceed supported bounds")
    if position >= length or data[position] not in whitespace:
        raise ImageError("PPM raster is missing its header separator")

    expected = width * height * 3
    if data[position:position + 2] == b"\r\n" and length - position - 2 == expected:
        position += 2
    else:
        position += 1
    pixels = data[position:]
    if len(pixels) != expected:
        raise ImageError(f"PPM pixel payload mismatch: got {len(pixels)} bytes, expected {expected}")
    return width, height, pixels


def encode_png(width: int, height: int, rgb_pixels: bytes) -> bytes:
    """Encode top-down RGB8 pixels into a valid PNG byte stream using stdlib zlib."""
    if not 1 <= width <= MAX_WIDTH or not 1 <= height <= MAX_HEIGHT:
        raise ImageError("PNG dimensions exceed supported bounds")
    expected = width * height * 3
    if len(rgb_pixels) != expected:
        raise ImageError("RGB pixel buffer length does not match width * height * 3")

    def chunk(kind: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(kind + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", crc)

    compressor = zlib.compressobj(level=6)
    compressed = bytearray()
    row_bytes = width * 3
    for offset in range(0, expected, row_bytes):
        compressed.extend(compressor.compress(b"\x00" + rgb_pixels[offset:offset + row_bytes]))
    compressed.extend(compressor.flush())

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    return PNG_SIGNATURE + chunk(b"IHDR", ihdr) + chunk(b"IDAT", bytes(compressed)) + chunk(b"IEND", b"")


def ppm_to_png_bytes(ppm_data: bytes) -> tuple[int, int, bytes]:
    """Convert raw P6 PPM bytes to (width, height, png_bytes)."""
    width, height, pixels = parse_ppm(ppm_data)
    return width, height, encode_png(width, height, pixels)


def _read_regular_image(path: Path, limit: int) -> bytes:
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except OSError as exc:
        raise ImageError(f"Cannot safely open {path.name}: {exc.strerror}") from exc
    with os.fdopen(fd, "rb") as stream:
        info = os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_size > limit:
            raise ImageError(f"Invalid or oversized image file: {path.name}")
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ImageError(f"Image exceeds size limit: {path.name}")
    return data


def _write_atomic_bytes(path: Path, data: bytes) -> None:
    tmp = path.with_name(f".{path.name}.{uuid.uuid4().hex}.tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(tmp, path)
    finally:
        tmp.unlink(missing_ok=True)


def frame_levels(rgb: bytes) -> dict[str, Any]:
    """Measure a validated composed RGB8 frame, including HUD and effects."""
    # A single nonzero pixel can round to a zero mean on a large frame.
    weighted = sum(weight * sum(rgb[i::3]) for i, weight in enumerate((2126, 7152, 722)))
    return {"meanLuma8": round(weighted / (10000 * (len(rgb) // 3)), 3),
            "allBlack": weighted == 0}


def convert_indy_bmp_to_png(bmp_path: Path, png_path: Path) -> dict[str, Any]:
    bmp = _read_regular_image(bmp_path, 54 + MAX_HEIGHT * (3 * MAX_WIDTH + 3))
    width, height, rgb = parse_indy_bmp(bmp)
    png = encode_png(width, height, rgb)
    if len(png) > MAX_PNG_BYTES:
        raise ImageError("Indy screenshot exceeds the PNG size limit")
    _write_atomic_bytes(png_path, png)
    return {"width": width, "height": height, "pngPath": str(png_path), "pngBytes": len(png),
            "bmpSha256": hashlib.sha256(bmp).hexdigest(), "pngSha256": hashlib.sha256(png).hexdigest(),
            "levels": frame_levels(rgb), "_raw_png": png}


def convert_ppm_file_to_png(ppm_path: Path, png_path: Path, *, levels: bool = False) -> dict[str, Any]:
    """Read a P6 PPM safely, convert to PNG atomically, and return metadata + raw PNG bytes."""
    ppm_bytes = _read_regular_image(ppm_path, MAX_PPM_BYTES)
    width, height, rgb = parse_ppm(ppm_bytes)
    png_bytes = encode_png(width, height, rgb)
    _write_atomic_bytes(png_path, png_bytes)
    return {
        "width": width,
        "height": height,
        "ppmPath": str(ppm_path),
        "pngPath": str(png_path),
        "ppmSha256": hashlib.sha256(ppm_bytes).hexdigest(),
        "pngSha256": hashlib.sha256(png_bytes).hexdigest(),
        "pngBytes": len(png_bytes),
        "_raw_png": png_bytes,
        **({"levels": frame_levels(rgb)} if levels else {}),
    }


def inspect_png_bytes(png_bytes: bytes) -> dict[str, Any]:
    """Validate PNG signature and IHDR header without external image libraries."""
    if len(png_bytes) < 33 or not png_bytes.startswith(PNG_SIGNATURE):
        raise ImageError("Invalid PNG signature")
    chunk_len, chunk_type = struct.unpack(">I4s", png_bytes[8:16])
    if chunk_type != b"IHDR" or chunk_len != 13:
        raise ImageError("Missing or malformed PNG IHDR chunk")
    ihdr_payload = png_bytes[16:29]
    stored_crc = struct.unpack(">I", png_bytes[29:33])[0]
    computed_crc = zlib.crc32(b"IHDR" + ihdr_payload) & 0xFFFFFFFF
    if stored_crc != computed_crc:
        raise ImageError("PNG IHDR CRC mismatch")
    width, height, bit_depth, color_type, compression, filter_method, interlace = struct.unpack(
        ">IIBBBBB", ihdr_payload
    )
    if not 1 <= width <= MAX_WIDTH or not 1 <= height <= MAX_HEIGHT:
        raise ImageError("PNG dimensions out of bounds")
    return {
        "width": width,
        "height": height,
        "bitDepth": bit_depth,
        "colorType": color_type,
        "compression": compression,
        "filterMethod": filter_method,
        "interlace": interlace,
        "bytes": len(png_bytes),
        "sha256": hashlib.sha256(png_bytes).hexdigest(),
    }


def inspect_png_file(png_path: Path) -> tuple[dict[str, Any], bytes]:
    """Safely read and inspect a PNG file, returning (metadata, raw_bytes)."""
    png_bytes = _read_regular_image(png_path, MAX_PNG_BYTES)
    meta = inspect_png_bytes(png_bytes)
    meta["path"] = str(png_path)
    return meta, png_bytes


def encode_base64_png(png_bytes: bytes) -> str:
    if len(png_bytes) > MAX_PNG_BYTES:
        raise ImageError("PNG exceeds base64 inline size limit")
    return base64.b64encode(png_bytes).decode("ascii")
