#include "data.h"
#include "time_zones.h"
#include "settings.h"

#include <time.h>
#include "hal.h"
#include "language.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Copy JSON text into a fixed-size char[] without exceeding its capacity. */
static void copiar(char *destino, size_t tam, JsonVariantConst origen)
{
    const char *texto = origen | "";
    strncpy(destino, texto, tam - 1);
    destino[tam - 1] = '\0';
}

/* Adapter that lets ArduinoJson read directly from a HAL file. */
struct LectorArchivo {
    HalArchivo *archivo;
    int read()
    {
        uint8_t c;
        return hal_archivo_leer(archivo, &c, 1) == 1 ? c : -1;
    }
    size_t readBytes(char *destino, size_t n)
    {
        return hal_archivo_leer(archivo, destino, n);
    }
};

/* Parse JSON incrementally from a file instead of loading it all into RAM
 * (on the board, with audio playing, there is no contiguous 30 KB free).
 * If provided, the filter keeps only the fields we need. */
static bool leer_json(const char *ruta, JsonDocument &doc, JsonDocument *filtro = NULL)
{
    HalArchivo *archivo = hal_archivo_abrir(ruta);
    if (archivo == NULL) {
        printf("No se encuentra %s\n", ruta);
        return false;
    }
    LectorArchivo lector{archivo};
    DeserializationError error = filtro != NULL
                                     ? deserializeJson(doc, lector, DeserializationOption::Filter(*filtro))
                                     : deserializeJson(doc, lector);
    hal_archivo_cerrar(archivo);
    if (error) {
        printf("%s: %s\n", ruta, error.c_str());
        return false;
    }
    return true;
}

bool datos_cargar_indice(IndiceMundo *indice)
{
    memset(indice, 0, sizeof(IndiceMundo));

    /* We only need the region fields, not the list of countries. */
    JsonDocument filtro;
    filtro["mundo"] = true;
    JsonObject f = filtro["regiones"][0].to<JsonObject>();
    f["id"] = true;
    f["nombre"] = true;
    f["nombre_en"] = true;
    f["indice"] = true;
    f["imagen"] = true;
    f["zonas"] = true;

    JsonDocument doc;
    if (!leer_json("regiones.json", doc, &filtro)) {
        return false;
    }

    JsonObjectConst mundo = doc["mundo"];
    copiar(indice->imagen, sizeof(indice->imagen), mundo["imagen"]);
    copiar(indice->zonas, sizeof(indice->zonas), mundo["zonas"]);
    indice->ancho = mundo["ancho"] | 0;
    indice->alto = mundo["alto"] | 0;

    for (JsonObjectConst r : doc["regiones"].as<JsonArrayConst>()) {
        if (indice->num_regiones >= MAX_REGIONES) {
            break;
        }
        Region *region = &indice->regiones[indice->num_regiones++];
        copiar(region->id, sizeof(region->id), r["id"]);
        copiar(region->nombre, sizeof(region->nombre), language_ru ? r["nombre"] : r["nombre_en"]);
        copiar(region->imagen, sizeof(region->imagen), r["imagen"]);
        copiar(region->zonas, sizeof(region->zonas), r["zonas"]);
        region->indice = r["indice"] | 0;
    }
    return true;
}

const Region *datos_region_por_indice(const IndiceMundo *indice, uint8_t color)
{
    for (uint8_t i = 0; i < indice->num_regiones; i++) {
        if (indice->regiones[i].indice == color) {
            return &indice->regiones[i];
        }
    }
    return NULL;
}

/* Recorre emisoras/indice.txt («código<TAB>número» por línea) llamando a
 * visitar(código, número, dato) en cada país. Se lee línea a línea: apenas
 * gasta RAM. Devuelve false si no existe el índice. */
static bool recorrer_indice(void (*visitar)(const char *, int, void *), void *dato)
{
    HalArchivo *archivo = hal_archivo_abrir("emisoras/indice.txt");
    if (archivo == NULL) {
        return false;
    }
    char linea[24];
    while (hal_archivo_linea(archivo, linea, sizeof(linea))) {
        char *tab = strchr(linea, '\t');
        if (tab != NULL) {
            *tab = '\0';
            visitar(linea, atoi(tab + 1), dato);
        }
    }
    hal_archivo_cerrar(archivo);
    return true;
}

static void anotar_cuenta(const char *codigo, int numero, void *dato)
{
    ListaPaises *lista = (ListaPaises *)dato;
    for (uint8_t i = 0; i < lista->num; i++) {
        if (strcmp(lista->paises[i].codigo, codigo) == 0) {
            lista->paises[i].emisoras = (uint8_t)(numero > 255 ? 255 : numero);
        }
    }
}

/* Fill in the station count for each country. If the index is missing,
 * assume every country has at least one station so navigation remains usable. */
static void contar_emisoras(ListaPaises *lista)
{
    if (!recorrer_indice(anotar_cuenta, lista)) {
        for (uint8_t i = 0; i < lista->num; i++) {
            lista->paises[i].emisoras = 1;
        }
    }
}

/* Letra base de un carácter para ordenar sin tildes: los acentuados de
 * Latin-1 en UTF-8 (0xC3 0x80..0xBF) se reducen a su letra sin tilde y
 * el cirílico se pasa a mayúscula (Ё/ё cuentan como Е) */
static char letra_base(const unsigned char **p)
{
    unsigned char c = **p;
    (*p)++;
    if (c == 0xC3 && **p >= 0x80 && **p <= 0xBF) {
        static const char tabla[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
        c = (unsigned char)tabla[**p - 0x80];
        (*p)++;
    } else if ((c == 0xD0 || c == 0xD1) && **p >= 0x80 && **p <= 0xBF) {
        unsigned int cp = (unsigned int)((c & 0x1F) << 6) | (unsigned int)(**p & 0x3F);
        (*p)++;
        if (cp == 0x401 || cp == 0x451) {
            cp = 0x415;  /* Ё/ё se ordenan como Е */
        }
        if (cp >= 0x430 && cp <= 0x44F) {
            cp -= 0x20;  /* а..я -> А..Я */
        }
        if (cp >= 0x410 && cp <= 0x42F) {
            c = (unsigned char)(cp - 0x410 + 0x10);  /* А..Я: orden alfabético */
        } else {
            c = '?';
        }
    }
    return (char)((c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c);
}

static int comparar_nombres(const char *a, const char *b)
{
    const unsigned char *pa = (const unsigned char *)a, *pb = (const unsigned char *)b;
    while (*pa && *pb) {
        char ca = letra_base(&pa), cb = letra_base(&pb);
        if (ca != cb) {
            return ca - cb;
        }
    }
    return *pa - *pb;
}

/* Orden alfabético (inserción: son pocos países por región) */
static void ordenar_paises(ListaPaises *lista)
{
    for (uint8_t i = 1; i < lista->num; i++) {
        Pais clave = lista->paises[i];
        int j = i - 1;
        while (j >= 0 && comparar_nombres(lista->paises[j].nombre, clave.nombre) > 0) {
            lista->paises[j + 1] = lista->paises[j];
            j--;
        }
        lista->paises[j + 1] = clave;
    }
}

bool datos_cargar_paises(const char *id_region, ListaPaises *lista)
{
    memset(lista, 0, sizeof(ListaPaises));

    /* Solo los países de esta región (regiones/<id>.json, 1–3 KB): leer el
     * índice completo no cabe en la placa con el audio sonando */
    char ruta[48];
    snprintf(ruta, sizeof(ruta), "regiones/%s.json", id_region);
    JsonDocument doc;
    if (!leer_json(ruta, doc)) {
        return false;
    }
    for (JsonObjectConst p : doc.as<JsonArrayConst>()) {
        if (lista->num >= MAX_PAISES) {
            break;
        }
        Pais *pais = &lista->paises[lista->num++];
        copiar(pais->codigo, sizeof(pais->codigo), p["codigo"]);
        copiar(pais->nombre, sizeof(pais->nombre), language_ru ? p["nombre"] : p["en"]);
        pais->indice = p["indice"] | 0;
    }
    /* Los archivos vienen en orden alfabético español; se reordena en el idioma activo */
    ordenar_paises(lista);
    contar_emisoras(lista);
    return true;
}

const Pais *datos_pais_por_indice(const ListaPaises *lista, uint8_t color)
{
    for (uint8_t i = 0; i < lista->num; i++) {
        if (lista->paises[i].indice == color) {
            return &lista->paises[i];
        }
    }
    return NULL;
}

bool datos_cargar_emisoras(const char *codigo, ListaEmisoras *lista)
{
    memset(lista, 0, sizeof(ListaEmisoras));

    char ruta[32];
    snprintf(ruta, sizeof(ruta), "emisoras/%s.json", codigo);
    JsonDocument doc;
    if (!leer_json(ruta, doc)) {
        return false;
    }

    JsonArrayConst arr = doc.as<JsonArrayConst>();
    lista->emisoras = (Emisora *)calloc(arr.size(), sizeof(Emisora));
    if (lista->emisoras == NULL) {
        return false;
    }
    for (JsonObjectConst e : arr) {
        Emisora *emisora = &lista->emisoras[lista->num++];
        copiar(emisora->nombre, sizeof(emisora->nombre), e["n"]);
        copiar(emisora->url, sizeof(emisora->url), e["u"]);
        copiar(emisora->codec, sizeof(emisora->codec), e["c"]);
        emisora->bitrate = e["b"] | 0;
    }
    return true;
}

void datos_liberar_emisoras(ListaEmisoras *lista)
{
    free(lista->emisoras);
    lista->emisoras = NULL;
    lista->num = 0;
}

/* Busca el nombre de un país en regiones.json */
const char *datos_zona_pais(const char *codigo)
{
    for (size_t i = 0; i < sizeof(ZONAS) / sizeof(ZONAS[0]); i++) {
        if (strcmp(ZONAS[i].codigo, codigo) == 0) {
            const ZonaPais *z = &ZONAS[i];
            return z->hasta != 0 && (uint32_t)time(NULL) >= z->hasta ? z->despues : z->regla;
        }
    }
    return NULL;
}

bool datos_buscar_pais(const char *codigo, Pais *pais)
{
    /* paises.txt: «código<TAB>español<TAB>inglés» por línea; se lee línea a línea */
    HalArchivo *archivo = hal_archivo_abrir("paises.txt");
    if (archivo == NULL) {
        return false;
    }
    char linea[120];
    bool encontrado = false;
    while (!encontrado && hal_archivo_linea(archivo, linea, sizeof(linea))) {
        char *tab = strchr(linea, '\t');
        if (tab == NULL) {
            continue;
        }
        *tab = '\0';
        if (strcmp(linea, codigo) == 0) {
            char *nombre = tab + 1;
            char *tab_en = strchr(nombre, '\t');
            if (tab_en != NULL) {
                *tab_en = '\0';
                if (!language_ru) {
                    nombre = tab_en + 1;
                }
            }
            memset(pais, 0, sizeof(Pais));
            strncpy(pais->codigo, linea, sizeof(pais->codigo) - 1);
            strncpy(pais->nombre, nombre, sizeof(pais->nombre) - 1);
            encontrado = true;
        }
    }
    hal_archivo_cerrar(archivo);
    return encontrado;
}

const Region *datos_region_de_pais(const IndiceMundo *indice, const char *codigo)
{
    char buscado[20];
    snprintf(buscado, sizeof(buscado), "\"codigo\":\"%s\"", codigo);
    for (uint8_t i = 0; i < indice->num_regiones; i++) {
        const Region *region = &indice->regiones[i];
        char ruta[48];
        snprintf(ruta, sizeof(ruta), "regiones/%s.json", region->id);
        size_t tam = 0;
        char *texto = (char *)hal_leer_archivo(ruta, &tam);
        if (texto == NULL) {
            continue;
        }
        bool esta = strstr(texto, buscado) != NULL;
        free(texto);
        if (esta) {
            return region;
        }
    }
    return NULL;
}

/* Para elegir país al azar: primero se cuentan los que tienen emisoras y
 * luego se recorre el índice otra vez hasta llegar al elegido */
typedef struct {
    size_t contador;      /* países con emisoras vistos hasta ahora */
    size_t elegido;       /* posición elegida (en la segunda pasada) */
    char codigo[3];       /* resultado */
} Sorteo;

static void contar_con_emisoras(const char *codigo, int numero, void *dato)
{
    (void)codigo;
    ((Sorteo *)dato)->contador += (numero > 0);
}

static void buscar_elegido(const char *codigo, int numero, void *dato)
{
    Sorteo *s = (Sorteo *)dato;
    if (numero > 0 && s->contador++ == s->elegido) {
        strncpy(s->codigo, codigo, sizeof(s->codigo) - 1);
    }
}

bool datos_emisora_aleatoria(Emisora *emisora, Pais *pais)
{
    Sorteo sorteo;
    memset(&sorteo, 0, sizeof(sorteo));
    if (!recorrer_indice(contar_con_emisoras, &sorteo) || sorteo.contador == 0) {
        return false;
    }
    size_t con_emisoras = sorteo.contador;

    /* Se intenta unas cuantas veces por si algún archivo falla */
    for (int intento = 0; intento < 5; intento++) {
        memset(&sorteo, 0, sizeof(sorteo));
        sorteo.elegido = hal_aleatorio() % con_emisoras;
        recorrer_indice(buscar_elegido, &sorteo);
        const char *codigo = sorteo.codigo;
        ListaEmisoras lista;
        if (codigo[0] == '\0' || !datos_cargar_emisoras(codigo, &lista) || lista.num == 0) {
            continue;
        }
        *emisora = lista.emisoras[hal_aleatorio() % lista.num];
        datos_liberar_emisoras(&lista);
        if (intento < 4 && ajustes_emisora_floja(emisora->url)) {
            continue;  /* mejor otra; la última vez se acepta la que salga */
        }
        if (!datos_buscar_pais(codigo, pais)) {
            memset(pais, 0, sizeof(Pais));
            strncpy(pais->codigo, codigo, sizeof(pais->codigo) - 1);
            strncpy(pais->nombre, codigo, sizeof(pais->nombre) - 1);
        }
        return true;
    }
    return false;
}

/* ---------- Búsqueda y géneros ---------- */

/* Misma tabla de letras que GENEROS en tools/build_stations.py */
const Genero GENEROS[] = {
    {'p', "Pop & hits", "Поп и хиты"},
    {'r', "Rock", "Рок"},
    {'n', "News & talk", "Новости и ток-шоу"},
    {'d', "Sports", "Спорт"},
    {'j', "Jazz, blues & soul", "Джаз, блюз и соул"},
    {'c', "Classical", "Классика"},
    {'e', "Electronic & dance", "Электронная и танцевальная"},
    {'l', "Latin", "Латина"},
    {'h', "Hip-hop & R&B", "Хип-хоп и R&B"},
    {'o', "Oldies & classics", "Хиты из прошлого"},
    {'f', "Religious", "Религиозная"},
    {'t', "Folk, country & traditional", "Фолк и кантри"},
    {'a', "Chill & lounge", "Чилл-аут и лаунж"},
};
const int NUM_GENEROS = sizeof(GENEROS) / sizeof(GENEROS[0]);

#define MAX_PALABRAS 6

/* Separa la línea de buscar.txt en sus 5 campos (modifica la línea) */
static bool campos(char *linea, char *partes[5])
{
    int n = 0;
    partes[n++] = linea;
    for (char *p = linea; *p && n < 5; p++) {
        if (*p == '\t') {
            *p = '\0';
            partes[n++] = p + 1;
        }
    }
    return n == 5;
}

int datos_buscar(const char *texto, char genero, Resultado *resultados, int max)
{
    /* El texto tecleado se pasa a minúsculas y se parte en palabras.
     * El teclado solo tiene letras sin tilde, números y espacio, igual que
     * el campo «nombre para buscar» de buscar.txt. */
    char consulta[64];
    size_t i = 0;
    for (; texto[i] && i < sizeof(consulta) - 1; i++) {
        char c = texto[i];
        consulta[i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    consulta[i] = '\0';

    char *palabras[MAX_PALABRAS];
    int num_palabras = 0;
    for (char *p = strtok(consulta, " "); p && num_palabras < MAX_PALABRAS; p = strtok(NULL, " ")) {
        palabras[num_palabras++] = p;
    }
    if (num_palabras == 0 && genero == 0) {
        return 0;
    }

    HalArchivo *archivo = hal_archivo_abrir("buscar.txt");
    if (archivo == NULL) {
        return 0;
    }
    int encontrados = 0;
    char linea[200];
    while (encontrados < max && hal_archivo_linea(archivo, linea, sizeof(linea))) {
        char *partes[5];
        if (!campos(linea, partes)) {
            continue;
        }
        if (genero != 0 && strchr(partes[2], genero) == NULL) {
            continue;
        }
        bool vale = true;
        for (int k = 0; k < num_palabras && vale; k++) {
            vale = strstr(partes[3], palabras[k]) != NULL;
        }
        if (!vale) {
            continue;
        }
        Resultado *r = &resultados[encontrados++];
        strncpy(r->codigo, partes[0], sizeof(r->codigo) - 1);
        r->codigo[sizeof(r->codigo) - 1] = '\0';
        r->posicion = (uint16_t)atoi(partes[1]);
        strncpy(r->nombre, partes[4], sizeof(r->nombre) - 1);
        r->nombre[sizeof(r->nombre) - 1] = '\0';
    }
    hal_archivo_cerrar(archivo);
    return encontrados;
}

bool datos_emisora_de_resultado(const Resultado *resultado, Emisora *emisora, Pais *pais)
{
    ListaEmisoras lista;
    if (!datos_cargar_emisoras(resultado->codigo, &lista)) {
        return false;
    }
    bool ok = resultado->posicion < lista.num;
    if (ok) {
        *emisora = lista.emisoras[resultado->posicion];
    }
    datos_liberar_emisoras(&lista);
    if (ok && !datos_buscar_pais(resultado->codigo, pais)) {
        memset(pais, 0, sizeof(Pais));
        strncpy(pais->codigo, resultado->codigo, sizeof(pais->codigo) - 1);
        strncpy(pais->nombre, resultado->codigo, sizeof(pais->nombre) - 1);
    }
    return ok;
}

/* ---------- Emisoras propias («Mis emisoras») ---------- */

bool datos_hay_mis_emisoras(void)
{
    ListaEmisoras lista;
    bool hay = datos_cargar_mis_emisoras(&lista);
    datos_liberar_emisoras(&lista);
    return hay;
}

bool datos_cargar_mis_emisoras(ListaEmisoras *lista)
{
    memset(lista, 0, sizeof(ListaEmisoras));
    char *texto = hal_mis_emisoras_leer();
    if (texto == NULL) {
        return false;
    }
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, texto);
    free(texto);
    JsonArrayConst filas = doc.as<JsonArrayConst>();
    if (error || filas.size() == 0) {
        return false;
    }
    lista->emisoras = (Emisora *)calloc(filas.size(), sizeof(Emisora));
    if (lista->emisoras == NULL) {
        return false;
    }
    for (JsonObjectConst f : filas) {
        const char *url = f["u"] | "";
        if (lista->num >= MAX_MIS_EMISORAS ||
            (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0)) {
            continue;
        }
        Emisora *e = &lista->emisoras[lista->num++];
        strncpy(e->nombre, f["n"] | "?", sizeof(e->nombre) - 1);  /* la página ya lo recorta */
        strncpy(e->url, url, sizeof(e->url) - 1);
        strncpy(e->codec, f["c"] | "?", sizeof(e->codec) - 1);
        e->bitrate = f["b"] | 0;
    }
    return lista->num > 0;
}
