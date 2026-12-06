"""
build_release.py — Prepare firmware images for the ESP Web Tools installer.

For each board:
  1. Build firmware and filesystem images with PlatformIO.
  2. Export each flash image at its own address, preserving the NVS partition
     so reinstalling firmware does not erase user settings.
  3. Write the manifest consumed by ESP Web Tools.

Output (published from docs/):
  docs/firmware/radio-mundial-<board>-<image>.bin
  docs/firmware/manifest-<board>.json

Requirements: PlatformIO (pio) and esptool (python -m pip install esptool).

Usage:
  python tools/build_release.py            all boards
  python tools/build_release.py fnk0104    one board
"""

import csv
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTPUT_DIR = ROOT / "docs" / "firmware"
BOOT_APP0_PATH = (
    Path.home()
    / ".platformio"
    / "packages"
    / "framework-arduinoespressif32"
    / "tools"
    / "partitions"
    / "boot_app0.bin"
)

BOARDS = {
    "fnk0104": {
        "name": 'Freenove FNK0104 (ESP32-S3, 2.8")',
        "chip": "esp32s3",
        "chip_family": "ESP32-S3",
        "partition_table": "partitions_16mb.csv",
        "flash_size": "16MB",
        "flash_mode": "dio",
        "flash_frequency": "80m",
        "bootloader_offset": 0x0,
    },
}


def firmware_version():
    """Generate one version shared by the firmware and installer manifest."""
    text = (ROOT / "include" / "brand.h").read_text(encoding="utf-8")
    base = re.search(r'BRAND_BASE_VERSION\s+"v?([^"]+)"', text).group(1)
    build_number = os.environ.get("GITHUB_RUN_NUMBER") or os.environ.get("RADIO_BUILD_NUMBER") or "local"
    if not re.fullmatch(r"[A-Za-z0-9.-]+", build_number):
        raise ValueError(f"Invalid build number: {build_number!r}")
    version = f"v{base}_M{build_number}"
    generated = ROOT / "include" / "build_version.h"
    generated.write_text(
        "#pragma once\n"
        f'#define BRAND_VERSION "{version}"\n',
        encoding="utf-8",
    )
    print(f"Generated firmware version: {version}")
    return version


def run_command(command):
    print("  $", " ".join(str(item) for item in command))
    subprocess.run(command, check=True, cwd=ROOT)


def read_partition_table(filename):
    """Return {partition_name: (offset, size)} from a partition-table CSV."""
    result = {}
    with open(ROOT / filename, encoding="utf-8") as file:
        for row in csv.reader(line for line in file if line.strip() and not line.startswith("#")):
            name, _, _, offset, size = [column.strip() for column in row[:5]]
            result[name] = (int(offset, 0), int(size, 0))
    return result


def prepare_board(board_id, config, version):
    print(f"\n== {config['name']} ({board_id}) ==")
    run_command(["pio", "run", "-e", board_id])
    run_command(["pio", "run", "-e", board_id, "-t", "buildfs"])

    build_dir = ROOT / ".pio" / "build" / board_id
    partitions = read_partition_table(config["partition_table"])
    app_offset = partitions["app0"][0]
    filesystem_offset = partitions["spiffs"][0]
    otadata_offset = partitions["otadata"][0]

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    legacy_image = OUTPUT_DIR / f"radio-mundial-{board_id}.bin"
    if legacy_image.exists():
        legacy_image.unlink()

    images = [
        ("bootloader", config["bootloader_offset"], build_dir / "bootloader.bin"),
        ("partitions", 0x8000, build_dir / "partitions.bin"),
        ("otadata", otadata_offset, BOOT_APP0_PATH),
        ("firmware", app_offset, build_dir / "firmware.bin"),
        ("filesystem", filesystem_offset, build_dir / "littlefs.bin"),
    ]

    parts = []
    for image_name, offset, source in images:
        destination = OUTPUT_DIR / f"radio-mundial-{board_id}-{image_name}.bin"
        if image_name == "bootloader":
            # merge-bin writes flash mode, frequency, size and the SHA digest
            # into the boot header, matching PlatformIO's normal upload process.
            run_command([
                sys.executable, "-m", "esptool", "--chip", config["chip"],
                "merge-bin", "-o", destination,
                "--flash-mode", config["flash_mode"],
                "--flash-freq", config["flash_frequency"],
                "--flash-size", config["flash_size"],
                hex(offset), source,
            ])
        else:
            destination.write_bytes(source.read_bytes())

        parts.append({"path": destination.name, "offset": offset})
        print(f"  {hex(offset):>9}  {destination.name} ({destination.stat().st_size / 1024:.0f} KB)")

    nvs_start, nvs_size = partitions["nvs"]
    nvs_end = nvs_start + nvs_size
    assert all(
        not (
            part["offset"] < nvs_end
            and part["offset"] + (OUTPUT_DIR / part["path"]).stat().st_size > nvs_start
        )
        for part in parts
    ), "A firmware image overlaps the NVS partition."

    manifest = {
        "name": "Radio Mundial",
        "version": version,
        "new_install_prompt_erase": True,
        "new_install_improv_wait_time": 15,
        "builds": [{
            "chipFamily": config["chip_family"],
            "parts": parts,
        }],
    }
    (OUTPUT_DIR / f"manifest-{board_id}.json").write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False),
        encoding="utf-8",
    )


def main():
    selected_boards = sys.argv[1:] or list(BOARDS)
    version = firmware_version()
    print(f"Radio Mundial {version}")
    for board_id in selected_boards:
        if board_id not in BOARDS:
            sys.exit(f"Unknown board: {board_id} (available: {', '.join(BOARDS)})")
        prepare_board(board_id, BOARDS[board_id], version)


if __name__ == "__main__":
    main()
