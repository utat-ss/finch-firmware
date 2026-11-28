# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

# Sign a Zephyr zephyr.bin for MCUboot on the OBC, for upload with csptool.py.
#
# The image must be built with CONFIG_BOOTLOADER_MCUBOOT=y so it is linked to run from slot0.
# Builds of apps/obc with --sysbuild already produce zephyr.signed.bin and don't need this.
#
# Usage:
#   python sign_image.py build-blinky/zephyr/zephyr.bin [--version 0.2.0+0] [--key finch.pem] [-o out.bin]

import argparse
import struct
import subprocess
import sys
from pathlib import Path

# Must match the partitions in boards/obc/obc.dts and the header size MCUboot expects.
SLOT0_ADDR = 0x08008000
SLOT_SIZE = 96 * 1024
HEADER_SIZE = 0x200
FLASH_WRITE_ALIGN = 8

MCUBOOT_IMAGE_MAGIC = 0x96F3B83D

# This script lives in <west topdir>/finch-firmware/tool, MCUboot in <west topdir>/bootloader/mcuboot.
MCUBOOT_DIR = Path(__file__).resolve().parents[2] / "bootloader" / "mcuboot"
IMGTOOL = MCUBOOT_DIR / "scripts" / "imgtool.py"
DEV_KEY = MCUBOOT_DIR / "root-ec-p256.pem"


def check_image(image: bytes) -> str | None:
    if len(image) < HEADER_SIZE + 8:
        return "image is too small to be a Zephyr binary"
    if struct.unpack_from("<I", image)[0] == MCUBOOT_IMAGE_MAGIC:
        return "image is already signed"
    if any(image[:HEADER_SIZE]):
        return f"image doesn't start with {HEADER_SIZE:#x} bytes of header padding, rebuild with CONFIG_BOOTLOADER_MCUBOOT=y"

    # The vector table follows the header; its second word is the reset handler address.
    reset_handler = struct.unpack_from("<I", image, HEADER_SIZE + 4)[0] & ~1
    if not SLOT0_ADDR + HEADER_SIZE <= reset_handler < SLOT0_ADDR + SLOT_SIZE:
        return f"reset handler {reset_handler:#010x} is outside slot0, the image is not linked for the OBC's slot0"
    return None


def run_imgtool(*args: str) -> bool:
    try:
        return subprocess.run([sys.executable, str(IMGTOOL), *args]).returncode == 0
    except FileNotFoundError:
        return False


def main() -> int:
    parser = argparse.ArgumentParser(description="Sign a zephyr.bin for MCUboot on the OBC")
    parser.add_argument("image", type=Path, help="unsigned zephyr.bin")
    parser.add_argument("--version", default="0.0.0+0", help="image version, major.minor.revision+build (default: 0.0.0+0)")
    parser.add_argument("--key", type=Path, default=DEV_KEY, help="signing key that MCUboot was built with (default: MCUboot development key)")
    parser.add_argument("-o", "--output", type=Path, help="signed image (default: <image>.signed.bin)")
    args = parser.parse_args()

    output = args.output or args.image.with_suffix(".signed.bin")

    if not IMGTOOL.is_file():
        print(f"{IMGTOOL} not found, run west update to fetch MCUboot", file=sys.stderr)
        return 1
    if not args.key.is_file():
        print(f"{args.key} not found", file=sys.stderr)
        return 1

    error = check_image(args.image.read_bytes())
    if error:
        print(f"{args.image}: {error}", file=sys.stderr)
        return 1

    signed = run_imgtool(
        "sign",
        "--version", args.version,
        "--header-size", hex(HEADER_SIZE),
        "--slot-size", str(SLOT_SIZE),
        "--align", str(FLASH_WRITE_ALIGN),
        "--key", str(args.key),
        str(args.image), str(output),
    )
    if not signed or not run_imgtool("verify", "--key", str(args.key), str(output)):
        print("Signing failed. If imgtool can't import a module, run "
              f"pip install -r {MCUBOOT_DIR / 'scripts' / 'requirements.txt'}", file=sys.stderr)
        return 1

    print(f"Signed image: {output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
