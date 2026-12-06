"""
Build the station update package downloaded by the radio from Settings.
Run this after build_stations.py. No firmware flashing is required.

Publish the same package at both paths:
  docs/stations/       current English endpoint for new firmware
  docs/emisoras/       legacy endpoint kept for already-flashed radios

The package contains one "RM1" header line, followed by one
"path<TAB>size" line and the corresponding bytes for each file.

If the package format changes, update update_esp32.cpp as well.

Usage:
  python tools/build_station_package.py
"""
import zlib
from datetime import date
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA_DIR = ROOT / "data"
OUTPUT_DIRS = [ROOT / "docs" / "stations", ROOT / "docs" / "emisoras"]


def package_files():
    """Return the station index, country files and search data."""
    country_files = sorted(
        path for path in (DATA_DIR / "emisoras").iterdir()
        if path.name != "indice.json"
    )
    return country_files + [DATA_DIR / "buscar.txt"]


def main():
    package = bytearray(b"RM1\n")
    files = package_files()

    for file_path in files:
        file_data = file_path.read_bytes()
        relative_path = file_path.relative_to(DATA_DIR).as_posix()
        package += f"{relative_path}\t{len(file_data)}\n".encode("ascii") + file_data

    checksum = zlib.crc32(package)
    version_text = f"{checksum:08x} {len(package)} {date.today().isoformat()}\n"

    for output_dir in OUTPUT_DIRS:
        output_dir.mkdir(parents=True, exist_ok=True)
        (output_dir / "emisoras.pack").write_bytes(package)
        (output_dir / "version.txt").write_text(
            version_text, encoding="ascii", newline="\n"
        )

    print(f"{len(files)} files, {len(package) / 1024:.0f} KB: {version_text.strip()}")


if __name__ == "__main__":
    main()
