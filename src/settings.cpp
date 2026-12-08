#include "settings.h"
#include "hal.h"
#include "light.h"
#include "language.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef RADIO_ESP32
#include <Arduino.h>
#include <esp_heap_caps.h>
static void informe_memoria_ajustes(const char *paso)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    printf("[memoria][ajustes] %s internal_free=%u internal_largest=%u psram_free=%u heap_free=%u heap_min=%u\n",
           paso,
           (unsigned)heap_caps_get_free_size(caps),
           (unsigned)heap_caps_get_largest_free_block(caps),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)ESP.getFreeHeap(),
           (unsigned)ESP.getMinFreeHeap());
}
#else
static void informe_memoria_ajustes(const char *) {}
#endif

Ajustes ajustes;
static bool usar_ajustes_personalizados = true;

/* Interface language; English is the default. */
bool language_ru = false;

/* Legacy one-time import only. Settings are now stored exclusively in
 * ESP32 NVS; the SD card is reserved for user media. Keep this filename so
 * devices upgrading from older firmware can recover their existing backup. */
#define COPIA_SD "radio_mundial_ajustes.json"

/* Debounced persistence: JSON serialization and flash writes run from loop(),
 * never from UI callbacks or the audio task. */
static bool ajustes_guardado_pendiente = false;
static uint32_t ajustes_ultimo_cambio_ms = 0;
static uint32_t ajustes_hash_guardado = 0;
static bool ajustes_hash_guardado_valido = false;
static const uint32_t AJUSTES_DEBOUNCE_MS = 2000;

static uint32_t hash_json(const char *texto)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)texto; *p; ++p) {
        h = (h ^ *p) * 16777619u;
    }
    return h;
}

static void copiar(char *destino, size_t tam, JsonVariantConst origen)
{
    const char *texto = origen | "";
    strncpy(destino, texto, tam - 1);
    destino[tam - 1] = '\0';
}

static void a_json(JsonObject o, const EmisoraGuardada *e)
{
    o["n"] = e->emisora.nombre;
    o["u"] = e->emisora.url;
    o["c"] = e->emisora.codec;
    o["b"] = e->emisora.bitrate;
    o["p"] = e->pais;
    o["np"] = e->nombre_pais;
}

static void de_json(JsonObjectConst o, EmisoraGuardada *e)
{
    copiar(e->emisora.nombre, sizeof(e->emisora.nombre), o["n"]);
    copiar(e->emisora.url, sizeof(e->emisora.url), o["u"]);
    copiar(e->emisora.codec, sizeof(e->emisora.codec), o["c"]);
    e->emisora.bitrate = o["b"] | 0;
    copiar(e->pais, sizeof(e->pais), o["p"]);
    copiar(e->nombre_pais, sizeof(e->nombre_pais), o["np"]);
}

static void guardada(EmisoraGuardada *destino, const Emisora *emisora, const Pais *pais)
{
    destino->emisora = *emisora;
    strncpy(destino->pais, pais->codigo, sizeof(destino->pais));
    strncpy(destino->nombre_pais, pais->nombre, sizeof(destino->nombre_pais));
    destino->pais[sizeof(destino->pais) - 1] = '\0';
    destino->nombre_pais[sizeof(destino->nombre_pais) - 1] = '\0';
}

void ajustes_cargar(void)
{
    informe_memoria_ajustes("antes de cargar ajustes");
    /* Factory defaults */
    memset(&ajustes, 0, sizeof(ajustes));
    ajustes.volumen = 70;
    ajustes.reposo_s = 120;
    ajustes.reanudar = true;
    ajustes.sonaba = true;
    ajustes.modo_ultimo = 1;
    ajustes.ultimo_mp3[0] = '\0';
    ajustes.luz = LUZ_RITMO;
    ajustes.luz_brillo = 0;
    ajustes.horario_verano = true;

    usar_ajustes_personalizados = hal_ajustes_personalizados_leer();
    printf("[ajustes][diag] personalizados=%u\n", usar_ajustes_personalizados ? 1u : 0u);
    if (!usar_ajustes_personalizados) {
        language_ru = false;
        printf("[ajustes] modo=predeterminados; no se lee NVS ni JSON de SD\n");
        return;
    }

    char *texto = hal_ajustes_leer();
    bool de_la_sd = false;
    if (texto != NULL) {
        printf("[ajustes][diag] NVS devolvio JSON bytes=%u\n", (unsigned)strlen(texto));
    } else {
        printf("[ajustes][diag] NVS devolvio NULL; se comprobara la copia antigua en SD\n");
    }
    if (texto != NULL) {
        printf("[ajustes] origen=NVS\n");
    } else {
        size_t tam = 0;
        texto = (char *)hal_sd_leer(COPIA_SD, &tam);
        de_la_sd = texto != NULL;
        if (de_la_sd) {
            printf("[ajustes] origen=SD bytes=%u\n", (unsigned)tam);
        } else {
            printf("[ajustes] origen=predeterminados (NVS vacia, SD no disponible)\n");
        }
    }
    if (texto == NULL) {
        return;
    }
    const size_t bytes_json = strlen(texto);
    printf("[ajustes][diag] deserializando bytes=%u\n", (unsigned)bytes_json);
    informe_memoria_ajustes("antes de deserializeJson");
    JsonDocument doc;
    const uint32_t hash_leido = hash_json(texto);
    DeserializationError error = deserializeJson(doc, texto);
    free(texto);
    informe_memoria_ajustes("despues de deserializeJson");
    if (error) {
        fprintf(stderr, "[ajustes][diag] JSON deserialize=ERROR reason=%s\n", error.c_str());
        fprintf(stderr, "Settings are corrupted (%s); using factory defaults\n", error.c_str());
        return;
    }
    if (!de_la_sd) {
        ajustes_hash_guardado = hash_leido;
        ajustes_hash_guardado_valido = true;
    }
    printf("[ajustes][diag] JSON deserialize=OK doc_memory=%u overflow=%u\n",
           (unsigned)doc.memoryUsage(), doc.overflowed() ? 1u : 0u);

    ajustes.volumen = doc["volumen"] | ajustes.volumen;
    ajustes.reposo_s = doc["reposo"] | ajustes.reposo_s;
    ajustes.reanudar = doc["reanudar"] | ajustes.reanudar;
    ajustes.sonaba = doc["sonaba"] | ajustes.sonaba;
    ajustes.modo_ultimo = doc["modo_ultimo"] | (uint8_t)1;
    if (ajustes.modo_ultimo > 2) ajustes.modo_ultimo = 1;
    const char *ultimo_mp3 = doc["ultimo_mp3"] | "";
    strncpy(ajustes.ultimo_mp3, ultimo_mp3, sizeof(ajustes.ultimo_mp3) - 1);
    ajustes.ultimo_mp3[sizeof(ajustes.ultimo_mp3) - 1] = '\0';
    const char *ultima_foto = doc["ultima_foto"] | "";
    strncpy(ajustes.ultima_foto, ultima_foto, sizeof(ajustes.ultima_foto) - 1);
    ajustes.ultima_foto[sizeof(ajustes.ultima_foto) - 1] = '\0';
    const char *ultimo_video = doc["ultimo_video"] | "";
    strncpy(ajustes.ultimo_video, ultimo_video, sizeof(ajustes.ultimo_video) - 1);
    ajustes.ultimo_video[sizeof(ajustes.ultimo_video) - 1] = '\0';
    ajustes.luz = doc["luz"] | ajustes.luz;
    if (ajustes.luz >= NUM_MODOS_LUZ) {
        ajustes.luz = LUZ_RITMO;
    }
    ajustes.horario_verano = doc["horario_verano"] | ajustes.horario_verano;
    ajustes.zastavka_foto = doc["zastavka_foto"] | false;
    ajustes.luz_brillo = doc["luz_brillo"] | ajustes.luz_brillo;
    if (ajustes.luz_brillo >= NUM_BRILLOS_LUZ) {
        ajustes.luz_brillo = 0;
    }
    ajustes.salida_externa = doc["salida_externa"] | false;
    ajustes.bateria_vista = doc["bateria_vista"] | false;
    /* Language: "en" or "ru". Accept legacy "es" as Russian. */
    const char *idioma = doc["idioma"] | "";
    ajustes.idioma_elegido = idioma[0] != '\0';
    ajustes.ruso = (strcmp(idioma, "ru") == 0 || strcmp(idioma, "es") == 0);
    language_ru = ajustes.ruso;
    if (doc["ultima"].is<JsonObjectConst>()) {
        de_json(doc["ultima"], &ajustes.ultima);
        ajustes.hay_ultima = ajustes.ultima.emisora.url[0] != '\0';
    }
    for (JsonObjectConst f : doc["favoritos"].as<JsonArrayConst>()) {
        if (ajustes.num_favoritos >= MAX_FAVORITOS) {
            break;
        }
        de_json(f, &ajustes.favoritos[ajustes.num_favoritos++]);
    }
    for (JsonArrayConst f : doc["fallos"].as<JsonArrayConst>()) {
        if (ajustes.num_fallos >= MAX_FALLOS) {
            break;
        }
        ajustes.fallos[ajustes.num_fallos].resumen = f[0] | 0u;
        ajustes.fallos[ajustes.num_fallos++].veces = f[1] | 1;
    }
    for (JsonObjectConst r : doc["recientes"].as<JsonArrayConst>()) {
        if (ajustes.num_recientes >= MAX_RECIENTES) {
            break;
        }
        de_json(r, &ajustes.recientes[ajustes.num_recientes++]);
    }
    for (JsonObjectConst o : doc["alarmas"].as<JsonArrayConst>()) {
        if (ajustes.num_alarmas >= MAX_ALARMAS) {
            break;
        }
        Alarma *a = &ajustes.alarmas[ajustes.num_alarmas++];
        a->hora = o["h"] | 7;
        a->minuto = o["m"] | 0;
        a->dias = o["d"] | 0;
        a->activa = o["a"] | false;
        a->volumen = o["v"] | 85;
        a->amanecer = o["s"] | false;
        if (o["e"].is<JsonObjectConst>()) {
            de_json(o["e"], &a->emisora);
            a->con_emisora = true;
        }
    }

    if (doc["ubicacion"].is<JsonObjectConst>()) {
        JsonObjectConst u = doc["ubicacion"];
        copiar(ajustes.ciudad, sizeof(ajustes.ciudad), u["c"]);
        ajustes.latitud = u["la"] | 0.0f;
        ajustes.longitud = u["lo"] | 0.0f;
        copiar(ajustes.codigo_pais, sizeof(ajustes.codigo_pais), u["pa"]);
        ajustes.ubicacion_fija = ajustes.ciudad[0] != '\0';
    }

    printf("[ajustes] JSON valido; favoritos=%u recientes=%u fallos=%u\n",
           (unsigned)ajustes.num_favoritos, (unsigned)ajustes.num_recientes,
           (unsigned)ajustes.num_fallos);
    if (de_la_sd) {
        printf("[ajustes] migrando copia SD a NVS\n");
        ajustes_guardar(); /* pasarlos también a la memoria interna */
    }
}

bool ajustes_usa_personalizados(void)
{
    return usar_ajustes_personalizados;
}

void ajustes_personalizados_poner(bool usar)
{
    hal_ajustes_personalizados_guardar(usar);
    usar_ajustes_personalizados = usar;
}

static bool ajustes_serializar_y_guardar(void)
{
    if (!usar_ajustes_personalizados) return true;
    JsonDocument doc;
    doc["volumen"] = ajustes.volumen;
    doc["reposo"] = ajustes.reposo_s;
    doc["reanudar"] = ajustes.reanudar;
    doc["sonaba"] = ajustes.sonaba;
    doc["modo_ultimo"] = ajustes.modo_ultimo;
    if (ajustes.ultimo_mp3[0] != '\0') doc["ultimo_mp3"] = ajustes.ultimo_mp3;
    if (ajustes.ultima_foto[0] != '\0') doc["ultima_foto"] = ajustes.ultima_foto;
    if (ajustes.ultimo_video[0] != '\0') doc["ultimo_video"] = ajustes.ultimo_video;
    doc["luz"] = ajustes.luz;
    doc["luz_brillo"] = ajustes.luz_brillo;
    doc["horario_verano"] = ajustes.horario_verano;
    doc["zastavka_foto"] = ajustes.zastavka_foto;
    doc["salida_externa"] = ajustes.salida_externa;
    doc["bateria_vista"] = ajustes.bateria_vista;
    if (ajustes.idioma_elegido) {
        doc["idioma"] = ajustes.ruso ? "ru" : "en";
    }
    if (ajustes.hay_ultima) {
        a_json(doc["ultima"].to<JsonObject>(), &ajustes.ultima);
    }
    JsonArray fallos = doc["fallos"].to<JsonArray>();
    for (uint8_t i = 0; i < ajustes.num_fallos; i++) {
        JsonArray f = fallos.add<JsonArray>();
        f.add(ajustes.fallos[i].resumen);
        f.add(ajustes.fallos[i].veces);
    }
    JsonArray recientes = doc["recientes"].to<JsonArray>();
    for (uint8_t i = 0; i < ajustes.num_recientes; i++) {
        a_json(recientes.add<JsonObject>(), &ajustes.recientes[i]);
    }
    JsonArray favoritos = doc["favoritos"].to<JsonArray>();
    for (uint8_t i = 0; i < ajustes.num_favoritos; i++) {
        a_json(favoritos.add<JsonObject>(), &ajustes.favoritos[i]);
    }
    JsonArray alarmas = doc["alarmas"].to<JsonArray>();
    for (uint8_t i = 0; i < ajustes.num_alarmas; i++) {
        JsonObject o = alarmas.add<JsonObject>();
        o["h"] = ajustes.alarmas[i].hora;
        o["m"] = ajustes.alarmas[i].minuto;
        o["d"] = ajustes.alarmas[i].dias;
        o["a"] = ajustes.alarmas[i].activa;
        o["v"] = ajustes.alarmas[i].volumen;
        o["s"] = ajustes.alarmas[i].amanecer;
        if (ajustes.alarmas[i].con_emisora) {
            a_json(o["e"].to<JsonObject>(), &ajustes.alarmas[i].emisora);
        }
    }

    if (ajustes.ubicacion_fija) {
        JsonObject u = doc["ubicacion"].to<JsonObject>();
        u["c"] = ajustes.ciudad;
        u["la"] = ajustes.latitud;
        u["lo"] = ajustes.longitud;
        u["pa"] = ajustes.codigo_pais;
    }

    size_t tam = measureJsonPretty(doc) + 1;
    printf("[ajustes][diag] save bytes=%u doc_memory=%u overflow=%u\n",
           (unsigned)(tam - 1), (unsigned)doc.memoryUsage(), doc.overflowed() ? 1u : 0u);
    informe_memoria_ajustes("antes de reservar buffer JSON");
    char *texto = (char *)malloc(tam);
    if (texto == NULL) {
        fprintf(stderr, "[ajustes][diag] malloc JSON FAILED bytes=%u\n", (unsigned)tam);
        informe_memoria_ajustes("malloc JSON fallo");
        return false;
    }
    size_t serializados = serializeJsonPretty(doc, texto, tam);
    printf("[ajustes][diag] serializeJsonPretty=%u expected=%u\n",
           (unsigned)serializados, (unsigned)(tam - 1));
    if (serializados != tam - 1) {
        fprintf(stderr, "[ajustes][diag] serializacion incompleta; NVS no se modifica\n");
        free(texto);
        return false;
    }
    const uint32_t hash_actual = hash_json(texto);
    if (ajustes_hash_guardado_valido && hash_actual == ajustes_hash_guardado) {
        printf("[ajustes][diag] NVS write=SKIPPED unchanged hash=%08x\n", (unsigned)hash_actual);
        free(texto);
        return true;
    }
    informe_memoria_ajustes("antes de escribir NVS");
    bool ok = hal_ajustes_guardar(texto);
    if (!ok) {
        fprintf(stderr, "[ajustes][diag] NVS write=FAILED\n");
    } else {
        ajustes_hash_guardado = hash_actual;
        ajustes_hash_guardado_valido = true;
        printf("[ajustes][diag] NVS write=OK bytes=%u hash=%08x\n",
               (unsigned)serializados, (unsigned)hash_actual);
    }
    /* Settings are stored in NVS only. The legacy SD JSON is read solely as
     * a one-time migration source when NVS has no saved settings. */
    free(texto);
    return ok;
}

void ajustes_guardar(void)
{
    if (!usar_ajustes_personalizados) return;
    ajustes_guardado_pendiente = true;
    ajustes_ultimo_cambio_ms = hal_millis();
}

void ajustes_guardar_atender(void)
{
    if (!ajustes_guardado_pendiente) return;
    if (!usar_ajustes_personalizados) {
        ajustes_guardado_pendiente = false;
        return;
    }

    const uint32_t ahora = hal_millis();
    if ((uint32_t)(ahora - ajustes_ultimo_cambio_ms) < AJUSTES_DEBOUNCE_MS) return;

    /* NVS flash operations can stall code fetching on both ESP32 cores.
     * Wait until playback is idle so an erase/write cannot starve I2S. */
    const EstadoAudio estado_audio = audio_estado();
    if (estado_audio == AUDIO_SONANDO || estado_audio == AUDIO_CONECTANDO) return;

    ajustes_guardado_pendiente = false;
    if (!ajustes_serializar_y_guardar()) {
        ajustes_guardado_pendiente = true;
        ajustes_ultimo_cambio_ms = ahora;  /* bounded retry, not a tight loop */
    }
}

void ajustes_poner_idioma(bool ruso)
{
    ajustes.ruso = ruso;
    ajustes.idioma_elegido = true;
    language_ru = ruso;
    ajustes_guardar();
}

/* Move it to the top of Recent; do not duplicate an existing entry. */
static void recordar_reciente(const EmisoraGuardada *e)
{
    int pos = -1;
    for (int i = 0; i < ajustes.num_recientes; i++) {
        if (strcmp(ajustes.recientes[i].emisora.url, e->emisora.url) == 0) {
            pos = i;
            break;
        }
    }
    if (pos < 0) {
        if (ajustes.num_recientes < MAX_RECIENTES) {
            ajustes.num_recientes++;
        }
        pos = ajustes.num_recientes - 1;
    }
    memmove(&ajustes.recientes[1], &ajustes.recientes[0], pos * sizeof(ajustes.recientes[0]));
    ajustes.recientes[0] = *e;
}

void ajustes_recordar_ultima(const Emisora *emisora, const Pais *pais)
{
    guardada(&ajustes.ultima, emisora, pais);
    ajustes.hay_ultima = true;
    ajustes.sonaba = true;
    recordar_reciente(&ajustes.ultima);
    ajustes_guardar();
}

void ajustes_recordar_parada(void)
{
    if (ajustes.sonaba) {
        ajustes.sonaba = false;
        ajustes_guardar();
    }
}

void ajustes_recordar_modo(uint8_t modo)
{
    if (modo > 2) return;
    ajustes.modo_ultimo = modo;
    ajustes.sonaba = true;
    ajustes_guardar();
}

void ajustes_recordar_mp3(const char *ruta)
{
    if (ruta == NULL || ruta[0] == '\0') return;
    strncpy(ajustes.ultimo_mp3, ruta, sizeof(ajustes.ultimo_mp3) - 1);
    ajustes.ultimo_mp3[sizeof(ajustes.ultimo_mp3) - 1] = '\0';
    ajustes.modo_ultimo = 2;
    ajustes.sonaba = true;
    ajustes_guardar();
}

#define FALLOS_PARA_BAJAR 2

/* URL fingerprint (FNV-1a hash): with at most 40 stations in the list,
 * collisions between different URLs are extremely unlikely. */
static uint32_t resumen_url(const char *url)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++) {
        h = (h ^ *p) * 16777619u;
    }
    return h;
}

static int buscar_fallo(const char *url)
{
    uint32_t resumen = resumen_url(url);
    for (int i = 0; i < ajustes.num_fallos; i++) {
        if (ajustes.fallos[i].resumen == resumen) {
            return i;
        }
    }
    return -1;
}

static void quitar_fallo(int pos)
{
    memmove(&ajustes.fallos[pos], &ajustes.fallos[pos + 1],
            (ajustes.num_fallos - pos - 1) * sizeof(ajustes.fallos[0]));
    ajustes.num_fallos--;
}

void ajustes_anotar_fallo(const char *url)
{
    int pos = buscar_fallo(url);
    if (pos >= 0) {
        if (ajustes.fallos[pos].veces < 255) {
            ajustes.fallos[pos].veces++;
        }
    } else {
        if (ajustes.num_fallos >= MAX_FALLOS) {
            quitar_fallo(0);  /* la lista llena olvida el más antiguo */
        }
        ajustes.fallos[ajustes.num_fallos].resumen = resumen_url(url);
        ajustes.fallos[ajustes.num_fallos++].veces = 1;
    }
    ajustes_guardar();
}

void ajustes_olvidar_fallo(const char *url)
{
    int pos = buscar_fallo(url);
    if (pos >= 0) {
        quitar_fallo(pos);
        ajustes_guardar();
    }
}

bool ajustes_emisora_floja(const char *url)
{
    int pos = buscar_fallo(url);
    return pos >= 0 && ajustes.fallos[pos].veces >= FALLOS_PARA_BAJAR;
}

static int buscar_favorito(const char *url)
{
    for (uint8_t i = 0; i < ajustes.num_favoritos; i++) {
        if (strcmp(ajustes.favoritos[i].emisora.url, url) == 0) {
            return i;
        }
    }
    return -1;
}

bool ajustes_es_favorito(const char *url)
{
    return buscar_favorito(url) >= 0;
}

bool ajustes_alternar_favorito(const Emisora *emisora, const Pais *pais)
{
    int i = buscar_favorito(emisora->url);
    if (i >= 0) {
        /* Remove: shift the remaining entries up by one position. */
        memmove(&ajustes.favoritos[i], &ajustes.favoritos[i + 1],
                (ajustes.num_favoritos - i - 1) * sizeof(EmisoraGuardada));
        ajustes.num_favoritos--;
        ajustes_guardar();
        return false;
    }
    if (ajustes.num_favoritos >= MAX_FAVORITOS) {
        return false;
    }
    guardada(&ajustes.favoritos[ajustes.num_favoritos++], emisora, pais);
    ajustes_guardar();
    return true;
}
