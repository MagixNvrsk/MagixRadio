/**
 * Archivos del simulador.
 *
 *   - Memoria interna: carpeta data/ del proyecto (variable RADIO_DATA).
 *   - Tarjeta SD: carpeta sd/ del proyecto (variable RADIO_SD). Si la
 *     carpeta existe, el simulador hace como si hubiera tarjeta.
 *
 * Los datos se buscan primero en sd/radio/ y luego en data/.
 */
#include "hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <ctype.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

struct HalArchivo {
    FILE *f;
};

static std::string carpeta_data(void)
{
    const char *base = getenv("RADIO_DATA");
    return base ? base : "data";
}

static std::string carpeta_sd(void)
{
    const char *base = getenv("RADIO_SD");
    return base ? base : "sd";
}

bool hal_sd_presente(void)
{
    struct stat info;
    return stat(carpeta_sd().c_str(), &info) == 0 && (info.st_mode & S_IFDIR);
}

/* Abre un archivo de datos: primero en la SD (sd/radio/), luego en data/ */
static FILE *abrir_datos(const char *ruta)
{
    if (hal_sd_presente()) {
        FILE *f = fopen((carpeta_sd() + "/radio/" + ruta).c_str(), "rb");
        if (f != NULL) {
            return f;
        }
    }
    return fopen((carpeta_data() + "/" + ruta).c_str(), "rb");
}

static uint8_t *leer_entero(FILE *f, size_t *tam)
{
    fseek(f, 0, SEEK_END);
    long largo = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *datos = (uint8_t *)malloc(largo + 1);
    if (datos != NULL) {
        size_t leidos = fread(datos, 1, largo, f);
        datos[leidos] = 0; /* por comodidad, si es texto queda terminado en cero */
        *tam = leidos;
    }
    fclose(f);
    return datos;
}

uint8_t *hal_leer_archivo(const char *ruta, size_t *tam)
{
    FILE *f = abrir_datos(ruta);
    if (f == NULL) {
        fprintf(stderr, "No se encuentra %s\n", ruta);
        return NULL;
    }
    return leer_entero(f, tam);
}

HalArchivo *hal_archivo_abrir(const char *ruta)
{
    FILE *f = abrir_datos(ruta);
    if (f == NULL) {
        return NULL;
    }
    HalArchivo *archivo = (HalArchivo *)malloc(sizeof(HalArchivo));
    archivo->f = f;
    return archivo;
}

bool hal_archivo_linea(HalArchivo *archivo, char *linea, size_t tam)
{
    if (fgets(linea, (int)tam, archivo->f) == NULL) {
        return false;
    }
    size_t largo = strlen(linea);
    if (largo > 0 && linea[largo - 1] != '\n' && !feof(archivo->f)) {
        /* Línea más larga que el búfer: descartar el resto */
        int c;
        while ((c = fgetc(archivo->f)) != EOF && c != '\n') {
        }
    }
    while (largo > 0 && (linea[largo - 1] == '\n' || linea[largo - 1] == '\r')) {
        linea[--largo] = '\0';
    }
    return true;
}

size_t hal_archivo_leer(HalArchivo *archivo, void *destino, size_t n)
{
    return fread(destino, 1, n, archivo->f);
}

bool hal_archivo_leer_en(HalArchivo *archivo, uint32_t pos, void *destino, size_t n)
{
    return fseek(archivo->f, (long)pos, SEEK_SET) == 0 && fread(destino, 1, n, archivo->f) == n;
}

void hal_archivo_cerrar(HalArchivo *archivo)
{
    if (archivo != NULL) {
        fclose(archivo->f);
        free(archivo);
    }
}

uint8_t *hal_sd_leer(const char *ruta, size_t *tam)
{
    if (!hal_sd_presente()) {
        return NULL;
    }
    FILE *f = fopen((carpeta_sd() + "/" + ruta).c_str(), "rb");
    return f ? leer_entero(f, tam) : NULL;
}

bool hal_sd_escribir(const char *ruta, const char *texto)
{
    if (!hal_sd_presente()) {
        return false;
    }
    FILE *f = fopen((carpeta_sd() + "/" + ruta).c_str(), "wb");
    if (f == NULL) {
        return false;
    }
    fputs(texto, f);
    fclose(f);
    return true;
}

/* ---------- SD media listing for the desktop simulator ---------- */

static int compare_nocase_pc(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = tolower((unsigned char)*a++);
        int cb = tolower((unsigned char)*b++);
        if (ca != cb) return ca - cb;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static bool extension_is_pc(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    if (n <= e) return false;
    const char *a = name + n - e;
    for (size_t i = 0; i < e; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)ext[i])) return false;
    }
    return true;
}

int hal_sd_medias(const char *dir, char entradas[][72], uint8_t tipo[], int max)
{
    if (!hal_sd_presente()) return -1;
    std::string base = carpeta_sd();
    if (dir != NULL && dir[0] != '\0') {
        base += "/";
        base += dir[0] == '/' ? dir + 1 : dir;
    }
    char nombres[96][72];
    uint8_t tipos[96];
    int n = 0;
#ifdef _WIN32
    WIN32_FIND_DATAA entry;
    HANDLE search = FindFirstFileA((base + "\\*").c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return -1;
    do {
        const char *name = entry.cFileName;
        if (!name[0] || name[0] == '.') continue;
        bool folder = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        uint8_t type;
        if (folder) type = HAL_SD_CARPETA;
        else if (extension_is_pc(name, ".mp3")) type = HAL_SD_MP3;
        else if (extension_is_pc(name, ".jpg") || extension_is_pc(name, ".jpeg")) type = HAL_SD_JPEG;
        else if (extension_is_pc(name, ".avi")) type = HAL_SD_AVI;
        else continue;
        if (n >= 96) break;
        strncpy(nombres[n], name, sizeof(nombres[n]) - 1);
        nombres[n][sizeof(nombres[n]) - 1] = '\0';
        tipos[n++] = type;
    } while (FindNextFileA(search, &entry));
    FindClose(search);
#else
    DIR *d = opendir(base.c_str());
    if (d == NULL) return -1;
    struct dirent *entry;
    while ((entry = readdir(d)) != NULL && n < 96) {
        const char *name = entry->d_name;
        if (!name[0] || name[0] == '.') continue;
        std::string full = base + "/" + name;
        struct stat info;
        if (stat(full.c_str(), &info) != 0) continue;
        uint8_t type;
        if (S_ISDIR(info.st_mode)) type = HAL_SD_CARPETA;
        else if (extension_is_pc(name, ".mp3")) type = HAL_SD_MP3;
        else if (extension_is_pc(name, ".jpg") || extension_is_pc(name, ".jpeg")) type = HAL_SD_JPEG;
        else if (extension_is_pc(name, ".avi")) type = HAL_SD_AVI;
        else continue;
        strncpy(nombres[n], name, sizeof(nombres[n]) - 1);
        nombres[n][sizeof(nombres[n]) - 1] = '\0';
        tipos[n++] = type;
    }
    closedir(d);
#endif

    for (int i = 1; i < n; i++) {
        char name[72];
        strcpy(name, nombres[i]);
        uint8_t type = tipos[i];
        int j = i - 1;
        while (j >= 0 && (tipos[j] > type ||
               (tipos[j] == type && compare_nocase_pc(nombres[j], name) > 0))) {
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

int hal_sd_entradas(const char *dir, char entradas[][72], uint8_t tipo[], int max)
{
    char nombres[96][72];
    uint8_t tipos[96];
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

static bool buscar_primero_rec_pc(const char *dir, uint8_t wanted, char *destino, size_t tam, uint8_t depth)
{
    if (depth > 5) return false;
    char nombres[24][72];
    uint8_t tipos[24];
    int n = hal_sd_medias(dir, nombres, tipos, 24);
    if (n <= 0) return false;
    for (int i = 0; i < n; ++i) {
        if (tipos[i] == HAL_SD_CARPETA) {
            char subdir[192];
            if (dir == NULL || dir[0] == '\0') snprintf(subdir, sizeof(subdir), "%s", nombres[i]);
            else snprintf(subdir, sizeof(subdir), "%s/%s", dir, nombres[i]);
            if (buscar_primero_rec_pc(subdir, wanted, destino, tam, depth + 1)) return true;
        } else if (tipos[i] == wanted) {
            hal_sd_ruta(dir, nombres[i], destino, tam);
            return true;
        }
    }
    return false;
}

bool hal_sd_buscar_primero(uint8_t tipo, char *ruta, size_t tam)
{
    if (ruta == NULL || tam == 0 || !hal_sd_presente()) return false;
    ruta[0] = '\0';
    return buscar_primero_rec_pc("", tipo, ruta, tam, 0);
}

static void recopilar_fotos_rec_pc(const char *dir, char rutas[][160], int max,
                                   int *cantidad, uint8_t profundidad)
{
    if (profundidad > 5 || *cantidad >= max) return;
    char nombres[96][72];
    uint8_t tipos[96];
    int n = hal_sd_medias(dir, nombres, tipos, 96);
    if (n <= 0) return;
    for (int i = 0; i < n && *cantidad < max; ++i) {
        char relativa[192];
        if (dir == NULL || dir[0] == '\0')
            snprintf(relativa, sizeof(relativa), "%s", nombres[i]);
        else
            snprintf(relativa, sizeof(relativa), "%s/%s", dir, nombres[i]);
        if (tipos[i] == HAL_SD_CARPETA) {
            recopilar_fotos_rec_pc(relativa, rutas, max, cantidad, profundidad + 1);
        } else if (tipos[i] == HAL_SD_JPEG) {
            snprintf(rutas[*cantidad], 160, "/%s", relativa);
            (*cantidad)++;
        }
    }
}

int hal_sd_fotos(char rutas[][160], int max)
{
    if (rutas == NULL || max <= 0 || !hal_sd_presente()) return 0;
    int cantidad = 0;
    recopilar_fotos_rec_pc("", rutas, max, &cantidad, 0);
    for (int i = 1; i < cantidad; ++i) {
        char actual[160];
        strcpy(actual, rutas[i]);
        int j = i - 1;
        while (j >= 0 && compare_nocase_pc(rutas[j], actual) > 0) {
            strcpy(rutas[j + 1], rutas[j]);
            --j;
        }
        strcpy(rutas[j + 1], actual);
    }
    return cantidad;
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

/* Stream a file from the simulator's SD folder without reading it all at once. */
struct HalSdArchivo {
    FILE *f;
};

HalSdArchivo *hal_sd_archivo_abrir(const char *ruta)
{
    if (!hal_sd_presente() || ruta == NULL) return NULL;
    const char *relativa = ruta[0] == '/' ? ruta + 1 : ruta;
    FILE *f = fopen((carpeta_sd() + "/" + relativa).c_str(), "rb");
    if (f == NULL) return NULL;
    HalSdArchivo *archivo = (HalSdArchivo *)malloc(sizeof(HalSdArchivo));
    if (archivo == NULL) {
        fclose(f);
        return NULL;
    }
    archivo->f = f;
    return archivo;
}

size_t hal_sd_archivo_leer(HalSdArchivo *archivo, void *destino, size_t bytes)
{
    return archivo != NULL && archivo->f != NULL ? fread(destino, 1, bytes, archivo->f) : 0;
}

bool hal_sd_archivo_seek(HalSdArchivo *archivo, uint32_t posicion)
{
    return archivo != NULL && archivo->f != NULL && fseek(archivo->f, (long)posicion, SEEK_SET) == 0;
}

uint32_t hal_sd_archivo_tamano(HalSdArchivo *archivo)
{
    if (archivo == NULL || archivo->f == NULL) return 0;
    long actual = ftell(archivo->f);
    if (fseek(archivo->f, 0, SEEK_END) != 0) return 0;
    long tam = ftell(archivo->f);
    fseek(archivo->f, actual, SEEK_SET);
    return tam > 0 ? (uint32_t)tam : 0;
}

void hal_sd_archivo_cerrar(HalSdArchivo *archivo)
{
    if (archivo != NULL) {
        if (archivo->f != NULL) fclose(archivo->f);
        free(archivo);
    }
}
