# Script extra de PlatformIO para la placa.
# La librería de audio no manda el encabezado User-Agent y algunos servidores
# (zeno.fm, un 11 % de las emisoras) rechazan esas peticiones con un 401. No se
# puede configurar, así que aquí se activa la línea que la librería trae
# comentada, con nuestro nombre: zeno.fm rechaza también el «Mozilla/5.0» suelto.
Import("env")  # noqa: F821 (lo define PlatformIO)

from pathlib import Path

COMENTADA = '//    strcat(rqh, "User-Agent: Mozilla/5.0\\r\\n"); #363'
ACTIVA = '    strcat(rqh, "User-Agent: RadioMundial/1.0\\r\\n");'

proyecto = Path(env["PROJECT_DIR"])  # noqa: F821
archivo = proyecto / ".pio" / "libdeps" / env["PIOENV"] / "ESP32-audioI2S-master" / "src" / "Audio.cpp"  # noqa: F821

texto = archivo.read_text(encoding="utf-8", errors="surrogateescape")
if COMENTADA in texto:
    texto = texto.replace(COMENTADA, ACTIVA)
    print("Audio.cpp: añadido el encabezado User-Agent")
elif texto.count(ACTIVA) != 2:
    env.Exit("pio_audio.py: la librería de audio ha cambiado; revisar el parche")  # noqa: F821

# Instrumentación temporal: mide PCM antes de filtros, después de IIR y Gain.
# PlatformIO ejecuta este script en cada invocación (también en buildfs), por
# lo que cada ancla debe aceptar tanto el código original como el ya parcheado.
CAMBIOS = (
    (
        "bool Audio::playSample(int16_t sample[2]) {",
        "extern void audio_diag_stage(uint8_t stage, int16_t left, int16_t right);\n\nbool Audio::playSample(int16_t sample[2]) {",
        "extern void audio_diag_stage(uint8_t stage, int16_t left, int16_t right);",
    ),
    (
        "    sample[RIGHTCHANNEL] = sample[RIGHTCHANNEL] >> 1;\n\n    // Filterchain",
        "    sample[RIGHTCHANNEL] = sample[RIGHTCHANNEL] >> 1;\n    audio_diag_stage(0, sample[LEFTCHANNEL], sample[RIGHTCHANNEL]);\n\n    // Filterchain",
        "audio_diag_stage(0, sample[LEFTCHANNEL], sample[RIGHTCHANNEL]);",
    ),
    (
        "    sample = IIR_filterChain2(sample);\n    //-------------------------------------------\n\n    uint32_t s32 = Gain(sample); // vosample2lume;",
        "    sample = IIR_filterChain2(sample);\n    audio_diag_stage(1, sample[LEFTCHANNEL], sample[RIGHTCHANNEL]);\n    //-------------------------------------------\n\n    uint32_t s32 = Gain(sample); // vosample2lume;\n    audio_diag_stage(2, (int16_t)(s32 & 0xFFFF), (int16_t)(s32 >> 16));",
        ("audio_diag_stage(1, sample[LEFTCHANNEL], sample[RIGHTCHANNEL]);", "audio_diag_stage(2, (int16_t)(s32 & 0xFFFF), (int16_t)(s32 >> 16));"),
    ),
)

for original, nuevo, marcadores in CAMBIOS:
    if isinstance(marcadores, str):
        marcadores = (marcadores,)
    presentes = [marcador in texto for marcador in marcadores]
    if all(presentes):
        continue
    if any(presentes):
        env.Exit("pio_audio.py: instrumentación PCM parcialmente aplicada; revisar Audio.cpp")  # noqa: F821
    cuenta = texto.count(original)
    if cuenta != 1:
        env.Exit("pio_audio.py: no se puede aplicar instrumentación PCM; ancla inesperada: " + str(cuenta))  # noqa: F821
    texto = texto.replace(original, nuevo, 1)

print("Audio.cpp: instrumentación PCM activa (pre-IIR, post-IIR, post-Gain)")

# Reduce I2S DMA reservation to leave a larger contiguous internal-heap block
# for mbedTLS handshakes. Keep the 512-frame block size to avoid shortening
# the audio task's write window; only halve the descriptor count.
DMA_ORIGINAL = "    m_i2s_config.dma_buf_count        = 16;"
DMA_PATCHED = "    m_i2s_config.dma_buf_count        = 8;"
if DMA_ORIGINAL in texto:
    texto = texto.replace(DMA_ORIGINAL, DMA_PATCHED, 1)
elif texto.count(DMA_PATCHED) != 1:
    env.Exit("pio_audio.py: I2S DMA configuration changed; review memory patch")  # noqa: F821


# Fix uninitialized biquad delay lines in ESP32-audioI2S. The filter
# coefficients are initialized to unity by the library constructor, but the
# per-channel IIR history buffer otherwise contains stale heap data.
IIR_CTOR_ORIGINAL = """    for(int i = 0; i <3; i++) {
        m_filter[i].a0  = 1;
        m_filter[i].a1  = 0;
        m_filter[i].a2  = 0;
        m_filter[i].b1  = 0;
        m_filter[i].b2  = 0;
    }
}"""
IIR_CTOR_FIXED = """    for(int i = 0; i <3; i++) {
        m_filter[i].a0  = 1;
        m_filter[i].a1  = 0;
        m_filter[i].a2  = 0;
        m_filter[i].b1  = 0;
        m_filter[i].b2  = 0;
    }
    // RadioMundial: biquad history must never contain uninitialized heap data.
    memset(m_filterBuff, 0, sizeof(m_filterBuff));
}"""
IIR_RESET_ORIGINAL = "void Audio::setDefaults() {\\n    stopSong();"
IIR_RESET_FIXED = ("void Audio::setDefaults() {\\n"
                   "    // RadioMundial: clear all IIR delay lines on every stream reset.\\n"
                   "    memset(m_filterBuff, 0, sizeof(m_filterBuff));\\n"
                   "    stopSong();")
if "RadioMundial: biquad history" not in texto:
    if texto.count(IIR_CTOR_ORIGINAL) != 1:
        env.Exit("pio_audio.py: Audio constructor anchor changed; review IIR initialization")
    texto = texto.replace(IIR_CTOR_ORIGINAL, IIR_CTOR_FIXED, 1)
if "RadioMundial: clear all IIR delay lines" not in texto:
    if texto.count(IIR_RESET_ORIGINAL) != 1:
        env.Exit("pio_audio.py: Audio::setDefaults anchor changed; review IIR reset")
    texto = texto.replace(IIR_RESET_ORIGINAL, IIR_RESET_FIXED, 1)
print("Audio.cpp: IIR delay lines initialized on construction and stream reset")

archivo.write_text(texto, encoding="utf-8", errors="surrogateescape")
