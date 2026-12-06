"""
build_stations.py — Generate the Radio Mundial station database.

Download stations from the public radio-browser.info API (no API key),
filter them for ESP32 playback, and generate:

  data/emisoras/XX.json      stations for each country (XX = código ISO del país)
  data/emisoras/indice.json  station count for each country
  data/buscar.txt            search index: one station per line with
                             country, position, genres and name (ver más abajo)

Filtros: códec MP3, AAC o AAC+; bitrate <= 192 kbps (o desconocido);
última comprobación de radio-browser correcta; sin HLS ni listas de
playback; remove duplicates; sort by popularity (clicks and votes);
store at most --max stations per country.

Los nombres se pasan a caracteres que tienen nuestras fuentes (Latin-1):
los de otros alfabetos se transliteran («Радио Рекорд» -> «Radio Rekord»).

Uso:
  python tools/build_stations.py              genera la base
  python tools/build_stations.py --probar     also test each station with
                                              ffprobe y como las pide la placa, y
                                              descarta las que fallan (10-20 minutos)
  python tools/build_stations.py --max 20     a different per-country limit
  python tools/build_stations.py --destino sd --max 100 --probar
                                              large database for the SD card
                                              (se guarda en sd/radio/)
"""

import argparse
import json
import random
import re
import shutil
import ssl
import subprocess
import sys
import time
import http.client
import unicodedata
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from anyascii import anyascii

# ---------------------------------------------------------------------------
# Paths and settings
# ---------------------------------------------------------------------------
RAIZ = Path(__file__).resolve().parent.parent
CACHE = RAIZ / "tools" / "cache"
DATA = RAIZ / "data"
# Output destinations: internal storage (data/) or SD card (sd/radio/)
DESTINOS = {"data": DATA, "sd": RAIZ / "sd" / "radio"}

ARCHIVO_BASE = CACHE / "radio-browser.json"
ARCHIVO_PRUEBAS = CACHE / "pruebas_emisoras.json"

AGENTE = "RadioMundial/0.1 (proyecto maker; github)"
AGENTE_PLACA = "RadioMundial/1.0"  # el mismo que pone tools/pio_audio.py
URL_SERVIDORES = "https://all.api.radio-browser.info/json/servers"

HORAS_CACHE_BASE = 24       # no volver a descargar la base antes de esto
DIAS_CACHE_PRUEBAS = 7      # validez de una prueba con ffprobe
CODECS = {"MP3", "AAC", "AAC+"}
BITRATE_MAX = 192
MAX_POR_PAIS = 30
MAX_BYTES_NOMBRE = 63       # el firmware guarda el nombre en char[64]
MAX_BYTES_URL = 255         # y la URL en char[256]
HILOS_PRUEBA = 24
SEGUNDOS_PRUEBA = 15
SEGUNDOS_CABECERAS = 8
VERSION_PRUEBA = 2          # subirla si cambia lo que se comprueba

# Audio types accepted by the board library (Audio::parseContentType)
TIPOS_PLACA = {"audio/mpeg", "audio/mpeg3", "audio/x-mpeg", "audio/x-mpeg-3", "audio/mp3",
               "audio/aac", "audio/x-aac", "audio/aacp"}

# Playlist extensions (not direct audio streams)
LISTAS = re.compile(r"\.(m3u8?|pls|asx|xspf)(\?|$)", re.IGNORECASE)

# Genres: the letter stored in buscar.txt and matching words from radio-browser
# tags. The same letter table exists in src/datos.cpp; keep both in sync.
GENEROS = {
    "p": ["pop", "top 40", "top40", "hits", "chart", "adult contemporary"],
    "r": ["rock", "metal", "punk", "alternative", "indie", "grunge"],
    "n": ["news", "talk", "noticias", "informaci", "politic", "public radio"],
    "d": ["sport", "deporte", "football", "futbol", "fútbol"],
    "j": ["jazz", "blues", "soul", "swing"],
    "c": ["classical", "clasica", "clásica", "opera", "baroque", "orchestra", "symphon"],
    "e": ["electronic", "dance", "house", "techno", "trance", "edm", "electro", "club",
          "dubstep", "drum and bass"],
    "l": ["latin", "salsa", "reggaeton", "bachata", "cumbia", "merengue", "tropical",
          "ranchera", "regional mexican", "banda"],
    "h": ["hip hop", "hip-hop", "hiphop", "rap", "r&b", "rnb", "urban"],
    "o": ["oldies", "60s", "70s", "80s", "90s", "classic hits", "retro", "decades"],
    "f": ["christian", "religio", "gospel", "catholic", "católic", "islam", "quran",
          "church", "worship"],
    "t": ["folk", "traditional", "world", "ethnic", "country"],
    "a": ["chill", "lounge", "ambient", "relax", "easy listening", "smooth"],
}


# ---------------------------------------------------------------------------
# Download
# ---------------------------------------------------------------------------
def pedir_json(url):
    peticion = urllib.request.Request(url, headers={"User-Agent": AGENTE})
    with urllib.request.urlopen(peticion, timeout=120) as respuesta:
        return json.loads(respuesta.read().decode("utf-8"))


def descargar_base(forzar=False):
    """Download all active stations (one request) and save them
    en la caché. Si la caché es reciente, la reutiliza."""
    CACHE.mkdir(parents=True, exist_ok=True)
    if not forzar and ARCHIVO_BASE.exists():
        horas = (time.time() - ARCHIVO_BASE.stat().st_mtime) / 3600
        if horas < HORAS_CACHE_BASE:
            print(f"Usando la base en caché ({horas:.1f} h)")
            return json.loads(ARCHIVO_BASE.read_text(encoding="utf-8"))

    # radio-browser asks clients to choose one of its mirror servers at random
    servidores = list({s["name"] for s in pedir_json(URL_SERVIDORES)})
    random.shuffle(servidores)
    for servidor in servidores:
        # Without "limit", the API returns only 1,000 stations
        url = f"https://{servidor}/json/stations?hidebroken=true&limit=200000"
        try:
            print(f"Downloading stations from {servidor}...")
            emisoras = pedir_json(url)
            ARCHIVO_BASE.write_text(json.dumps(emisoras, ensure_ascii=False), encoding="utf-8")
            return emisoras
        except Exception as error:  # probar el siguiente servidor
            print(f"  falló ({error})")
    sys.exit("Could not download the database from any server")


# ---------------------------------------------------------------------------
# Name cleanup
# ---------------------------------------------------------------------------
def es_abyad(c):
    """True if the character is Arabic or Hebrew (scripts without written vowels)."""
    nombre = unicodedata.name(c, "")
    return nombre.startswith(("ARABIC", "HEBREW"))


def limpiar_nombre(nombre):
    """Keep Latin-1 characters; transliterate the rest and remove emoji."""
    salida = []
    for c in nombre:
        categoria = unicodedata.category(c)
        if categoria.startswith("C") or categoria in ("So", "Sk"):
            salida.append(" ")  # controles, emojis y símbolos decorativos
        elif ord(c) < 0x20 or 0x7F <= ord(c) < 0xA0:
            salida.append(" ")
        elif ord(c) <= 0xFF:
            salida.append(c)
        elif es_abyad(c):
            # Arabic and Hebrew omit written vowels. Transliteration leaves consonants
            # with ` and ' marks; remove those marks to improve readability.
            salida.append(anyascii(c).replace("`", "").replace("'", ""))
        else:
            salida.append(anyascii(c))
    texto = re.sub(r"\s+", " ", "".join(salida))
    texto = texto.strip(" -|_.,:;*~·•")
    # Truncate without splitting a multi-byte UTF-8 character
    while len(texto.encode("utf-8")) > MAX_BYTES_NOMBRE:
        texto = texto[:-1]
    return texto.strip()


def clave_nombre(nombre):
    """Duplicate-detection key: remove accents, uppercase and punctuation."""
    base = unicodedata.normalize("NFD", nombre).encode("ascii", "ignore").decode().lower()
    return re.sub(r"[^a-z0-9]", "", base)


# ---------------------------------------------------------------------------
# Filtering and sorting
# ---------------------------------------------------------------------------
def candidata(e):
    """Convert a radio-browser station to the compact format, or return None if
    no sirve para el ESP32."""
    codec = (e.get("codec") or "").upper()
    bitrate = int(e.get("bitrate") or 0)
    url = (e.get("url_resolved") or e.get("url") or "").strip()
    original = e.get("name") or ""
    nombre = limpiar_nombre(original)
    codigo = (e.get("countrycode") or "").upper()

    if codec not in CODECS or bitrate > BITRATE_MAX:
        return None
    if e.get("hls") or not e.get("lastcheckok"):
        return None
    if not url.startswith(("http://", "https://")) or LISTAS.search(url):
        return None
    if len(url.encode("utf-8")) > MAX_BYTES_URL or not nombre or len(codigo) != 2:
        return None

    # Popularity: recent clicks and votes; lower the score when bitrate is unknown
    puntos = int(e.get("clickcount") or 0) + int(e.get("votes") or 0) / 10
    if bitrate == 0:
        puntos *= 0.5
    # Transliterated Arabic or Hebrew names can be hard to read; rank others first
    if any(es_abyad(c) for c in original):
        puntos *= 0.3
    return {"pais": codigo, "puntos": puntos, "n": nombre, "u": url, "c": codec, "b": bitrate,
            "g": generos(e.get("tags") or "")}


def generos(etiquetas):
    """Genre letters (see GENEROS), derived from station tags
    radio-browser, separadas por comas. Ej.: "pop,dance,80s" -> "peo"."""
    lista = [t.strip().lower() for t in etiquetas.split(",") if t.strip()]
    return "".join(letra for letra, palabras in GENEROS.items()
                   if any(p in t for t in lista for p in palabras))


def clave_busqueda(nombre):
    """Search-normalized name: lowercase, without accents and letters only,
    números y espacios. El firmware compara con el texto tecleado así."""
    base = unicodedata.normalize("NFD", nombre).encode("ascii", "ignore").decode().lower()
    return re.sub(r"\s+", " ", re.sub(r"[^a-z0-9]", " ", base)).strip()


def agrupar_por_pais(emisoras):
    """Filter, sort by popularity and remove duplicates (same URL or name)."""
    por_pais = {}
    for e in emisoras:
        c = candidata(e)
        if c is not None:
            por_pais.setdefault(c["pais"], []).append(c)

    for codigo, lista in por_pais.items():
        lista.sort(key=lambda c: -c["puntos"])
        vistas_url, vistos_nombre, unicas = set(), set(), []
        for c in lista:
            k = clave_nombre(c["n"])
            if c["u"] in vistas_url or k in vistos_nombre:
                continue
            vistas_url.add(c["u"])
            vistos_nombre.add(k)
            unicas.append(c)
        por_pais[codigo] = unicas
    return por_pais


# ---------------------------------------------------------------------------
# Live stream test with ffprobe
# ---------------------------------------------------------------------------
def cargar_pruebas():
    if ARCHIVO_PRUEBAS.exists():
        return json.loads(ARCHIVO_PRUEBAS.read_text(encoding="utf-8"))
    return {}


def responde_a_la_placa(url):
    """True if the server responds with audio to a request matching the board's
    placa. Algunos rechazan según los encabezados: ffprobe no lo detectaría."""
    # The board does not validate certificates
    contexto = ssl.create_default_context()
    contexto.check_hostname = False
    contexto.verify_mode = ssl.CERT_NONE
    peticion = urllib.request.Request(url, headers={
        "User-Agent": AGENTE_PLACA, "Icy-MetaData": "1", "Accept-Encoding": "identity;q=1,*;q=0"})
    try:
        with urllib.request.urlopen(peticion, timeout=SEGUNDOS_CABECERAS, context=contexto) as r:
            tipo = (r.headers.get("Content-Type") or "").split(";")[0].strip().lower()
            return tipo in TIPOS_PLACA
    except http.client.HTTPException:
        return True  # servidores antiguos («ICY 200 OK»): la placa sí los entiende
    except (urllib.error.URLError, OSError, ValueError):
        return False


def probar_url(url):
    """True if ffprobe reads MP3 or AAC audio from the URL and the server accepts the board."""
    orden = ["ffprobe", "-v", "error", "-rw_timeout", str((SEGUNDOS_PRUEBA - 3) * 1_000_000),
             "-user_agent", AGENTE, "-show_entries", "stream=codec_name", "-of", "csv=p=0", url]
    try:
        r = subprocess.run(orden, capture_output=True, text=True, timeout=SEGUNDOS_PRUEBA)
        return r.stdout.strip().split("\n")[0].strip() in ("mp3", "aac") and responde_a_la_placa(url)
    except (subprocess.TimeoutExpired, OSError):
        return False


def filtrar_probando(por_pais, maximo):
    """Test stations in popularity order until `maximo` working stations are found
    por país. Los resultados se guardan en caché unos días."""
    if shutil.which("ffprobe") is None:
        sys.exit("--probar requires ffprobe (FFmpeg) on PATH")

    pruebas = cargar_pruebas()
    caduca = time.time() - DIAS_CACHE_PRUEBAS * 86400
    pruebas = {u: p for u, p in pruebas.items() if p["fecha"] > caduca and p.get("v") == VERSION_PRUEBA}

    # Test extra stations beyond the limit to compensate for failures
    pendientes = []
    for lista in por_pais.values():
        for c in lista[: int(maximo * 1.5)]:
            if c["u"] not in pruebas:
                pendientes.append(c["u"])

    print(f"Testing {len(pendientes)} stations with ffprobe ({HILOS_PRUEBA} at a time)...")
    hechas = 0
    with ThreadPoolExecutor(HILOS_PRUEBA) as grupo:
        for url, ok in zip(pendientes, grupo.map(probar_url, pendientes)):
            pruebas[url] = {"ok": ok, "fecha": time.time(), "v": VERSION_PRUEBA}
            hechas += 1
            if hechas % 200 == 0:
                print(f"  {hechas}/{len(pendientes)}")
                ARCHIVO_PRUEBAS.write_text(json.dumps(pruebas), encoding="utf-8")
    ARCHIVO_PRUEBAS.write_text(json.dumps(pruebas), encoding="utf-8")

    caidas = 0
    for codigo, lista in por_pais.items():
        buenas = []
        for c in lista[: int(maximo * 1.5)]:
            if pruebas.get(c["u"], {}).get("ok"):
                buenas.append(c)
            else:
                caidas += 1
        por_pais[codigo] = buenas
    print(f"Discarded because they did not respond: {caidas}")
    return por_pais


# ---------------------------------------------------------------------------
# Writing output
# ---------------------------------------------------------------------------
def paises_del_mapa():
    """Country codes included in the maps (data/regiones.json)."""
    indice = json.loads((DATA / "regiones.json").read_text(encoding="utf-8"))
    return {p["codigo"]: p["nombre"] for r in indice["regiones"] for p in r["paises"]}


def guardar(por_pais, maximo, destino):
    salida = destino / "emisoras"
    salida.mkdir(parents=True, exist_ok=True)
    for viejo in salida.glob("*.json"):
        viejo.unlink()

    mapa = paises_del_mapa()
    conteo = {}
    total_bytes = 0
    buscar = []  # (puntos, línea) de todas las emisoras guardadas
    for codigo in sorted(por_pais):
        if codigo not in mapa:
            continue  # país que no sale en nuestros mapas
        elegidas = por_pais[codigo][:maximo]
        if not elegidas:
            continue
        lista = [{k: c[k] for k in ("n", "u", "c", "b")} for c in elegidas]
        # One station per line: compact and easy to inspect manually
        texto = "[" + ",\n ".join(json.dumps(e, ensure_ascii=False, separators=(",", ":")) for e in lista) + "]"
        (salida / f"{codigo}.json").write_text(texto, encoding="utf-8")
        conteo[codigo] = len(lista)
        total_bytes += len(texto.encode("utf-8"))
        for i, c in enumerate(elegidas):
            buscar.append((c["puntos"], f"{codigo}\t{i}\t{c['g']}\t{clave_busqueda(c['n'])}\t{c['n']}"))

    (salida / "indice.json").write_text(json.dumps(conteo, separators=(",", ":")), encoding="utf-8")
    # The same information as text, one line per country (e.g. "ES<TAB>30");
    # the firmware reads it line by line with almost no RAM overhead
    (salida / "indice.txt").write_text("".join(f"{c}\t{n}\n" for c, n in sorted(conteo.items())),
                                       encoding="utf-8")

    # Search index, ordered from most to least popular worldwide so the firmware
    # finds well-known stations first. Tab-separated fields:
    #   country  position-in-XX.json  genres  normalized-name  display-name
    buscar.sort(key=lambda b: -b[0])
    texto_buscar = "\n".join(linea for _, linea in buscar) + "\n"
    (destino / "buscar.txt").write_text(texto_buscar, encoding="utf-8")

    sin = sorted(nombre for codigo, nombre in mapa.items() if codigo not in conteo)
    con_genero = sum(1 for _, l in buscar if l.split("\t")[2])
    print(f"\nDestination: {destino}")
    print(f"Countries with stations: {len(conteo)} of {len(mapa)}")
    print(f"Stations saved: {sum(conteo.values())}  ({total_bytes / 1024:.0f} KB)")
    print(f"Search index: {len(texto_buscar.encode('utf-8')) / 1024:.0f} KB, "
          f"{con_genero} stations with at least one genre")
    for letra in GENEROS:
        print(f"  genre {letra}: {sum(1 for _, l in buscar if letra in l.split(chr(9))[2])}")
    print(f"Countries without stations ({len(sin)}): {', '.join(sin)}")


def main():
    parser = argparse.ArgumentParser(description="Generate the Radio Mundial station database")
    parser.add_argument("--verify", "--probar", dest="probar", action="store_true", help="verify every station with ffprobe")
    parser.add_argument("--max", type=int, default=MAX_POR_PAIS, help="maximum stations per country")
    parser.add_argument("--download", "--descargar", dest="descargar", action="store_true", help="download the database even if a cache exists")
    parser.add_argument("--dest", "--destino", dest="destino", choices=DESTINOS, default="data",
                        help="data = internal storage (default); sd = SD card (sd/radio/)")
    args = parser.parse_args()

    emisoras = descargar_base(args.descargar)
    print(f"Stations in radio-browser: {len(emisoras)}")

    por_pais = agrupar_por_pais(emisoras)
    print(f"Pass filters: {sum(len(l) for l in por_pais.values())} stations in {len(por_pais)} countries")

    if args.probar:
        por_pais = filtrar_probando(por_pais, args.max)

    guardar(por_pais, args.max, DESTINOS[args.destino])


if __name__ == "__main__":
    main()
