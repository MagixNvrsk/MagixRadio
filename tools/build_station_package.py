"""
Build the station package downloaded by the radio from Settings, without
flashing firmware. Run this after build_stations.py.

Output (published by GitHub Pages from docs/):
  docs/emisoras/emisoras.pack   all station files combined into one package
  docs/emisoras/version.txt     checksum, size and date

Package format (if changed, update actualizar_esp32.cpp as well):
  one "RM1" line; then, for each file, a "path<TAB>size" line followed by its bytes.

Usage:
  python tools/build_station_package.py
"""
import zlib
from datetime import date
from pathlib import Path

RAIZ = Path(__file__).resolve().parent.parent
DATA = RAIZ / "data"
SALIDA = RAIZ / "docs" / "emisoras"


def archivos():
    """Return the files required by the radio: the index, each country and search data."""
    lista = sorted(p for p in (DATA / "emisoras").iterdir() if p.name != "indice.json")
    return lista + [DATA / "buscar.txt"]


def main():
    paquete = bytearray(b"RM1\n")
    for archivo in archivos():
        datos = archivo.read_bytes()
        ruta = archivo.relative_to(DATA).as_posix()
        paquete += f"{ruta}\t{len(datos)}\n".encode("ascii") + datos

    SALIDA.mkdir(exist_ok=True)
    (SALIDA / "emisoras.pack").write_bytes(paquete)
    suma = zlib.crc32(paquete)
    version = f"{suma:08x} {len(paquete)} {date.today().isoformat()}\n"
    (SALIDA / "version.txt").write_text(version, encoding="ascii", newline="\n")
    print(f"{len(archivos())} files, {len(paquete) / 1024:.0f} KB: {version.strip()}")


if __name__ == "__main__":
    main()
