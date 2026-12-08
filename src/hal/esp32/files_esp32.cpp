/**
 * Archivos en la placa.
 *
 *   - Memoria interna: LittleFS (se sube con «pio run -e cyd -t uploadfs»).
 *   - Tarjeta microSD opcional (FAT32). Los datos se buscan primero en su
 *     carpeta /radio/ y luego en LittleFS.
 *   - Ajustes: NVS (Non-Volatile Storage) con la librería Preferences.
 */
#include "hal.h"
#include "board.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <FS.h>
#include <LittleFS.h>
#include <Preferences.h>
#ifdef TARJETA_SDMMC
#include <SD_MMC.h>
#define TARJETA SD_MMC
#else
#include <SD.h>
#include <SPI.h>
#define TARJETA SD
#endif

/* Archivo abierto con un búfer propio: leer de LittleFS byte a byte es muy
 * lento (buscar en buscar.txt tardaba 2 s), por bloques es mucho más rápido */
#define TAM_BUFER_ARCHIVO 512

struct HalArchivo {
    File f;
    uint8_t bufer[TAM_BUFER_ARCHIVO];
    size_t pos;     /* siguiente byte a entregar del búfer */
    size_t largo;   /* bytes válidos en el búfer */
};

/* Siguiente byte del archivo, o -1 al final */
static int siguiente_byte(HalArchivo *a)
{
    if (a->pos >= a->largo) {
        a->largo = a->f.read(a->bufer, sizeof(a->bufer));
        a->pos = 0;
        if (a->largo == 0) {
            return -1;
        }
    }
    return a->bufer[a->pos++];
}

static bool sd_montada = false;
static bool emisoras_nuevas = false;  /* hay una actualización completa en /upd */

static void informe_memoria_sd(const char *paso)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    Serial.printf("[memoria][sd] %s internal_free=%u internal_largest=%u dma_free=%u dma_largest=%u psram_free=%u heap_free=%u heap_min=%u\n",
                  paso,
                  (unsigned)heap_caps_get_free_size(caps),
                  (unsigned)heap_caps_get_largest_free_block(caps),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMinFreeHeap());
}
#ifndef SIN_SD
#ifndef TARJETA_SDMMC
static SPIClass bus_sd(VSPI);
#endif
#endif

/* Monta LittleFS y, si hay tarjeta, la SD. Lo llama main_esp32.cpp. */
bool archivos_iniciar(void)
{
    bool interna = LittleFS.begin(false);
    emisoras_nuevas = interna && LittleFS.exists("/upd/listo");
    if (emisoras_nuevas) {
        Serial.println("Emisoras: se usa la lista actualizada");
    }
    if (!interna) {
        Serial.println("No se pudo montar LittleFS: ¿has subido los datos (uploadfs)?");
    }
    Serial.printf("[memoria] tras LittleFS: libre %u, DMA libre %u\n", (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
#ifdef SIN_SD
    /* La SD gasta unos 28 KB de RAM: en placas sin PSRAM se reservan para el audio */
    Serial.println("Tarjeta SD: desactivada en esta placa");
#elif defined(TARJETA_SDMMC)
    /* Слот платы — шина SDMMC (4 бита), не SPI */
    SD_MMC.setPins(PIN_SDMMC_CLK, PIN_SDMMC_CMD, PIN_SDMMC_D0, PIN_SDMMC_D1,
                   PIN_SDMMC_D2, PIN_SDMMC_D3);
    sd_montada = SD_MMC.begin("/sdcard", false, false, 20000000, 5) &&
                 SD_MMC.cardType() != CARD_NONE;
    Serial.printf("Tarjeta SD: %s\n", sd_montada ? "sí" : "no");
    informe_memoria_sd(sd_montada ? "despues del montaje" : "SD no montada");
#else
    bus_sd.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    sd_montada = SD.begin(PIN_SD_CS, bus_sd, 20000000) && SD.cardType() != CARD_NONE;
    Serial.printf("Tarjeta SD: %s\n", sd_montada ? "sí" : "no");
#endif
    return interna;
}

bool hal_sd_presente(void)
{
    return sd_montada;
}

/* Abre un archivo de datos: primero en la SD (/radio/...), luego en LittleFS */
static File abrir_datos(const char *ruta)
{
    String r = String("/") + ruta;
    if (sd_montada) {
        String en_sd = "/radio" + r;
        if (TARJETA.exists(en_sd)) {
            return TARJETA.open(en_sd, FILE_READ);
        }
    }
    /* Las emisoras actualizadas tienen preferencia sobre las de fábrica */
    if (emisoras_nuevas && (r.startsWith("/emisoras/") || r == "/buscar.txt")) {
        return LittleFS.open("/upd" + r, FILE_READ);
    }
    return LittleFS.open(r, FILE_READ);
}

static uint8_t *leer_entero(File &f, size_t *tam)
{
    size_t largo = f.size();
    /* Large JPEGs belong in PSRAM; keep internal heap available for LVGL,
     * I2S DMA and the decoder's working buffers. free() handles both heaps. */
    uint8_t *datos = (uint8_t *)heap_caps_malloc(largo + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (datos == NULL) datos = (uint8_t *)malloc(largo + 1);
    if (datos != NULL) {
        size_t leidos = f.read(datos, largo);
        datos[leidos] = 0; /* por comodidad, si es texto queda terminado en cero */
        *tam = leidos;
    }
    f.close();
    return datos;
}

uint8_t *hal_leer_archivo(const char *ruta, size_t *tam)
{
    File f = abrir_datos(ruta);
    if (!f) {
        Serial.printf("No se encuentra %s\n", ruta);
        return NULL;
    }
    return leer_entero(f, tam);
}

HalArchivo *hal_archivo_abrir(const char *ruta)
{
    File f = abrir_datos(ruta);
    if (!f) {
        return NULL;
    }
    HalArchivo *a = new HalArchivo;
    a->f = f;
    a->pos = 0;
    a->largo = 0;
    return a;
}

bool hal_archivo_linea(HalArchivo *archivo, char *linea, size_t tam)
{
    int c = siguiente_byte(archivo);
    if (c < 0) {
        return false;
    }
    size_t n = 0;
    while (c >= 0 && c != '\n') {
        if (n < tam - 1) {
            linea[n++] = (char)c;  /* si la línea no cabe, se descarta el resto */
        }
        c = siguiente_byte(archivo);
    }
    while (n > 0 && linea[n - 1] == '\r') {
        n--;
    }
    linea[n] = '\0';
    return true;
}

size_t hal_archivo_leer(HalArchivo *archivo, void *destino, size_t n)
{
    uint8_t *d = (uint8_t *)destino;
    size_t leidos = 0;
    while (leidos < n) {
        if (archivo->pos >= archivo->largo) {
            archivo->largo = archivo->f.read(archivo->bufer, sizeof(archivo->bufer));
            archivo->pos = 0;
            if (archivo->largo == 0) {
                break;
            }
        }
        size_t trozo = archivo->largo - archivo->pos;
        if (trozo > n - leidos) {
            trozo = n - leidos;
        }
        memcpy(d + leidos, archivo->bufer + archivo->pos, trozo);
        archivo->pos += trozo;
        leidos += trozo;
    }
    return leidos;
}

bool hal_archivo_leer_en(HalArchivo *archivo, uint32_t pos, void *destino, size_t n)
{
    archivo->pos = archivo->largo = 0;  /* el búfer deja de valer al saltar */
    return archivo->f.seek(pos) && archivo->f.read((uint8_t *)destino, n) == n;
}

void hal_archivo_cerrar(HalArchivo *archivo)
{
    if (archivo != NULL) {
        archivo->f.close();
        delete archivo;
    }
}

uint8_t *hal_sd_leer(const char *ruta, size_t *tam)
{
    if (!sd_montada) {
        return NULL;
    }
    File f = TARJETA.open(String("/") + ruta, FILE_READ);
    return f ? leer_entero(f, tam) : NULL;
}

bool hal_sd_escribir(const char *ruta, const char *texto)
{
    if (!sd_montada) {
        return false;
    }
    File f = TARJETA.open(String("/") + ruta, FILE_WRITE);
    if (!f) {
        return false;
    }
    f.print(texto);
    f.close();
    return true;
}

/* ---------- Ajustes en NVS ---------- */

static Preferences preferencias;

static void informe_memoria_nvs(const char *paso)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    Serial.printf("[memoria][nvs] %s internal_free=%u internal_largest=%u psram_free=%u heap_free=%u heap_min=%u\n",
                  paso,
                  (unsigned)heap_caps_get_free_size(caps),
                  (unsigned)heap_caps_get_largest_free_block(caps),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMinFreeHeap());
}

char *hal_ajustes_leer(void)
{
    informe_memoria_nvs("antes de abrir NVS para lectura");
    bool abierto = preferencias.begin("radio", true);
    Serial.printf("[ajustes][nvs] read begin=%s\n", abierto ? "OK" : "FAILED");
    if (!abierto) return NULL;

    size_t tam = preferencias.getBytesLength("ajustes");
    Serial.printf("[ajustes][nvs] read bytes_stored=%u\n", (unsigned)tam);
    if (tam == 0) {
        Serial.println("[ajustes][nvs] read status=EMPTY");
        preferencias.end();
        return NULL;
    }

    char *texto = (char *)malloc(tam + 1);
    if (texto == NULL) {
        Serial.printf("[ajustes][nvs] read status=ALLOC_FAILED bytes=%u\n", (unsigned)(tam + 1));
        informe_memoria_nvs("fallo malloc lectura ajustes");
        preferencias.end();
        return NULL;
    }

    size_t leidos = preferencias.getBytes("ajustes", texto, tam);
    preferencias.end();
    Serial.printf("[ajustes][nvs] read bytes_read=%u expected=%u\n",
                  (unsigned)leidos, (unsigned)tam);
    if (leidos != tam) {
        Serial.println("[ajustes][nvs] read status=SHORT_READ");
        free(texto);
        return NULL;
    }
    texto[tam] = '\0';
    Serial.println("[ajustes][nvs] read status=OK");
    informe_memoria_nvs("despues de leer ajustes");
    return texto;
}

bool hal_ajustes_personalizados_leer(void)
{
    bool abierto = preferencias.begin("radio", true);
    Serial.printf("[ajustes][nvs] personal begin=%s\n", abierto ? "OK" : "FAILED");
    if (!abierto) return true; /* conservar el comportamiento predeterminado */
    bool usar = preferencias.getBool("personal", true);
    preferencias.end();
    Serial.printf("[ajustes][nvs] personal value=%u\n", usar ? 1u : 0u);
    return usar;
}

void hal_ajustes_personalizados_guardar(bool usar)
{
    bool abierto = preferencias.begin("radio", false);
    Serial.printf("[ajustes][nvs] personal write begin=%s value=%u\n",
                  abierto ? "OK" : "FAILED", usar ? 1u : 0u);
    if (!abierto) return;
    bool escrito = preferencias.putBool("personal", usar);
    preferencias.end();
    Serial.printf("[ajustes][nvs] personal write=%s\n", escrito ? "OK" : "FAILED");
}

bool hal_ajustes_guardar(const char *json)
{
    if (json == NULL) {
        Serial.println("[ajustes][nvs] write status=NULL_JSON");
        return false;
    }
    size_t esperado = strlen(json);
    Serial.printf("[ajustes][nvs] write bytes=%u\n", (unsigned)esperado);
    informe_memoria_nvs("antes de abrir NVS para escritura");
    bool abierto = preferencias.begin("radio", false);
    Serial.printf("[ajustes][nvs] write begin=%s\n", abierto ? "OK" : "FAILED");
    if (!abierto) return false;
    size_t escritos = preferencias.putBytes("ajustes", json, esperado);
    preferencias.end();
    bool ok = escritos == esperado;
    Serial.printf("[ajustes][nvs] write bytes_written=%u expected=%u status=%s\n",
                  (unsigned)escritos, (unsigned)esperado, ok ? "OK" : "FAILED");
    informe_memoria_nvs("despues de escribir ajustes");
    return ok;
}

/* «Mis emisoras», en la partición NVS «usuario» (ver particiones_16mb.csv).
 * En una radio con la tabla de particiones antigua no existe: begin()
 * falla y no hay emisoras propias, sin más. */
char *hal_mis_emisoras_leer(void)
{
    if (!preferencias.begin("mis", true, "usuario")) {
        return NULL;
    }
    size_t tam = preferencias.getBytesLength("lista");
    char *texto = NULL;
    if (tam > 0) {
        texto = (char *)malloc(tam + 1);
        if (texto != NULL) {
            preferencias.getBytes("lista", texto, tam);
            texto[tam] = '\0';
        }
    }
    preferencias.end();
    return texto;
}

bool hal_mis_emisoras_guardar(const char *json)
{
    if (!preferencias.begin("mis", false, "usuario")) {
        return false;
    }
    size_t escritos = preferencias.putBytes("lista", json, strlen(json));
    preferencias.end();
    return escritos > 0;
}

/* ---------- Перечень папок и мультимедиа на SD ---------- */

static bool extension_is(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    return n > e && strcasecmp(name + n - e, ext) == 0;
}

int hal_sd_medias(const char *dir, char entradas[][72], uint8_t tipo[], int max)
{
    if (!sd_montada || max <= 0) return sd_montada ? 0 : -1;
    char ruta[120];
    const char *directorio = dir == NULL ? "" : dir;
    if (directorio[0] == '\0') strcpy(ruta, "/");
    else if (directorio[0] == '/') snprintf(ruta, sizeof(ruta), "%s", directorio);
    else snprintf(ruta, sizeof(ruta), "/%s", directorio);

    File carpeta = TARJETA.open(ruta);
    if (!carpeta || !carpeta.isDirectory()) return -1;

    static char nombres[96][72];
    static uint8_t tipos[96];
    int n = 0;
    File f;
    while ((f = carpeta.openNextFile()) && n < 96) {
        char nombre[72];
        const char *full = f.name();
        const char *base = strrchr(full, '/');
        base = base != NULL ? base + 1 : full;
        strncpy(nombre, base, sizeof(nombre) - 1);
        nombre[sizeof(nombre) - 1] = '\0';
        bool folder = f.isDirectory();
        f.close();
        if (!nombre[0] || nombre[0] == '.') continue;

        uint8_t type;
        if (folder) type = HAL_SD_CARPETA;
        else if (extension_is(nombre, ".mp3")) type = HAL_SD_MP3;
        else if (extension_is(nombre, ".jpg") || extension_is(nombre, ".jpeg")) type = HAL_SD_JPEG;
        else if (extension_is(nombre, ".avi")) type = HAL_SD_AVI;
        else continue;

        strncpy(nombres[n], nombre, sizeof(nombres[n]) - 1);
        nombres[n][sizeof(nombres[n]) - 1] = '\0';
        tipos[n++] = type;
    }
    carpeta.close();

    for (int i = 1; i < n; i++) {
        char name[72];
        strcpy(name, nombres[i]);
        uint8_t type = tipos[i];
        int j = i - 1;
        while (j >= 0 && (tipos[j] > type ||
               (tipos[j] == type && strcasecmp(nombres[j], name) > 0))) {
            strcpy(nombres[j + 1], nombres[j]);
            tipos[j + 1] = tipos[j];
            --j;
        }
        strcpy(nombres[j + 1], name);
        tipos[j + 1] = type;
    }

    int count = n < max ? n : max;
    for (int i = 0; i < count; i++) {
        strcpy(entradas[i], nombres[i]);
        tipo[i] = tipos[i];
    }
    return count;
}

/* El navegador musical conserva su contrato anterior: carpetas + MP3. */
int hal_sd_entradas(const char *dir, char entradas[][72], uint8_t tipo[], int max)
{
    static char nombres[96][72];
    static uint8_t tipos[96];
    int count = hal_sd_medias(dir, nombres, tipos, 96);
    if (count < 0) return count;
    int out = 0;
    for (int i = 0; i < count && out < max; i++) {
        if (tipos[i] == HAL_SD_CARPETA || tipos[i] == HAL_SD_MP3) {
            strcpy(entradas[out], nombres[i]);
            tipo[out++] = tipos[i] == HAL_SD_CARPETA ? 0 : 1;
        }
    }
    return out;
}

void hal_sd_ruta(const char *dir, const char *nombre, char *destino, size_t tam)
{
    const char *directorio = dir == NULL ? "" : dir;
    if (directorio[0] == '\0') {
        snprintf(destino, tam, "/%s", nombre);
    } else if (directorio[0] == '/') {
        snprintf(destino, tam, "%s/%s", directorio, nombre);
    } else {
        snprintf(destino, tam, "/%s/%s", directorio, nombre);
    }
}

/* The LVGL loopTask has a limited stack. Keep per-depth scan workspaces
 * in static storage instead of allocating ~1.8 KB in every recursive frame.
 * Six levels are enough because depth > 5 is rejected below. */
static char buscar_nombres[6][24][72];
static uint8_t buscar_tipos[6][24];
static char buscar_subdirs[6][192];

static bool buscar_primero_rec(const char *dir, uint8_t wanted, char *destino, size_t tam, uint8_t depth)
{
    if (depth > 5) return false;
    char (*nombres)[72] = buscar_nombres[depth];
    uint8_t *tipos = buscar_tipos[depth];
    int n = hal_sd_medias(dir, nombres, tipos, 24);
    if (n <= 0) return false;
    for (int i = 0; i < n; ++i) {
        if (tipos[i] == HAL_SD_CARPETA) {
            char *subdir = buscar_subdirs[depth];
            if (dir == NULL || dir[0] == '\0') snprintf(subdir, sizeof(buscar_subdirs[depth]), "%s", nombres[i]);
            else snprintf(subdir, sizeof(buscar_subdirs[depth]), "%s/%s", dir, nombres[i]);
            if (buscar_primero_rec(subdir, wanted, destino, tam, depth + 1)) return true;
        } else if (tipos[i] == wanted) {
            hal_sd_ruta(dir, nombres[i], destino, tam);
            return true;
        }
    }
    return false;
}

bool hal_sd_buscar_primero(uint8_t tipo, char *ruta, size_t tam)
{
    if (ruta == NULL || tam == 0 || !sd_montada) return false;
    ruta[0] = '\0';
    return buscar_primero_rec("", tipo, ruta, tam, 0);
}

/* Recorre la tarjeta completa sin limitarse a la carpeta de la última foto.
 * Se mantienen abiertos los iteradores de directorio durante la recursión;
 * así no hacen falta grandes matrices temporales en la pila de la tarea LVGL. */
static void recopilar_fotos_rec(const char *dir, char rutas[][160], int max,
                                int *cantidad, uint8_t profundidad)
{
    if (profundidad > 5 || *cantidad >= max) return;
    String ruta_dir = (dir == NULL || dir[0] == '\0')
        ? String("/") : String("/") + dir;
    File carpeta = TARJETA.open(ruta_dir);
    if (!carpeta || !carpeta.isDirectory()) {
        if (carpeta) carpeta.close();
        return;
    }

    File entrada;
    while (*cantidad < max && (entrada = carpeta.openNextFile())) {
        char nombre[72];
        const char *completo = entrada.name();
        const char *base = strrchr(completo, '/');
        base = base != NULL ? base + 1 : completo;
        strncpy(nombre, base, sizeof(nombre) - 1);
        nombre[sizeof(nombre) - 1] = '\0';
        bool es_carpeta = entrada.isDirectory();
        entrada.close();
        if (nombre[0] == '\0' || nombre[0] == '.') continue;

        char relativa[192];
        if (dir == NULL || dir[0] == '\0')
            snprintf(relativa, sizeof(relativa), "%s", nombre);
        else
            snprintf(relativa, sizeof(relativa), "%s/%s", dir, nombre);

        if (es_carpeta) {
            recopilar_fotos_rec(relativa, rutas, max, cantidad, profundidad + 1);
        } else if (extension_is(nombre, ".jpg") || extension_is(nombre, ".jpeg")) {
            snprintf(rutas[*cantidad], 160, "/%s", relativa);
            (*cantidad)++;
        }
    }
    carpeta.close();
}

int hal_sd_fotos(char rutas[][160], int max)
{
    if (!sd_montada || rutas == NULL || max <= 0) return 0;
    int cantidad = 0;
    recopilar_fotos_rec("", rutas, max, &cantidad, 0);
    /* Orden estable para que el recorrido sea predecible entre reinicios. */
    for (int i = 1; i < cantidad; ++i) {
        char actual[160];
        strcpy(actual, rutas[i]);
        int j = i - 1;
        while (j >= 0 && strcasecmp(rutas[j], actual) > 0) {
            strcpy(rutas[j + 1], rutas[j]);
            --j;
        }
        strcpy(rutas[j + 1], actual);
    }
    return cantidad;
}

/* Abrir un fichero de la SD sin cargarlo entero en memoria. */
struct HalSdArchivo {
    File f;
};

HalSdArchivo *hal_sd_archivo_abrir(const char *ruta)
{
    if (!sd_montada || ruta == NULL) return NULL;
    const char *relativa = ruta[0] == '/' ? ruta + 1 : ruta;
    File f = TARJETA.open(String("/") + relativa, FILE_READ);
    if (!f || f.isDirectory()) {
        if (f) f.close();
        return NULL;
    }
    HalSdArchivo *archivo = new HalSdArchivo;
    if (archivo == NULL) {
        f.close();
        return NULL;
    }
    archivo->f = f;
    return archivo;
}

size_t hal_sd_archivo_leer(HalSdArchivo *archivo, void *destino, size_t bytes)
{
    return archivo != NULL && archivo->f ? archivo->f.read((uint8_t *)destino, bytes) : 0;
}

bool hal_sd_archivo_seek(HalSdArchivo *archivo, uint32_t posicion)
{
    return archivo != NULL && archivo->f && archivo->f.seek(posicion);
}

uint32_t hal_sd_archivo_tamano(HalSdArchivo *archivo)
{
    return archivo != NULL && archivo->f ? (uint32_t)archivo->f.size() : 0;
}

void hal_sd_archivo_cerrar(HalSdArchivo *archivo)
{
    if (archivo != NULL) {
        archivo->f.close();
        delete archivo;
    }
}
