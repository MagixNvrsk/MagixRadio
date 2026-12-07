/**
 * Sleep screen: after ajustes.reposo_s seconds without input, it dims the
 * display and cycles through these pages, fading every 10 seconds:
 *   1. large clock, date and currently playing station;
 *   2. weather: current conditions and the next 3 days;
 *   3. air quality, sunrise and sunset.
 * Pages 2 and 3 appear only after their data has arrived (tiempo.cpp).
 * Each page is shifted by a few pixels to prevent screen burn-in. The offset
 * changes while the display is faded to black, so the movement is not visible.
 * Touching the screen dismisses it and returns to the previous screen.
 *
 * The screen is drawn on LVGL's top layer (lv_layer_top), above every other
 * screen, so navigation is unaffected. The corner icons (bateria.cpp) are
 * brought in front of this layer (bateria_al_frente), keeping them in the
 * same corner and position on all three pages as on the other screens.
 */
#include "ui.h"
#include "nav.h"
#include "common.h"
#include "battery.h"
#include "settings.h"
#include "alarms.h"
#include "hal.h"
#include "language.h"
#include "radio_time.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#ifdef RADIO_ESP32
#include <JPEGDEC.h>
#include <esp_heap_caps.h>
#endif

#define PERIODO_REPOSO 1000   /* ms entre actualizaciones */
#define BRILLO_REPOSO  25     /* % de brillo en reposo */
#define BRILLO_NORMAL  100
#define SEGUNDOS_PAGINA 10    /* cada cuánto cambia de página */
#define DERIVA_X 10           /* hasta cuántos píxeles se mueve cada página */
#define DERIVA_Y 8
#define FUNDIDO_MS 500

#define COLOR_RELOJ 0xDDFBFA  /* blanco cálido, como una radio de válvulas */

#define ICONO_UBICACION "\xEF\x8F\x85"  /* f3c5 */
#define ICONO_HOJA      "\xEF\x81\xAC"  /* f06c */
#define ICONO_ARRIBA    "\xEF\x81\xA2"  /* f062 */
#define ICONO_ABAJO     "\xEF\x81\xA3"  /* f063 */
#define ICONO_SOL       "\xEF\x86\x85"  /* f185 */

enum { PAG_RELOJ, PAG_TIEMPO, PAG_AIRE, PAG_FOTOS, NUM_PAGINAS };

static lv_obj_t *capa;
static lv_obj_t *lienzo;                 /* contiene las páginas */
static lv_obj_t *pagina[NUM_PAGINAS];
static int visible;
static uint32_t segundos;                /* seconds since the screen went to sleep */
static bool reposo_bloqueado;              /* media playback keeps the screen awake */

/* Clock page */
static lv_obj_t *reloj, *fecha, *emisora, *cancion, *resumen;
static char ultimo_titulo[140];
static bool icono_abajo;   /* Is the corner icon visible? (battery or Wi-Fi) */

/* Página del tiempo */
static lv_obj_t *ciudad, *icono, *temperatura, *estado_cielo;
static lv_obj_t *dia_nombre[DIAS_PREVISION - 1], *dia_icono[DIAS_PREVISION - 1], *dia_temps[DIAS_PREVISION - 1];
static bool icono_tiempo;  /* ¿se ve el icono de la esquina? (batería o WiFi) */

/* Página del aire */
static lv_obj_t *aire_nivel, *aire_valores, *aire_marca, *sol;

/* Página de fotos: usa la carpeta de la última foto abierta en el visor. */
static lv_obj_t *foto_imagen, *foto_aviso;
static char directorio_fotos[120];
static char nombre_ultima_foto[72];
static char fotos[60][72];
static uint8_t tipos_foto[60];
static int num_fotos, indice_foto = -1;
static bool foto_ajustes_pendientes;
static uint16_t *pixeles_foto;
static lv_img_dsc_t descriptor_foto;
#ifdef RADIO_ESP32
static int foto_ancho_origen, foto_alto_origen, foto_ancho, foto_alto, foto_x, foto_y;
static int dibujar_bloque_foto(JPEGDRAW *bloque)
{
    uint16_t *destino = (uint16_t *)bloque->pUser;
    if (destino == NULL || bloque->iBpp != 16 || foto_ancho_origen <= 0 || foto_alto_origen <= 0) return 0;
    const uint16_t *origen = (const uint16_t *)bloque->pPixels;
    for (int y = 0; y < bloque->iHeight; ++y) {
        int dy = foto_y + ((bloque->y + y) * foto_alto) / foto_alto_origen;
        if (dy < 0 || dy >= PANTALLA_ALTO) continue;
        for (int x = 0; x < bloque->iWidth; ++x) {
            int dx = foto_x + ((bloque->x + x) * foto_ancho) / foto_ancho_origen;
            if (dx >= 0 && dx < PANTALLA_ANCHO)
                destino[dy * PANTALLA_ANCHO + dx] = origen[y * bloque->iWidth + x];
        }
    }
    return 1;
}
#endif

static void liberar_foto(void)
{
    if (foto_imagen != NULL) lv_img_set_src(foto_imagen, NULL);
    if (pixeles_foto != NULL) {
        free(pixeles_foto);
        pixeles_foto = NULL;
    }
    memset(&descriptor_foto, 0, sizeof(descriptor_foto));
}

static bool mostrar_foto(int indice)
{
#ifdef RADIO_ESP32
    if (indice < 0 || indice >= num_fotos || foto_imagen == NULL) return false;
    char ruta[160];
    hal_sd_ruta(directorio_fotos, fotos[indice], ruta, sizeof(ruta));
    /* hal_sd_leer espera una ruta relativa: hal_sd_ruta devuelve una ruta
     * con barra inicial. Evitar que se abra "//carpeta/foto.jpg". */
    size_t tam = 0;
    uint8_t *jpg = hal_sd_leer(ruta[0] == '/' ? ruta + 1 : ruta, &tam);
    if (jpg == NULL || tam < 4 || tam > 8U * 1024U * 1024U || jpg[0] != 0xFF || jpg[1] != 0xD8) {
        if (jpg != NULL) free(jpg);
        return false;
    }
    liberar_foto();
    pixeles_foto = (uint16_t *)heap_caps_malloc(PANTALLA_ANCHO * PANTALLA_ALTO * sizeof(uint16_t),
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pixeles_foto == NULL) pixeles_foto = (uint16_t *)malloc(PANTALLA_ANCHO * PANTALLA_ALTO * sizeof(uint16_t));
    if (pixeles_foto == NULL) { free(jpg); return false; }
    memset(pixeles_foto, 0, PANTALLA_ANCHO * PANTALLA_ALTO * sizeof(uint16_t));
    static JPEGDEC decodificador;
    if (!decodificador.openRAM(jpg, (int)tam, dibujar_bloque_foto)) {
        free(jpg); liberar_foto(); return false;
    }
    int divisor = 1;
    int lado = decodificador.getWidth() > decodificador.getHeight()
        ? decodificador.getWidth() : decodificador.getHeight();
    if (lado > 1792) divisor = 8;
    else if (lado > 896) divisor = 4;
    else if (lado > 448) divisor = 2;
    foto_ancho_origen = (decodificador.getWidth() + divisor - 1) / divisor;
    foto_alto_origen = (decodificador.getHeight() + divisor - 1) / divisor;
    if (foto_ancho_origen <= 0 || foto_alto_origen <= 0) {
        decodificador.close(); free(jpg); liberar_foto(); return false;
    }
    float escala_x = (float)PANTALLA_ANCHO / foto_ancho_origen;
    float escala_y = (float)PANTALLA_ALTO / foto_alto_origen;
    float escala = escala_x < escala_y ? escala_x : escala_y;
    foto_ancho = (int)(foto_ancho_origen * escala + 0.5f);
    foto_alto = (int)(foto_alto_origen * escala + 0.5f);
    foto_x = (PANTALLA_ANCHO - foto_ancho) / 2;
    foto_y = (PANTALLA_ALTO - foto_alto) / 2;
    decodificador.setPixelType(RGB565_LITTLE_ENDIAN);
    decodificador.setUserPointer(pixeles_foto);
    int opcion = divisor == 8 ? JPEG_SCALE_EIGHTH : divisor == 4 ? JPEG_SCALE_QUARTER
               : divisor == 2 ? JPEG_SCALE_HALF : 0;
    bool ok = decodificador.decode(0, 0, opcion) == 1;
    decodificador.close();
    free(jpg);
    if (!ok) { liberar_foto(); return false; }
    memset(&descriptor_foto, 0, sizeof(descriptor_foto));
    descriptor_foto.header.cf = LV_IMG_CF_TRUE_COLOR;
    descriptor_foto.header.w = PANTALLA_ANCHO;
    descriptor_foto.header.h = PANTALLA_ALTO;
    descriptor_foto.data_size = PANTALLA_ANCHO * PANTALLA_ALTO * sizeof(uint16_t);
    descriptor_foto.data = (const uint8_t *)pixeles_foto;
    lv_img_set_src(foto_imagen, &descriptor_foto);
    if (foto_aviso != NULL) lv_obj_add_flag(foto_aviso, LV_OBJ_FLAG_HIDDEN);
    return true;
#else
    (void)indice;
    return false;
#endif
}

static bool hay_fotos_jpeg(void)
{
    for (int i = 0; i < num_fotos; ++i) {
        if (tipos_foto[i] == HAL_SD_JPEG) return true;
    }
    return false;
}

static void siguiente_foto(void)
{
    if (num_fotos <= 0) return;
    for (int paso = 1; paso <= num_fotos; ++paso) {
        int i = (indice_foto + paso) % num_fotos;
        if (tipos_foto[i] == HAL_SD_JPEG && mostrar_foto(i)) {
            indice_foto = i;
            hal_sd_ruta(directorio_fotos, fotos[i], ajustes.ultima_foto, sizeof(ajustes.ultima_foto));
            foto_ajustes_pendientes = true;
            return;
        }
    }
    if (foto_aviso != NULL) {
        lv_label_set_text(foto_aviso, TR("No readable JPEG photos", "Нет читаемых JPEG-фото"));
        lv_obj_clear_flag(foto_aviso, LV_OBJ_FLAG_HIDDEN);
    }
}

static void crear_fotos(lv_obj_t *p)
{
    foto_imagen = lv_img_create(p);
    lv_obj_set_pos(foto_imagen, 0, 0);
    foto_aviso = lv_label_create(p);
    lv_obj_set_width(foto_aviso, PANTALLA_ANCHO - 20);
    lv_obj_set_style_text_font(foto_aviso, &radio_20, 0);
    lv_obj_set_style_text_color(foto_aviso, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_align(foto_aviso, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(foto_aviso, "");
    lv_obj_center(foto_aviso);
#ifdef RADIO_ESP32
    if (ajustes.zastavka_foto) {
        /* ultima_foto хранит полный путь, выбранный в фотоплеере.
         * Ищем заставку в той же папке и начинаем с последнего открытого JPEG. */
        directorio_fotos[0] = '\\0';
        nombre_ultima_foto[0] = '\\0';
        if (ajustes.ultima_foto[0] != '\\0') {
            char guardada[sizeof(ajustes.ultima_foto)];
            strncpy(guardada, ajustes.ultima_foto, sizeof(guardada) - 1);
            guardada[sizeof(guardada) - 1] = '\\0';
            char *separador = strrchr(guardada, '/');
            if (separador != NULL) {
                *separador = '\\0';
                strncpy(directorio_fotos, guardada, sizeof(directorio_fotos) - 1);
                directorio_fotos[sizeof(directorio_fotos) - 1] = '\\0';
                strncpy(nombre_ultima_foto, separador + 1, sizeof(nombre_ultima_foto) - 1);
                nombre_ultima_foto[sizeof(nombre_ultima_foto) - 1] = '\\0';
            } else {
                strncpy(nombre_ultima_foto, guardada, sizeof(nombre_ultima_foto) - 1);
                nombre_ultima_foto[sizeof(nombre_ultima_foto) - 1] = '\\0';
            }
        }
        num_fotos = hal_sd_medias(directorio_fotos, fotos, tipos_foto, 60);
        /* Si la carpeta guardada ya no existe o no contiene JPEG, probar
         * la raíz de la tarjeta y después sus subcarpetas. */
        if (!hay_fotos_jpeg() && directorio_fotos[0] != '\\0') {
            directorio_fotos[0] = '\\0';
            num_fotos = hal_sd_medias(directorio_fotos, fotos, tipos_foto, 60);
        }
        if (!hay_fotos_jpeg() && hal_sd_presente()) {
            char raiz[60][72];
            uint8_t tipos_raiz[60];
            int cantidad = hal_sd_medias("", raiz, tipos_raiz, 60);
            for (int r = 0; r < cantidad && r < 60 && !hay_fotos_jpeg(); ++r) {
                if (tipos_raiz[r] != HAL_SD_CARPETA) continue;
                char carpeta[120];
                snprintf(carpeta, sizeof(carpeta), "%s", raiz[r]);
                int cantidad_carpeta = hal_sd_medias(carpeta, fotos, tipos_foto, 60);
                bool contiene_jpeg = false;
                for (int j = 0; j < cantidad_carpeta; ++j) {
                    if (tipos_foto[j] == HAL_SD_JPEG) {
                        contiene_jpeg = true;
                        break;
                    }
                }
                if (contiene_jpeg) {
                    strncpy(directorio_fotos, carpeta, sizeof(directorio_fotos) - 1);
                    directorio_fotos[sizeof(directorio_fotos) - 1] = '\\0';
                    num_fotos = cantidad_carpeta;
                }
            }
        }
        if (!hay_fotos_jpeg()) {
            lv_label_set_text(foto_aviso, hal_sd_presente()
                ? TR("No JPEG photos found on the SD card", "На карте не найдены фотографии JPEG")
                : TR("Insert an SD card with JPEG photos", "Вставьте карту microSD с фотографиями JPEG"));
        } else {
            indice_foto = -1;
            for (int i = 0; i < num_fotos; ++i) {
                if (tipos_foto[i] == HAL_SD_JPEG &&
                    nombre_ultima_foto[0] != '\\0' &&
                    strcasecmp(fotos[i], nombre_ultima_foto) == 0) {
                    indice_foto = i;
                    break;
                }
            }
            if (indice_foto >= 0 && mostrar_foto(indice_foto)) {
                /* Последнее фото уже показано; слайд-шоу продолжится со следующего. */
            } else {
                siguiente_foto();
            }
        }
    }
#else
    lv_label_set_text(foto_aviso, TR("Photo slideshow is available on the radio",
                                     "Слайд-шоу доступно на устройстве"));
#endif
}


static const char *nombre_dia(int d, bool corto)
{
    static const char *const EN[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const ES[] = {"воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота"};
    static const char *const EN_C[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const ES_C[] = {"Вс", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"};
    d = (d % 7 + 7) % 7;
    return corto ? TR(EN_C[d], ES_C[d]) : TR(EN[d], ES[d]);
}

static const char *nombre_mes(int m)
{
    static const char *const EN[] = {"January", "February", "March", "April", "May", "June", "July",
                                     "August", "September", "October", "November", "December"};
    static const char *const ES[] = {"января", "февраля", "марта", "апреля", "мая", "июня", "июля",
                                     "августа", "сентября", "октября", "ноября", "декабря"};
    m = (m - 1 + 12) % 12;
    return TR(EN[m], ES[m]);
}

/* Color del icono según el cielo */
static uint32_t color_cielo(int codigo, bool de_dia)
{
    if (codigo <= 2) return de_dia ? 0xFFC845 : 0xC8D4F0;  /* sol o luna */
    if (codigo == 3 || codigo <= 48) return 0xB8C4D0;      /* nubes, niebla */
    if (codigo <= 67 || (codigo >= 80 && codigo <= 82)) return 0x6FB4FF;  /* lluvia */
    if (codigo <= 86) return 0xFFFFFF;                     /* nieve */
    return 0xFFD54A;                                       /* tormenta */
}

/* ---------- Construcción ---------- */

static lv_obj_t *texto(lv_obj_t *padre, const lv_font_t *fuente, uint32_t color)
{
    lv_obj_t *e = lv_label_create(padre);
    lv_obj_set_style_text_font(e, fuente, 0);
    lv_obj_set_style_text_color(e, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(e, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(e, "");
    return e;
}

/* Texto de una línea que, si no cabe, se desplaza en bucle */
static lv_obj_t *texto_largo(lv_obj_t *padre, const lv_font_t *fuente, uint32_t color, int ancho)
{
    lv_obj_t *e = texto(padre, fuente, color);
    lv_label_set_long_mode(e, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(e, ancho);
    return e;
}

static lv_obj_t *nueva_pagina(void)
{
    lv_obj_t *p = lv_obj_create(lienzo);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, PANTALLA_ANCHO, PANTALLA_ALTO);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(p, LV_OPA_TRANSP, 0);
    return p;
}

/* Coloca la emisora y el título: con un icono en la esquina inferior
 * izquierda (batería o WiFi, bateria.cpp) suben 20 px, porque el icono
 * ocupa y 197-222 y el título bajaba hasta y 207 (y la página puede
 * derivar 8 px más al cambiar de página) */
static void colocar_abajo(bool con_icono)
{
    lv_obj_align(emisora, LV_ALIGN_CENTER, 0, con_icono ? 32 : 52);
    lv_obj_align(cancion, LV_ALIGN_CENTER, 0, con_icono ? 58 : 78);
    icono_abajo = con_icono;
}

/* Columnas de los días primero y tercero (las de los lados, x -100 y
 * +100): con un icono en la esquina inferior izquierda (batería o WiFi,
 * bateria.cpp) se acercan 20 px al centro (x -80 y +80): la del mañana
 * porque sus temperaturas (y 214-232, hasta x 33) rozan el icono
 * (x 8-33, y 197-222) cuando la página deriva a la izquierda, y la del
 * tercer día para que las tres columnas queden igual de espaciadas */
static void colocar_dias(bool con_icono)
{
    int x = con_icono ? -80 : -100;
    lv_obj_align(dia_nombre[0], LV_ALIGN_TOP_MID, x, 160);
    lv_obj_align(dia_icono[0], LV_ALIGN_TOP_MID, x, 180);
    lv_obj_align(dia_temps[0], LV_ALIGN_TOP_MID, x, 214);
    x = con_icono ? 80 : 100;
    lv_obj_align(dia_nombre[2], LV_ALIGN_TOP_MID, x, 160);
    lv_obj_align(dia_icono[2], LV_ALIGN_TOP_MID, x, 180);
    lv_obj_align(dia_temps[2], LV_ALIGN_TOP_MID, x, 214);
    icono_tiempo = con_icono;
}

static void crear_reloj(lv_obj_t *p)
{
    reloj = texto(p, &radio_reloj_72, COLOR_RELOJ);
    lv_label_set_recolor(reloj, true);  /* los dos puntos parpadean */
    lv_obj_align(reloj, LV_ALIGN_CENTER, 0, -42);
    fecha = texto(p, &radio_20, COLOR_SECUNDARIO);
    lv_obj_align(fecha, LV_ALIGN_CENTER, 0, 10);
    emisora = texto_largo(p, &radio_20, COLOR_ACENTO, PANTALLA_ANCHO - 40);
    cancion = texto_largo(p, &radio_14, COLOR_SECUNDARIO, PANTALLA_ANCHO - 40);
    colocar_abajo(bateria_hay());
    resumen = texto(p, &radio_20, COLOR_SECUNDARIO);  /* el tiempo, en pequeño */
    lv_obj_align(resumen, LV_ALIGN_TOP_RIGHT, -16, 12);
}

static void crear_tiempo(lv_obj_t *p)
{
    ciudad = texto_largo(p, &radio_20, COLOR_SECUNDARIO, PANTALLA_ANCHO - 40);
    lv_obj_align(ciudad, LV_ALIGN_TOP_MID, 0, 12);
    icono = texto(p, &radio_iconos_64, COLOR_ACENTO);
    lv_obj_align(icono, LV_ALIGN_TOP_MID, -70, 44);
    temperatura = texto(p, &radio_reloj_72, COLOR_RELOJ);
    lv_obj_align(temperatura, LV_ALIGN_TOP_MID, 50, 38);
    estado_cielo = texto_largo(p, &radio_20, COLOR_TEXTO, PANTALLA_ANCHO - 40);
    lv_obj_align(estado_cielo, LV_ALIGN_TOP_MID, 0, 122);
    /* Los 3 días siguientes, en columnas */
    for (int i = 0; i < DIAS_PREVISION - 1; i++) {
        int x = (i - 1) * 100;
        dia_nombre[i] = texto(p, &radio_14, COLOR_SECUNDARIO);
        lv_obj_align(dia_nombre[i], LV_ALIGN_TOP_MID, x, 160);
        dia_icono[i] = texto(p, &radio_28, COLOR_TEXTO);
        lv_obj_align(dia_icono[i], LV_ALIGN_TOP_MID, x, 180);
        dia_temps[i] = texto(p, &radio_14, COLOR_TEXTO);
        lv_label_set_recolor(dia_temps[i], true);
        lv_obj_align(dia_temps[i], LV_ALIGN_TOP_MID, x, 214);
    }
    colocar_dias(bateria_hay());
}

/* Barra con los seis niveles del índice europeo, de bueno a extremo */
static void crear_aire(lv_obj_t *p)
{
    lv_obj_t *titulo = texto(p, &radio_20, COLOR_SECUNDARIO);
    lv_label_set_text(titulo, TR(ICONO_HOJA "  Air quality", ICONO_HOJA "  Качество воздуха"));
    lv_obj_align(titulo, LV_ALIGN_TOP_MID, 0, 14);
    aire_nivel = texto(p, &radio_28, COLOR_TEXTO);
    lv_obj_align(aire_nivel, LV_ALIGN_TOP_MID, 0, 52);

    static const int VALORES[] = {10, 30, 50, 70, 90, 110};
    const int ancho = 40, x0 = (PANTALLA_ANCHO - 6 * ancho) / 2;
    for (int i = 0; i < 6; i++) {
        lv_obj_t *tramo = lv_obj_create(p);
        lv_obj_remove_style_all(tramo);
        lv_obj_set_size(tramo, ancho - 4, 10);
        lv_obj_set_style_radius(tramo, 5, 0);
        lv_obj_set_style_bg_opa(tramo, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(tramo, lv_color_hex(aire_color(VALORES[i])), 0);
        lv_obj_set_pos(tramo, x0 + i * ancho + 2, 104);
    }
    aire_marca = lv_obj_create(p);  /* marca sobre el nivel actual */
    lv_obj_remove_style_all(aire_marca);
    lv_obj_set_size(aire_marca, 4, 22);
    lv_obj_set_style_radius(aire_marca, 2, 0);
    lv_obj_set_style_bg_opa(aire_marca, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(aire_marca, lv_color_white(), 0);
    lv_obj_set_pos(aire_marca, x0, 98);

    aire_valores = texto(p, &radio_14, COLOR_SECUNDARIO);
    lv_obj_align(aire_valores, LV_ALIGN_TOP_MID, 0, 130);
    sol = texto(p, &radio_20, COLOR_TEXTO);
    lv_label_set_recolor(sol, true);
    lv_obj_align(sol, LV_ALIGN_TOP_MID, 0, 168);
    /* Open-Meteo pide citar la fuente (licencia CC BY 4.0) */
    lv_obj_t *fuente = texto(p, &radio_14, COLOR_LINEA + 0x303030);
    lv_label_set_text(fuente, TR("Weather: Open-Meteo.com", "Погода: Open-Meteo.com"));
    lv_obj_align(fuente, LV_ALIGN_BOTTOM_MID, 0, -8);
}

/* ---------- Contenido ---------- */

static void actualizar_reloj(void)
{
    /* dormida la radio, el icono de la esquina puede aparecer o desaparecer
     * (la batería se agota o se llena): apartar el texto o devolverlo */
    if (bateria_hay() != icono_abajo) {
        colocar_abajo(bateria_hay());
    }

    int hora, minuto;
    if (hal_hora(&hora, &minuto)) {
        /* los dos puntos se apagan un segundo de cada dos */
        lv_label_set_text_fmt(reloj, segundos % 2 ? "%02d#3A3A3A :#%02d" : "%02d:%02d", hora, minuto);
    } else {
        lv_label_set_text(reloj, "");
    }
    int anio, mes, dia, semana;
    if (hal_fecha(&anio, &mes, &dia, &semana)) {
        char f[60];
        if (language_ru) {
            /* По-русски: «воскресенье, 6 декабря» — без «de» и без смены
             * регистра первого байта (он ломал UTF-8, «в» терялась) */
            snprintf(f, sizeof(f), "%s, %d %s", nombre_dia(semana, false), dia, nombre_mes(mes));
        } else {
            snprintf(f, sizeof(f), "%s, %s %d", nombre_dia(semana, false), nombre_mes(mes), dia);
        }
        lv_label_set_text(fecha, f);
    }

    EstadoAudio estado = audio_estado();
    bool archivo = audio_archivo_sonando() || audio_en_pausa();
    bool suena = nav.hay_sonando && (estado == AUDIO_SONANDO || estado == AUDIO_CONECTANDO);
    char titulo[140];
    comun_texto_seguro((archivo || suena) ? audio_titulo() : "", titulo, sizeof(titulo));
    /* In SD-player mode, put the filename in the main line instead of the
     * last radio station name. Radio metadata remains on the second line. */
    lv_label_set_text(emisora, archivo ? titulo : (suena ? nav.sonando.nombre : ""));
    if (archivo) {
        if (ultimo_titulo[0] != '\0') {
            ultimo_titulo[0] = '\0';
            lv_label_set_text(cancion, "");
        }
    } else if (strcmp(titulo, ultimo_titulo) != 0) {
        strcpy(ultimo_titulo, titulo);
        lv_label_set_text(cancion, titulo);
    }

    const Tiempo *t = tiempo_actual();
    if (t->hay) {
        lv_label_set_text_fmt(resumen, "%s %d°", tiempo_icono(t->codigo, t->de_dia), t->temperatura);
    }
}

static void actualizar_tiempo(void)
{
    /* dormida la radio, el icono de la esquina puede aparecer o desaparecer
     * (la batería se agota o se llena): apartar la columna del mañana o
     * devolverla */
    if (bateria_hay() != icono_tiempo) {
        colocar_dias(bateria_hay());
    }

    const Tiempo *t = tiempo_actual();
    if (!t->hay) {
        return;
    }
    lv_label_set_text_fmt(ciudad, ICONO_UBICACION "  %s", t->ciudad);
    lv_label_set_text(icono, tiempo_icono(t->codigo, t->de_dia));
    lv_obj_set_style_text_color(icono, lv_color_hex(color_cielo(t->codigo, t->de_dia)), 0);
    lv_label_set_text_fmt(temperatura, "%d°", t->temperatura);
    lv_label_set_text_fmt(estado_cielo, "%s  " ICONO_ARRIBA "%d°  " ICONO_ABAJO "%d°", tiempo_texto(t->codigo),
                          t->dia[0].maxima, t->dia[0].minima);
    for (int i = 0; i < DIAS_PREVISION - 1; i++) {
        const DiaPrevision *d = &t->dia[i + 1];
        lv_label_set_text(dia_nombre[i], nombre_dia(d->dia_semana, true));
        lv_label_set_text(dia_icono[i], tiempo_icono(d->codigo, true));
        lv_obj_set_style_text_color(dia_icono[i], lv_color_hex(color_cielo(d->codigo, true)), 0);
        lv_label_set_text_fmt(dia_temps[i], "%d°  #9FB3C8 %d°#", d->maxima, d->minima);
    }
}

static void actualizar_aire(void)
{
    const Tiempo *t = tiempo_actual();
    if (!t->hay_aire) {
        return;
    }
    lv_label_set_text(aire_nivel, aire_texto(t->indice_aire));
    lv_obj_set_style_text_color(aire_nivel, lv_color_hex(aire_color(t->indice_aire)), 0);
    /* la marca recorre la barra: 0..120 del índice sobre sus 240 píxeles */
    int i = t->indice_aire > 120 ? 120 : t->indice_aire;
    lv_obj_set_x(aire_marca, (PANTALLA_ANCHO - 240) / 2 + i * 2 - 2);
    char pm[12];
    snprintf(pm, sizeof(pm), "%.1f", t->pm25);
    if (language_ru) {
        char *punto = strchr(pm, '.');
        if (punto) *punto = ',';
    }
    lv_label_set_text_fmt(aire_valores, TR("European index %d  ·  PM2.5 %s µg/m³", "Индекс Европы %d  ·  PM2,5 %s мкг/м³"),
                          t->indice_aire, pm);
    lv_label_set_text_fmt(sol, "#FFC845 " ICONO_SOL ICONO_ARRIBA "# %s      #FF9A5A " ICONO_SOL ICONO_ABAJO "# %s",
                          t->sale_sol, t->pone_sol);
}

/* ---------- Movimiento ---------- */

static bool pagina_disponible(int p)
{
    const Tiempo *t = tiempo_actual();
    return (p == PAG_FOTOS && ajustes.zastavka_foto) ||
           (p == PAG_RELOJ && !ajustes.zastavka_foto) ||
           (!ajustes.zastavka_foto && p == PAG_TIEMPO && t->hay) ||
           (!ajustes.zastavka_foto && p == PAG_AIRE && t->hay && t->hay_aire);
}

static void pasar_pagina(void)
{
    int siguiente = visible;
    do {
        siguiente = (siguiente + 1) % NUM_PAGINAS;
    } while (!pagina_disponible(siguiente));
    if (siguiente == visible) {
        return;
    }
    /* La siguiente aún es transparente: moverla ahora no se ve */
    lv_obj_set_pos(pagina[siguiente], (int)(hal_aleatorio() % (2 * DERIVA_X + 1)) - DERIVA_X,
                   (int)(hal_aleatorio() % (2 * DERIVA_Y + 1)) - DERIVA_Y);
    lv_obj_fade_out(pagina[visible], FUNDIDO_MS, 0);
    lv_obj_fade_in(pagina[siguiente], FUNDIDO_MS, FUNDIDO_MS);
    visible = siguiente;
}

/* ---------- Dormir y despertar ---------- */

void reposo_despertar(void)
{
    if (capa != NULL) {
        if (foto_ajustes_pendientes) {
            ajustes_guardar();
            foto_ajustes_pendientes = false;
        }
        lv_obj_del_async(capa);
        capa = NULL;
        liberar_foto();
        foto_imagen = NULL;
        foto_aviso = NULL;
        num_fotos = 0;
        indice_foto = -1;
        bateria_al_frente(false);  /* los iconos vuelven bajo las demás capas */
        hal_brillo(BRILLO_NORMAL);
        lv_disp_trig_activity(NULL);
    }
}

static void al_tocar(lv_event_t *e)
{
    (void)e;
    reposo_despertar();
}

static void dormir(void)
{
    capa = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(capa);
    lv_obj_set_size(capa, PANTALLA_ANCHO, PANTALLA_ALTO);
    lv_obj_set_style_bg_color(capa, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(capa, LV_OPA_COVER, 0);
    lv_obj_add_flag(capa, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(capa, al_tocar, LV_EVENT_PRESSED, NULL);
    /* La batería, por delante de esta capa: mismo icono, mismo sitio que en
     * las demás pantallas (las páginas se mueven un poco al pasar, el icono no) */
    bateria_al_frente(true);

    lienzo = lv_obj_create(capa);
    lv_obj_remove_style_all(lienzo);
    lv_obj_set_size(lienzo, PANTALLA_ANCHO, PANTALLA_ALTO);
    lv_obj_clear_flag(lienzo, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < NUM_PAGINAS; i++) {
        pagina[i] = nueva_pagina();
    }
    crear_reloj(pagina[PAG_RELOJ]);
    crear_tiempo(pagina[PAG_TIEMPO]);
    crear_aire(pagina[PAG_AIRE]);
    foto_ajustes_pendientes = false;
    crear_fotos(pagina[PAG_FOTOS]);
    visible = ajustes.zastavka_foto ? PAG_FOTOS : PAG_RELOJ;
    lv_obj_set_style_opa(pagina[visible], LV_OPA_COVER, 0);

    segundos = 0;
    ultimo_titulo[0] = '\0';
    actualizar_reloj();
    actualizar_tiempo();
    actualizar_aire();
    hal_brillo(BRILLO_REPOSO);
}

/* Полное отключение экрана: как reposo, но экран потушен совсем (0 %).
 * Звук продолжает играть; любое касание возвращает экран (reposo_despertar). */
void reposo_apagar(void)
{
    if (capa == NULL) {
        dormir();
    }
    hal_brillo(0);
}

static void vigilar(lv_timer_t *t)
{
    (void)t;
    if (capa != NULL) {
        segundos++;
        actualizar_reloj();
        actualizar_tiempo();
        actualizar_aire();
        if (ajustes.zastavka_foto) {
            if (segundos % 5 == 0) siguiente_foto();
            /* Не пишем флеш-память каждые пять секунд: сохраняем позицию
             * раз в полминуты и окончательно при выходе из заставки. */
            if (foto_ajustes_pendientes && segundos % 30 == 0) {
                ajustes_guardar();
                foto_ajustes_pendientes = false;
            }
        } else if (segundos % SEGUNDOS_PAGINA == 0) {
            pasar_pagina();
        }
    } else if (!reposo_bloqueado && !alarmas_sonando() && !alarmas_en_espera() && ajustes.reposo_s > 0 &&
               lv_disp_get_inactive_time(NULL) > ajustes.reposo_s * 1000UL) {
        dormir();
    }
}

void reposo_bloquear(bool bloquear)
{
    reposo_bloqueado = bloquear;
    if (bloquear && capa != NULL) reposo_despertar();
}

void reposo_iniciar(void)
{
    lv_timer_create(vigilar, PERIODO_REPOSO, NULL);
}
