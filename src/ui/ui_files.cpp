/**
 * MP3 с карты памяти.
 *
 * Два вида: проводник (папки и mp3-файлы карты) и окно плеера по образу
 * экрана «Играет»: имя файла, время, полоса прогресса, большая кнопка
 * воспроизведения/паузы, предыдущий/следующий, стоп и громкость. Тап по
 * файлу сразу открывает плеер; файл продолжает играть и после ухода с
 * экрана, вернуться можно снова через настройки. Когда файл доиграл,
 * включается следующий mp3 этой папки, так что папка играет как сборник.
 *
 * Кнопка «назад» в шапке: из окна плеера — в проводник, из подпапки — на
 * уровень выше, из корня — на карту мира. Экран пересоздаётся при входе,
 * состояние держится в статике файла.
 */
#include "nav.h"
#include "common.h"
#include "battery.h"
#include "settings.h"
#include "alarms.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#ifdef RADIO_ESP32
#include <Audio.h>
#include <JPEGDEC.h>
#include <esp_heap_caps.h>
#endif

#define MAX_ENTRADAS 60
#define TAM_NOMBRE   72
#define ALTO_PLEER   62   /* нижняя панель проводника: прогресс и кнопки */
#define ICONO_CARPETA "\xEF\x81\xBB"  /* U+F07B, добавлен в build_fonts.py */

typedef enum {
    FILA_CARPETA,
    FILA_MP3,
} TipoFila;

static char nombres[MAX_ENTRADAS][TAM_NOMBRE];
static uint8_t tipos[MAX_ENTRADAS];  /* TipoFila */
static int num_entradas;
static char dir_actual[120];         /* каталог от корня SD; "" — корень */
static int reproducida = -1;              /* индекс играющего файла; -1 если нет */
static bool pedida_repro;            /* мы включили файл: следим за концом */
static bool fallo_repro;             /* предыдущий файл не заиграл */
static bool modo_pleer;              /* окно плеера вместо проводника */

static lv_obj_t *pantalla_actual;
static lv_obj_t *lista;
static lv_obj_t *titulo;             /* надпись в шапке */
static lv_obj_t *panel_pleer;        /* нижняя панель проводника */
static lv_obj_t *barra;
static lv_obj_t *etiqueta_tiempo;
static lv_obj_t *icono_pausa;        /* надпись на кнопке паузы проводника */
static lv_obj_t *icono_dormir_panel;
static lv_timer_t *vigilante;
static int filas_extra;              /* служебные строки сверху списка */
static char texto_tiempo[24];

/* окно плеера */
static lv_obj_t *btn_pleer;          /* шапка: проводник → плеер */
static lv_obj_t *btn_explorador;     /* шапка: плеер → проводник */
static lv_obj_t *btn_play_pleer;     /* большая кнопка воспроизведения */
static lv_obj_t *icono_pausa_pleer;  /* надпись на ней */
static lv_obj_t *et_pleer_nombre;
static lv_obj_t *et_pleer_vacio;
static lv_obj_t *marco_portada;
static lv_obj_t *img_portada;
static lv_obj_t *icono_portada;
static lv_obj_t *et_pleer_tiempo;
static lv_obj_t *et_pleer_estado;
static lv_obj_t *barra_pleer;
static lv_obj_t *slider_volumen;
static lv_obj_t *etiqueta_volumen;
static lv_obj_t *icono_volumen;
static lv_obj_t *icono_dormir_pleer;
static lv_coord_t reserva_volumen;
static lv_timer_t *temporizador_espectro_pleer;
#define BARRAS_ESPECTRO_PLEER 15
static lv_obj_t *barras_espectro_pleer[BARRAS_ESPECTRO_PLEER];
static uint8_t niveles_espectro_pleer[BARRAS_ESPECTRO_PLEER];
static uint8_t envolvente_espectro_pleer;

#ifdef RADIO_ESP32
#define PORTADA_LADO 112
#define PORTADA_MAX_JPEG (512U * 1024U)

static portMUX_TYPE portada_mux = portMUX_INITIALIZER_UNLOCKED;
static uint16_t *portada_pendiente = NULL;
static uint16_t *portada_visible = NULL;
static lv_img_dsc_t portada_desc;
static int portada_crop_x, portada_crop_y, portada_pad_x, portada_pad_y;

static int dibujar_portada_jpeg(JPEGDRAW *bloque)
{
    uint16_t *destino = (uint16_t *)bloque->pUser;
    if (destino == NULL || bloque->iBpp != 16) return 0;
    const uint16_t *origen = bloque->pPixels;
    for (int y = 0; y < bloque->iHeight; y++) {
        int dy = bloque->y + y - portada_crop_y + portada_pad_y;
        if (dy < 0 || dy >= PORTADA_LADO) continue;
        for (int x = 0; x < bloque->iWidth; x++) {
            int dx = bloque->x + x - portada_crop_x + portada_pad_x;
            if (dx >= 0 && dx < PORTADA_LADO)
                destino[dy * PORTADA_LADO + dx] = origen[y * bloque->iWidth + x];
        }
    }
    return 1;
}

static void publicar_portada(uint16_t *nueva)
{
    portENTER_CRITICAL(&portada_mux);
    uint16_t *anterior = portada_pendiente;
    portada_pendiente = nueva;
    portEXIT_CRITICAL(&portada_mux);
    if (anterior != NULL) free(anterior);
}

/* ESP32-audioI2S entrega la posición y el tamaño del frame APIC dentro del ID3. */
void audio_id3image(File &archivo, const size_t pos, const size_t size)
{
    printf("[cover] APIC callback pos=%u size=%u\\n", (unsigned)pos, (unsigned)size);
    const size_t posicion_anterior = archivo.position();
    const size_t file_size = archivo.size();
    if (size < 4 || size > PORTADA_MAX_JPEG || pos > file_size ||
        size > file_size - pos || !archivo.seek(pos)) {
        printf("[cover] invalid APIC frame range\\n");
        archivo.seek(posicion_anterior);
        return;
    }

    /* Do not parse MIME/description text byte-by-byte: ID3v2 supports several
     * encodings and empty descriptions. Locate the actual JPEG SOI/EOI markers
     * inside the APIC frame instead. This also tolerates non-standard MIME tags. */
    size_t remaining = size;
    size_t image_pos = 0;
    int previous = -1;
    while (remaining > 0) {
        int b = archivo.read();
        if (b < 0) break;
        --remaining;
        if (previous == 0xFF && b == 0xD8) {
            image_pos = archivo.position() - 2;
            break;
        }
        previous = b;
    }
    if (image_pos == 0) {
        printf("[cover] JPEG SOI marker not found in APIC frame\\n");
        archivo.seek(posicion_anterior);
        return;
    }

    previous = -1;
    size_t image_size = 0;
    while (remaining > 0) {
        int b = archivo.read();
        if (b < 0) break;
        --remaining;
        if (previous == 0xFF && b == 0xD9) {
            image_size = archivo.position() - image_pos;
            break;
        }
        previous = b;
    }
    if (image_size < 4 || image_size > PORTADA_MAX_JPEG ||
        !archivo.seek(image_pos)) {
        printf("[cover] JPEG EOI marker not found or image too large\\n");
        archivo.seek(posicion_anterior);
        return;
    }

    uint8_t *jpg = (uint8_t *)heap_caps_malloc(image_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (jpg == NULL) jpg = (uint8_t *)malloc(image_size);
    if (jpg == NULL) {
        archivo.seek(posicion_anterior);
        printf("[cover] no memory for JPEG (%u bytes)\\n", (unsigned)image_size);
        return;
    }
    const size_t leidos = archivo.read(jpg, image_size);
    archivo.seek(posicion_anterior);
    if (leidos != image_size || jpg[0] != 0xFF || jpg[1] != 0xD8 ||
        jpg[image_size - 2] != 0xFF || jpg[image_size - 1] != 0xD9) {
        printf("[cover] incomplete JPEG payload (read=%u expected=%u)\\n",
               (unsigned)leidos, (unsigned)image_size);
        free(jpg);
        return;
    }
    printf("[cover] JPEG payload found at %u, %u bytes\\n",
           (unsigned)image_pos, (unsigned)image_size);

    uint16_t *pixels = (uint16_t *)heap_caps_malloc(
        PORTADA_LADO * PORTADA_LADO * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pixels == NULL) pixels = (uint16_t *)malloc(PORTADA_LADO * PORTADA_LADO * sizeof(uint16_t));
    if (pixels == NULL) {
        free(jpg);
        printf("[cover] no memory for decoded image\\n");
        return;
    }
    memset(pixels, 0, PORTADA_LADO * PORTADA_LADO * sizeof(uint16_t));

    /* Keep the decoder static: JPEGDEC has large internal tables and this
     * callback runs on the audio task with a small stack. */
    static JPEGDEC decoder;
    if (!decoder.openRAM(jpg, (int)image_size, dibujar_portada_jpeg)) {
        printf("[cover] JPEGDEC openRAM failed\\n");
        free(pixels);
        free(jpg);
        return;
    }
    int options = 0, divisor = 1;
    int max_side = decoder.getWidth() > decoder.getHeight() ? decoder.getWidth() : decoder.getHeight();
    if (max_side > 896) { options = JPEG_SCALE_EIGHTH; divisor = 8; }
    else if (max_side > 448) { options = JPEG_SCALE_QUARTER; divisor = 4; }
    else if (max_side > 224) { options = JPEG_SCALE_HALF; divisor = 2; }

    int w = (decoder.getWidth() + divisor - 1) / divisor;
    int h = (decoder.getHeight() + divisor - 1) / divisor;
    portada_crop_x = w > PORTADA_LADO ? (w - PORTADA_LADO) / 2 : 0;
    portada_crop_y = h > PORTADA_LADO ? (h - PORTADA_LADO) / 2 : 0;
    portada_pad_x = w < PORTADA_LADO ? (PORTADA_LADO - w) / 2 : 0;
    portada_pad_y = h < PORTADA_LADO ? (PORTADA_LADO - h) / 2 : 0;
    decoder.setPixelType(RGB565_LITTLE_ENDIAN);
    decoder.setUserPointer(pixels);
    bool ok = decoder.decode(0, 0, options) == 1;
    decoder.close();
    free(jpg);
    if (ok) {
        printf("[cover] JPEG decoded successfully\\n");
        publicar_portada(pixels);
    } else {
        printf("[cover] JPEGDEC decode failed\\n");
        free(pixels);
    }
}
#endif

static void actualizar_portada(void)
{
#ifdef RADIO_ESP32
    if (img_portada == NULL) return;
    portENTER_CRITICAL(&portada_mux);
    uint16_t *nueva = portada_pendiente;
    portada_pendiente = NULL;
    portEXIT_CRITICAL(&portada_mux);
    if (nueva != NULL) {
        lv_img_set_src(img_portada, NULL);
        if (portada_visible != NULL) free(portada_visible);
        portada_visible = nueva;
        memset(&portada_desc, 0, sizeof(portada_desc));
        portada_desc.header.cf = LV_IMG_CF_TRUE_COLOR;
        portada_desc.header.w = PORTADA_LADO;
        portada_desc.header.h = PORTADA_LADO;
        portada_desc.data_size = PORTADA_LADO * PORTADA_LADO * sizeof(uint16_t);
        portada_desc.data = (const uint8_t *)portada_visible;
    }
    /* Al volver del explorador, reutilizamos la imagen que ya está en PSRAM. */
    if (portada_visible != NULL) {
        lv_img_set_src(img_portada, &portada_desc);
        if (icono_portada != NULL) lv_obj_add_flag(icono_portada, LV_OBJ_FLAG_HIDDEN);
    }
#endif
}

static void limpiar_portada(void)
{
#ifdef RADIO_ESP32
    uint16_t *pendiente;
    portENTER_CRITICAL(&portada_mux);
    pendiente = portada_pendiente;
    portada_pendiente = NULL;
    portEXIT_CRITICAL(&portada_mux);
    if (pendiente != NULL) free(pendiente);
    if (img_portada != NULL) lv_img_set_src(img_portada, NULL);
    if (portada_visible != NULL) {
        free(portada_visible);
        portada_visible = NULL;
    }
    if (icono_portada != NULL) lv_obj_clear_flag(icono_portada, LV_OBJ_FLAG_HIDDEN);
#endif
}

static void cargar_carpeta(void);
static void crear_interfaz(void);
static void reproducir(int i);
static void actualizar_icono_pausa(void);
static void al_buscar_posicion(lv_event_t *e);
static void colocar_volumen(void);

/* ---------- Интерфейс ---------- */

static void al_borrar_pantalla(lv_event_t *e)
{
    (void)e;
    /* Keep the MP3 end-of-track watcher alive while another screen is
     * displayed (notably the photo slideshow). It owns no screen objects
     * after this callback, and is reused when the player is opened again.
     */
    if (temporizador_espectro_pleer != NULL) {
        lv_timer_del(temporizador_espectro_pleer);
        temporizador_espectro_pleer = NULL;
    }
    bateria_al_cambiar_quitar(colocar_volumen);
    lista = NULL;
    titulo = NULL;
    panel_pleer = NULL;
    barra = NULL;
    etiqueta_tiempo = NULL;
    icono_pausa = NULL;
    btn_pleer = NULL;
    btn_explorador = NULL;
    btn_play_pleer = NULL;
    icono_pausa_pleer = NULL;
    icono_dormir_pleer = NULL;
    et_pleer_nombre = NULL;
    et_pleer_vacio = NULL;
    marco_portada = NULL;
    img_portada = NULL;
    icono_portada = NULL;
    et_pleer_tiempo = NULL;
    et_pleer_estado = NULL;
    barra_pleer = NULL;
    slider_volumen = NULL;
    etiqueta_volumen = NULL;
    icono_volumen = NULL;
    if (lv_event_get_target(e) == pantalla_actual) {
        pantalla_actual = NULL;
    }
}

/* Кнопка в шапке: из окна плеера — в проводник, из подпапки — выше,
 * из корня — на карту мира */
static void al_atras(lv_event_t *e)
{
    (void)e;
    if (modo_pleer) {
        modo_pleer = false;
        crear_interfaz();
    } else if (dir_actual[0] != '\0') {
        char *corte = strrchr(dir_actual, '/');
        if (corte != NULL) {
            *corte = '\0';
        } else {
            dir_actual[0] = '\0';
        }
        cargar_carpeta();
    } else {
        nav_atras();
    }
}

static void al_abrir_pleer(lv_event_t *e)
{
    (void)e;
    modo_pleer = true;
    crear_interfaz();
}

static void al_volver_explorador(lv_event_t *e)
{
    (void)e;
    modo_pleer = false;
    crear_interfaz();
}

void ui_archivos_cancelar_reproduccion(void)
{
    /* Video playback intentionally stops background music. Clear the watcher
     * state before queuing audio_parar(), otherwise it mistakes this stop for
     * end-of-track and starts the next MP3 in the background. */
    pedida_repro = false;
    reproducida = -1;
    fallo_repro = false;
    audio_parar();
    ajustes_recordar_parada();
    limpiar_portada();
}

bool ui_archivos_home(void)
{
    /* The Home icon inside the SD browser closes the browser and returns to
     * the music player that opened it. The player itself uses nav_atras(). */
    if (modo_pleer || pantalla_actual == NULL || lv_scr_act() != pantalla_actual)
        return false;
    modo_pleer = true;
    crear_interfaz();
    return true;
}

static void al_elegir_fila(uint16_t fila);

static void al_previo(lv_event_t *e)
{
    (void)e;
    for (int i = reproducida - 1; i >= 0; i--) {
        if (tipos[i] == FILA_MP3) {
            reproducir(i);
            return;
        }
    }
}

static void al_siguiente(lv_event_t *e)
{
    (void)e;
    for (int i = reproducida + 1; i < num_entradas; i++) {
        if (tipos[i] == FILA_MP3) {
            reproducir(i);
            return;
        }
    }
}

static void al_pausa_btn(lv_event_t *e)
{
    (void)e;
    /* If the decoder has failed, Play/Pause retries the selected track.
     * Never let a transient decoder error navigate away from the player. */
    if (reproducida >= 0 && (!pedida_repro || audio_estado() == AUDIO_ERROR)) {
        reproducir(reproducida);
        return;
    }
    audio_pausa();
    actualizar_icono_pausa();
}

static void al_parar(lv_event_t *e)
{
    (void)e;
    audio_parar();
    ajustes_recordar_parada();
    limpiar_portada();
    pedida_repro = false;
    fallo_repro = false;
    modo_pleer = true;
    crear_interfaz();
}

/* Громкость: как на экране «Играет» — двигается сразу, пишется при отпускании */
static void al_buscar_posicion(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    int segundos, largo;
    audio_progreso(&segundos, &largo);
    if (largo <= 0 || !pedida_repro || audio_en_pausa()) return;
    int valor = lv_slider_get_value(slider);
    if (valor < 0) valor = 0;
    if (valor > 1000) valor = 1000;
    int destino = (valor * largo) / 1000;
    audio_seek(destino);
    if (et_pleer_tiempo != NULL) {
        snprintf(texto_tiempo, sizeof(texto_tiempo), "%02d:%02d / %02d:%02d",
                 destino / 60, destino % 60, largo / 60, largo % 60);
        lv_label_set_text(et_pleer_tiempo, texto_tiempo);
    }
}

static void pintar_dormir_pleer(void)
{
    int resto = alarmas_dormir_restante();
    const char *texto = resto == 0 ? "Zz" : NULL;
    if (icono_dormir_pleer != NULL) {
        if (texto != NULL) lv_label_set_text(icono_dormir_pleer, texto);
        else lv_label_set_text_fmt(icono_dormir_pleer, "%d", resto);
        lv_obj_set_style_text_color(icono_dormir_pleer,
            lv_color_hex(resto == 0 ? COLOR_SECUNDARIO : COLOR_ACENTO), 0);
    }
    if (icono_dormir_panel != NULL) {
        if (texto != NULL) lv_label_set_text(icono_dormir_panel, texto);
        else lv_label_set_text_fmt(icono_dormir_panel, "%d", resto);
        lv_obj_set_style_text_color(icono_dormir_panel,
            lv_color_hex(resto == 0 ? COLOR_SECUNDARIO : COLOR_ACENTO), 0);
    }
}

static void al_pulsar_dormir_pleer(lv_event_t *e)
{
    (void)e;
    alarmas_dormir_cambiar();
    pintar_dormir_pleer();
}

static void al_mover_volumen(lv_event_t *e)
{
    lv_obj_t *barra_vol = lv_event_get_target(e);
    ajustes.volumen = (uint8_t)lv_slider_get_value(barra_vol);
    lv_label_set_text_fmt(etiqueta_volumen, "%d", ajustes.volumen);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        audio_volumen(ajustes.volumen);
        ajustes_guardar();
    }
}

static void actualizar_icono_pausa(void)
{
    const char *icono = (!pedida_repro || audio_en_pausa()) ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE;
    if (icono_pausa != NULL) {
        lv_label_set_text(icono_pausa, icono);
    }
    if (icono_pausa_pleer != NULL) {
        lv_label_set_text(icono_pausa_pleer, icono);
    }
}

/* Кнопка с иконкой в нижней панели проводника */
static lv_obj_t *boton_icono(lv_obj_t *padre, lv_coord_t x, const char *simbolo, lv_event_cb_t accion)
{
    lv_obj_t *b = lv_btn_create(padre);
    lv_obj_set_size(b, 44, 30);
    lv_obj_set_pos(b, x, 28);
    lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_30, 0);
    lv_obj_add_event_cb(b, accion, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ic = lv_label_create(b);
    lv_label_set_text(ic, simbolo);
    lv_obj_set_style_text_font(ic, &radio_20, 0);
    lv_obj_center(ic);
    return b;
}

/* Круглая кнопка плеера: чуть сжимается при нажатии */
static lv_obj_t *boton_redondo(lv_obj_t *padre, int ancho, int alto, uint32_t color,
                               const lv_font_t *fuente, const char *simbolo, lv_event_cb_t accion)
{
    lv_obj_t *boton = lv_btn_create(padre);
    lv_obj_set_size(boton, ancho, alto);
    lv_obj_set_style_radius(boton, alto / 2, 0);
    lv_obj_set_style_bg_color(boton, lv_color_hex(color), 0);
    lv_obj_set_style_border_width(boton, color == COLOR_ACENTO ? 0 : 1, 0);
    lv_obj_set_style_border_color(boton, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_border_opa(boton, LV_OPA_30, 0);
    lv_obj_set_style_transform_width(boton, -3, LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(boton, -3, LV_STATE_PRESSED);
    lv_obj_add_event_cb(boton, accion, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ic = lv_label_create(boton);
    lv_label_set_text(ic, simbolo);
    lv_obj_set_style_text_font(ic, fuente, 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_center(ic);
    return boton;
}

/* Панель управления проводника снизу: прогресс, время и кнопки */
static void crear_panel(void)
{
    panel_pleer = lv_obj_create(pantalla_actual);
    lv_obj_remove_style_all(panel_pleer);
    lv_obj_set_size(panel_pleer, PANTALLA_ANCHO, ALTO_PLEER);
    lv_obj_set_pos(panel_pleer, 0, PANTALLA_ALTO - ALTO_PLEER - bateria_reserva());
    lv_obj_set_style_bg_color(panel_pleer, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_set_style_bg_opa(panel_pleer, LV_OPA_COVER, 0);
    lv_obj_clear_flag(panel_pleer, LV_OBJ_FLAG_SCROLLABLE);

    barra = lv_bar_create(panel_pleer);
    lv_obj_set_size(barra, 150, 10);
    lv_obj_set_pos(barra, 8, 9);
    lv_bar_set_range(barra, 0, 100);
    lv_obj_set_style_bg_color(barra, lv_color_hex(COLOR_LINEA), LV_PART_MAIN);
    lv_obj_set_style_bg_color(barra, lv_color_hex(COLOR_ACENTO), LV_PART_INDICATOR);
    lv_obj_set_style_radius(barra, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(barra, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(barra, 5, LV_PART_INDICATOR);

    etiqueta_tiempo = lv_label_create(panel_pleer);
    lv_label_set_text(etiqueta_tiempo, "");
    lv_obj_set_pos(etiqueta_tiempo, 168, 7);
    lv_obj_set_style_text_font(etiqueta_tiempo, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta_tiempo, lv_color_hex(COLOR_SECUNDARIO), 0);

    /* четыре кнопки по центру: 4 * 44 + 3 * 8 = 200 */
    static const lv_coord_t X_BOTONES[] = {60, 112, 164, 216};
    boton_icono(panel_pleer, X_BOTONES[0], LV_SYMBOL_PREV, al_previo);
    lv_obj_t *pausa = boton_icono(panel_pleer, X_BOTONES[1], LV_SYMBOL_PAUSE, al_pausa_btn);
    icono_pausa = lv_obj_get_child(pausa, 0);
    lv_obj_t *dormir = boton_icono(panel_pleer, 8, "Zz", al_pulsar_dormir_pleer);
    icono_dormir_panel = lv_obj_get_child(dormir, 0);
    pintar_dormir_pleer();
    boton_icono(panel_pleer, X_BOTONES[2], LV_SYMBOL_NEXT, al_siguiente);
    boton_icono(panel_pleer, X_BOTONES[3], LV_SYMBOL_STOP, al_parar);
}

/* Ставит ряд громкости, когда у батарейного значка другой размер */
static void colocar_volumen(void)
{
    reserva_volumen = 0;
    if (icono_volumen != NULL) lv_obj_set_pos(icono_volumen, 36, 212);
    if (slider_volumen != NULL) {
        lv_obj_set_pos(slider_volumen, 64, 220);
        lv_obj_set_size(slider_volumen, PANTALLA_ANCHO - 142, 8);
    }
    if (etiqueta_volumen != NULL) lv_obj_set_pos(etiqueta_volumen, PANTALLA_ANCHO - 70, 212);
}

/* Анализатор MP3: сглаженная огибающая без резкого мигания столбцов. */
static void actualizar_espectro_pleer(lv_timer_t *t)
{
    (void)t;
    uint8_t muestra = audio_nivel();
    if (muestra < 3) muestra = 0;
    if (muestra > envolvente_espectro_pleer)
        envolvente_espectro_pleer = (uint8_t)((envolvente_espectro_pleer * 4 + muestra * 6) / 10);
    else
        envolvente_espectro_pleer = (uint8_t)((envolvente_espectro_pleer * 9 + muestra) / 10);

    for (int i = 0; i < BARRAS_ESPECTRO_PLEER; i++) {
        int perfil = 70 + ((i * 17 + 11) % 29);
        int objetivo = envolvente_espectro_pleer * perfil / 100;
        uint8_t anterior = niveles_espectro_pleer[i];
        niveles_espectro_pleer[i] = objetivo > anterior
            ? (uint8_t)((anterior * 3 + objetivo * 7) / 10)
            : (uint8_t)((anterior * 9 + objetivo) / 10);
        int alto = 2 + niveles_espectro_pleer[i] * 18 / 255;
        int y = 144 - alto;
        if (lv_obj_get_height(barras_espectro_pleer[i]) != alto) {
            lv_obj_set_height(barras_espectro_pleer[i], alto);
            lv_obj_set_y(barras_espectro_pleer[i], y);
        }
    }
}

static void crear_espectro_pleer(void)
{
    /* 15 barras en la columna derecha: la portada (izquierda) queda libre. */
    const int paso = 12, ancho = 7;
    const int x0 = 122;
    for (int i = 0; i < BARRAS_ESPECTRO_PLEER; i++) {
        barras_espectro_pleer[i] = lv_obj_create(pantalla_actual);
        lv_obj_remove_style_all(barras_espectro_pleer[i]);
        lv_obj_set_size(barras_espectro_pleer[i], ancho, 2);
        lv_obj_set_pos(barras_espectro_pleer[i], x0 + i * paso, 142);
        lv_obj_set_style_radius(barras_espectro_pleer[i], 2, 0);
        lv_obj_set_style_bg_opa(barras_espectro_pleer[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(barras_espectro_pleer[i],
            lv_color_hex(i < 3 || i > BARRAS_ESPECTRO_PLEER - 4 ? 0x087AAB : COLOR_ACENTO), 0);
        lv_obj_clear_flag(barras_espectro_pleer[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        niveles_espectro_pleer[i] = 0;
    }
    envolvente_espectro_pleer = 0;
    if (temporizador_espectro_pleer != NULL) lv_timer_del(temporizador_espectro_pleer);
    temporizador_espectro_pleer = lv_timer_create(actualizar_espectro_pleer, 60, NULL);
}

/* Окно плеера: имя файла, время, полоса прогресса и управление */
static void crear_pleer(void)
{
    if (reproducida < 0 || reproducida >= num_entradas || tipos[reproducida] != FILA_MP3) {
        et_pleer_vacio = lv_label_create(pantalla_actual);
        lv_label_set_text(et_pleer_vacio, TR("No track selected\nTap Browse to choose a file", "Файл не выбран\nНажмите обзор, чтобы выбрать"));
        lv_obj_set_width(et_pleer_vacio, PANTALLA_ANCHO - 32);
        lv_obj_set_style_text_font(et_pleer_vacio, &radio_14, 0);
        lv_obj_set_style_text_color(et_pleer_vacio, lv_color_hex(COLOR_SECUNDARIO), 0);
        lv_obj_set_style_text_align(et_pleer_vacio, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(et_pleer_vacio, LV_ALIGN_CENTER, 0, -28);
        const int xs[6] = {16, 66, 116, 166, 216, 266};
        lv_obj_t *sleep = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_14,
                                        "Zz", al_pulsar_dormir_pleer);
        lv_obj_set_pos(sleep, xs[0], 158);
        icono_dormir_pleer = lv_obj_get_child(sleep, 0);
        pintar_dormir_pleer();
        lv_obj_t *prev = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20, LV_SYMBOL_PREV, al_previo);
        lv_obj_set_pos(prev, xs[1], 158); lv_obj_add_state(prev, LV_STATE_DISABLED);
        btn_play_pleer = boton_redondo(pantalla_actual, 36, 34, COLOR_ACENTO, &radio_20, LV_SYMBOL_PLAY, al_pausa_btn);
        lv_obj_set_pos(btn_play_pleer, xs[2], 158); lv_obj_add_state(btn_play_pleer, LV_STATE_DISABLED);
        lv_obj_t *next = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20, LV_SYMBOL_NEXT, al_siguiente);
        lv_obj_set_pos(next, xs[3], 158); lv_obj_add_state(next, LV_STATE_DISABLED);
        lv_obj_t *stop = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20, LV_SYMBOL_STOP, al_parar);
        lv_obj_set_pos(stop, xs[4], 158); lv_obj_add_state(stop, LV_STATE_DISABLED);
        lv_obj_t *browse = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20,
                                         ICONO_CARPETA, al_volver_explorador);
        lv_obj_set_pos(browse, xs[5], 158);

        icono_volumen = lv_label_create(pantalla_actual);
        lv_label_set_text(icono_volumen, LV_SYMBOL_VOLUME_MID);
        lv_obj_set_style_text_font(icono_volumen, &radio_20, 0);
        lv_obj_set_style_text_color(icono_volumen, lv_color_hex(COLOR_SECUNDARIO), 0);
        slider_volumen = lv_slider_create(pantalla_actual);
        lv_slider_set_range(slider_volumen, 0, 100);
        lv_slider_set_value(slider_volumen, ajustes.volumen, LV_ANIM_OFF);
        lv_obj_set_ext_click_area(slider_volumen, 12);
        lv_obj_add_event_cb(slider_volumen, al_mover_volumen, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(slider_volumen, al_mover_volumen, LV_EVENT_RELEASED, NULL);
        etiqueta_volumen = lv_label_create(pantalla_actual);
        lv_label_set_text_fmt(etiqueta_volumen, "%d", ajustes.volumen);
        lv_obj_set_style_text_color(etiqueta_volumen, lv_color_hex(COLOR_SECUNDARIO), 0);
        lv_obj_set_style_text_font(etiqueta_volumen, &radio_14, 0);
        colocar_volumen();
        bateria_al_cambiar(colocar_volumen);
        return;
    }
    char seguro[TAM_NOMBRE + 4];
    comun_texto_seguro(nombres[reproducida], seguro, sizeof(seguro));

    marco_portada = lv_obj_create(pantalla_actual);
    lv_obj_remove_style_all(marco_portada);
    lv_obj_set_size(marco_portada, 104, 104);
    lv_obj_set_pos(marco_portada, 10, ALTO_CABECERA + 10);
    lv_obj_set_style_bg_color(marco_portada, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_set_style_bg_opa(marco_portada, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(marco_portada, 14, 0);
    lv_obj_set_style_border_width(marco_portada, 2, 0);
    lv_obj_set_style_border_color(marco_portada, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_border_opa(marco_portada, LV_OPA_70, 0);
    lv_obj_clear_flag(marco_portada, LV_OBJ_FLAG_SCROLLABLE);
    img_portada = lv_img_create(marco_portada);
    lv_obj_center(img_portada);
    icono_portada = lv_label_create(marco_portada);
    lv_label_set_text(icono_portada, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(icono_portada, &radio_28, 0);
    lv_obj_set_style_text_color(icono_portada, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_center(icono_portada);

    et_pleer_nombre = lv_label_create(pantalla_actual);
    lv_label_set_long_mode(et_pleer_nombre, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_label_set_text(et_pleer_nombre, seguro);
    lv_obj_set_width(et_pleer_nombre, 188);
    lv_obj_set_style_text_font(et_pleer_nombre, &radio_20, 0);
    lv_obj_set_style_text_color(et_pleer_nombre, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_style_text_align(et_pleer_nombre, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_pos(et_pleer_nombre, 122, ALTO_CABECERA + 12);

    et_pleer_tiempo = lv_label_create(pantalla_actual);
    lv_label_set_text(et_pleer_tiempo, "");
    lv_obj_set_style_text_font(et_pleer_tiempo, &radio_14, 0);
    lv_obj_set_style_text_color(et_pleer_tiempo, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_pos(et_pleer_tiempo, 122, ALTO_CABECERA + 48);

    et_pleer_estado = lv_label_create(pantalla_actual);
    lv_label_set_text(et_pleer_estado, "");
    lv_obj_set_style_text_font(et_pleer_estado, &radio_14, 0);
    lv_obj_set_style_text_color(et_pleer_estado, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_pos(et_pleer_estado, 122, ALTO_CABECERA + 68);

    crear_espectro_pleer();

    barra_pleer = lv_slider_create(pantalla_actual);
    lv_obj_set_size(barra_pleer, 296, 10);
    lv_obj_set_pos(barra_pleer, 12, ALTO_CABECERA + 115);
    lv_slider_set_range(barra_pleer, 0, 1000);
    lv_obj_set_style_bg_color(barra_pleer, lv_color_hex(COLOR_LINEA), LV_PART_MAIN);
    lv_obj_set_style_bg_color(barra_pleer, lv_color_hex(COLOR_ACENTO), LV_PART_INDICATOR);
    lv_obj_set_style_radius(barra_pleer, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(barra_pleer, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(barra_pleer, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(barra_pleer, lv_color_hex(COLOR_ACENTO), LV_PART_KNOB);
    lv_obj_set_style_radius(barra_pleer, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_style_pad_all(barra_pleer, 4, LV_PART_KNOB);
    lv_obj_set_ext_click_area(barra_pleer, 14);
    lv_obj_add_event_cb(barra_pleer, al_buscar_posicion, LV_EVENT_RELEASED, NULL);

    /* Единый ряд управления: Zz, назад, play/pause, вперёд, stop, обзор. */
    const int xs[6] = {16, 66, 116, 166, 216, 266};
    lv_obj_t *dormir = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_14,
                                     "Zz", al_pulsar_dormir_pleer);
    lv_obj_set_pos(dormir, xs[0], 158);
    icono_dormir_pleer = lv_obj_get_child(dormir, 0);
    pintar_dormir_pleer();
    lv_obj_t *prev = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20, LV_SYMBOL_PREV, al_previo);
    lv_obj_set_pos(prev, xs[1], 158);
    btn_play_pleer = boton_redondo(pantalla_actual, 36, 34, COLOR_ACENTO, &radio_20, LV_SYMBOL_PAUSE, al_pausa_btn);
    lv_obj_set_pos(btn_play_pleer, xs[2], 158);
    icono_pausa_pleer = lv_obj_get_child(btn_play_pleer, 0);
    lv_obj_t *sig = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20, LV_SYMBOL_NEXT, al_siguiente);
    lv_obj_set_pos(sig, xs[3], 158);
    lv_obj_t *parada = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20, LV_SYMBOL_STOP, al_parar);
    lv_obj_set_pos(parada, xs[4], 158);
    lv_obj_t *explorar = boton_redondo(pantalla_actual, 36, 34, COLOR_LINEA, &radio_20,
                                       ICONO_CARPETA, al_volver_explorador);
    lv_obj_set_pos(explorar, xs[5], 158);

    /* громкость, как на «Играет» */
    icono_volumen = lv_label_create(pantalla_actual);
    lv_label_set_text(icono_volumen, LV_SYMBOL_VOLUME_MID);
    lv_obj_set_style_text_font(icono_volumen, &radio_20, 0);
    lv_obj_set_style_text_color(icono_volumen, lv_color_hex(COLOR_SECUNDARIO), 0);

    slider_volumen = lv_slider_create(pantalla_actual);
    lv_slider_set_range(slider_volumen, 0, 100);
    lv_slider_set_value(slider_volumen, ajustes.volumen, LV_ANIM_OFF);
    lv_obj_set_width(slider_volumen, 190);
    lv_obj_set_height(slider_volumen, 8);
    lv_obj_set_ext_click_area(slider_volumen, 12);
    lv_obj_add_event_cb(slider_volumen, al_mover_volumen, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(slider_volumen, al_mover_volumen, LV_EVENT_RELEASED, NULL);

    etiqueta_volumen = lv_label_create(pantalla_actual);
    lv_label_set_text_fmt(etiqueta_volumen, "%d", ajustes.volumen);
    lv_obj_set_style_text_color(etiqueta_volumen, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_font(etiqueta_volumen, &radio_14, 0);

    reserva_volumen = -1;   /* пересчитать место, даже если размер не менялся */
    colocar_volumen();
    bateria_al_cambiar(colocar_volumen);

    actualizar_icono_pausa();
    if (!pedida_repro) {
        lv_label_set_text(et_pleer_estado, TR("Stopped", "Остановлено"));
        lv_label_set_text(et_pleer_tiempo, "00:00");
    }
    actualizar_portada();
}
static void crear_interfaz(void)
{
    bool jugando = pedida_repro && (audio_archivo_sonando() || audio_en_pausa() ||
                                    audio_estado() == AUDIO_CONECTANDO);
    bool con_pleer = modo_pleer;

    /* Удаляем подсказку пустого плеера при каждом перестроении экрана:
     * иначе она оставалась поверх уже выбранного трека. */
    if (et_pleer_vacio != NULL) {
        lv_obj_del(et_pleer_vacio);
        et_pleer_vacio = NULL;
    }

    if (lista != NULL) {
        lv_obj_del(lista);
        lista = NULL;
    }
    if (panel_pleer != NULL) {
        /* Invalidate child pointers before deleting their parent. LVGL can
         * emit delete events while walking the object tree. */
        lv_obj_t *anterior = panel_pleer;
        panel_pleer = NULL;
        barra = NULL;
        etiqueta_tiempo = NULL;
        icono_pausa = NULL;
        icono_dormir_panel = NULL;
        lv_obj_del(anterior);
    }
    if (marco_portada != NULL) {
        lv_obj_t *anterior = marco_portada;
        marco_portada = NULL;
        img_portada = NULL;
        icono_portada = NULL;
        lv_obj_del(anterior);
    }
    if (btn_play_pleer != NULL) {
        /* The child label is deleted with its parent. Clear both references
         * first so the playback timer cannot touch a detached LVGL object. */
        lv_obj_t *anterior = btn_play_pleer;
        btn_play_pleer = NULL;
        icono_pausa_pleer = NULL;
        icono_dormir_pleer = NULL;
        lv_obj_del(anterior);
    }
    if (et_pleer_nombre != NULL) {
        lv_obj_del(et_pleer_nombre);
        et_pleer_nombre = NULL;
    }
    if (et_pleer_tiempo != NULL) {
        lv_obj_del(et_pleer_tiempo);
        et_pleer_tiempo = NULL;
    }
    if (et_pleer_estado != NULL) {
        lv_obj_del(et_pleer_estado);
        et_pleer_estado = NULL;
    }
    if (barra_pleer != NULL) {
        lv_obj_del(barra_pleer);
        barra_pleer = NULL;
    }
    if (slider_volumen != NULL) {
        lv_obj_del(slider_volumen);
        slider_volumen = NULL;
    }
    if (etiqueta_volumen != NULL) {
        lv_obj_del(etiqueta_volumen);
        etiqueta_volumen = NULL;
    }
    if (icono_volumen != NULL) {
        lv_obj_del(icono_volumen);
        icono_volumen = NULL;
    }

    /* видимость кнопок шапки: плеер ↔ проводник */
    if (btn_pleer != NULL) {
        if (jugando && !con_pleer) {
            lv_obj_clear_flag(btn_pleer, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(btn_pleer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (btn_explorador != NULL) {
        if (con_pleer) {
            lv_obj_clear_flag(btn_explorador, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(btn_explorador, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (con_pleer) {
        crear_pleer();
        return;
    }

    lista = comun_lista(pantalla_actual, al_elegir_fila);
    lv_obj_set_height(lista, PANTALLA_ALTO - ALTO_CABECERA - bateria_reserva()
                                - (pedida_repro && audio_archivo_sonando() ? ALTO_PLEER : 0));

    filas_extra = 1;
    comun_lista_agregar(lista, LV_SYMBOL_AUDIO, TR("Back to player", "Вернуться в плеер"), NULL, false);
    if (dir_actual[0] != 0) {
        comun_lista_agregar(lista, LV_SYMBOL_UP, TR("Up one folder", "На уровень выше"), NULL, false);
        filas_extra++;
    }
    if (fallo_repro) {
        comun_lista_agregar(lista, LV_SYMBOL_WARNING,
                            TR("Could not play that file", "Не удалось воспроизвести файл"), NULL, true);
        filas_extra++;
        /* техническое сообщение библиотеки: видно, в чём дело */
        const char *aviso = audio_ultimo_aviso();
        if (aviso[0] != '\0') {
            char fila[52];
            comun_texto_seguro(aviso, fila, sizeof(fila));
            comun_lista_agregar(lista, LV_SYMBOL_CLOSE, fila, NULL, true);
            filas_extra++;
        }
    } else if (num_entradas < 0) {
        comun_lista_agregar(lista, LV_SYMBOL_WARNING,
                            TR("Insert a FAT32 card", "Вставьте карту памяти (FAT32)"), NULL, true);
        filas_extra++;
    } else if (num_entradas == 0) {
        comun_lista_agregar(lista, LV_SYMBOL_WARNING,
                            TR("Card is empty", "На карте ничего нет"), NULL, true);
        filas_extra++;
    }
    for (int i = 0; i < num_entradas; i++) {
        char fila[TAM_NOMBRE + 4];
        comun_texto_seguro(nombres[i], fila, sizeof(fila));
        const char *nota = (pedida_repro && i == reproducida) ? TR("Playing", "Играет") : NULL;
        comun_lista_agregar(lista, tipos[i] == FILA_CARPETA ? ICONO_CARPETA : LV_SYMBOL_AUDIO,
                            fila, nota, false);
    }
    if (pedida_repro && audio_archivo_sonando()) {
        crear_panel();
    }
}

static void reproducir(int i)
{
    /* When called by the background end-of-track watcher, keep the active
     * screen (for example the photo slideshow) untouched. Manual selection
     * from the music player still refreshes its interface as before.
     */
    bool actualizar_pantalla = pantalla_actual != NULL && lv_scr_act() == pantalla_actual;
    char ruta[256];
    hal_sd_ruta(dir_actual, nombres[i], ruta, sizeof(ruta));
    limpiar_portada();
    reproducida = i;
    pedida_repro = true;
    fallo_repro = false;
    modo_pleer = true;   /* тап по файлу — сразу окно плеера */
    audio_reproducir_archivo(ruta);
    ajustes_recordar_mp3(ruta);
    if (actualizar_pantalla) crear_interfaz();
}

/* Restore the last selected MP3 in the background after boot. No player
 * screen is created here; the Home screen remains visible. */

bool ui_archivos_reanudar(const char *ruta)
{
    if (ruta == NULL || ruta[0] != '/') return false;
    char copia[256];
    strncpy(copia, ruta, sizeof(copia) - 1);
    copia[sizeof(copia) - 1] = '\0';

    char *nombre = strrchr(copia, '/');
    if (nombre == NULL || nombre[1] == '\0') return false;
    *nombre++ = '\0';
    if (strlen(copia) >= sizeof(dir_actual)) return false;
    strncpy(dir_actual, copia, sizeof(dir_actual) - 1);
    dir_actual[sizeof(dir_actual) - 1] = '\0';

    num_entradas = hal_sd_entradas(dir_actual, nombres, tipos, MAX_ENTRADAS);
    if (num_entradas <= 0) return false;
    for (int i = 0; i < num_entradas; i++) {
        if (tipos[i] == FILA_MP3 && strcmp(nombres[i], nombre) == 0) {
            reproducir(i);
            return true;
        }
    }
    return false;
}


static void cargar_carpeta(void)
{
    num_entradas = hal_sd_entradas(dir_actual, nombres, tipos, MAX_ENTRADAS);
    /* заголовок — имя текущей папки */
    if (titulo != NULL) {
        char texto[64];
        if (dir_actual[0] == '\0') {
            snprintf(texto, sizeof(texto), "%s", TR("Music", "Музыка"));
        } else {
            const char *fin = strrchr(dir_actual, '/');
            const char *nombre = fin != NULL ? fin + 1 : dir_actual;
            comun_texto_seguro(nombre, texto, sizeof(texto));
        }
        lv_label_set_text(titulo, texto);
    }
    crear_interfaz();
}

static void al_elegir_fila(uint16_t fila)
{
    if (fila == 0) {
        modo_pleer = true;
        crear_interfaz();
        return;
    }
    if (dir_actual[0] != 0 && fila == 1) {
        char *corte = strrchr(dir_actual, '/');
        if (corte != NULL) *corte = 0;
        else dir_actual[0] = 0;
        cargar_carpeta();
        return;
    }
    int i = fila - filas_extra;
    if (i < 0 || i >= num_entradas) {
        return;
    }
    if (tipos[i] == FILA_CARPETA) {
        char ruta[160];
        hal_sd_ruta(dir_actual, nombres[i], ruta, sizeof(ruta));
        strncpy(dir_actual, ruta, sizeof(dir_actual) - 1);
        dir_actual[sizeof(dir_actual) - 1] = '\0';
        cargar_carpeta();
    } else {
        reproducir(i);
    }
}

/* Следим за концом файла, ошибкой и прогрессом */
static void vigilar(lv_timer_t *t)
{
    (void)t;
    actualizar_portada();
    pintar_dormir_pleer();
    EstadoAudio estado = audio_estado();
    /* A paused decoder may temporarily report AUDIO_PARADO on some
     * library/board combinations. Do not interpret that as end-of-file:
     * keep the player screen and the selected track while paused. */
    if (pedida_repro && reproducida >= 0 && estado == AUDIO_PARADO && !audio_en_pausa()) {
        /* файл доиграл: следующий mp3 этой папки, а их нет — стоп */
        int siguiente = -1;
        for (int i = reproducida + 1; i < num_entradas; i++) {
            if (tipos[i] == FILA_MP3) {
                siguiente = i;
                break;
            }
        }
        if (siguiente >= 0) {
            reproducir(siguiente);
        } else {
            pedida_repro = false;
            reproducida = -1;
            modo_pleer = false;
            ajustes_recordar_parada();
            /* Rebuild only when the music player is still the active screen.
             * During slideshow playback the next-track logic must continue
             * silently in the background without replacing the photo viewer.
             */
            if (pantalla_actual != NULL && lv_scr_act() == pantalla_actual) {
                crear_interfaz();
            }
        }
        return;
    }
    if (pedida_repro && estado == AUDIO_ERROR) {
        /* Keep the selected track and player visible. A tap on Play retries it. */
        actualizar_icono_pausa();
        if (modo_pleer && et_pleer_estado != NULL) {
            lv_label_set_text(et_pleer_estado,
                              TR("Playback error — tap Play to retry",
                                 "Ошибка воспроизведения — нажмите Play для повтора"));
        }
        return;
    }
    if (pedida_repro && (audio_archivo_sonando() || audio_en_pausa() || estado == AUDIO_CONECTANDO)) {
        int s, l;
        audio_progreso(&s, &l);
        if (estado == AUDIO_CONECTANDO) {
            texto_tiempo[0] = '\0';
        } else if (l > 0) {
            snprintf(texto_tiempo, sizeof(texto_tiempo), "%02d:%02d / %02d:%02d",
                     s / 60, s % 60, l / 60, l % 60);
        } else {
            snprintf(texto_tiempo, sizeof(texto_tiempo), "%02d:%02d", s / 60, s % 60);
        }
        if (etiqueta_tiempo != NULL) {
            lv_label_set_text(etiqueta_tiempo, texto_tiempo);
            if (barra != NULL && l > 0) {
                lv_bar_set_value(barra, s * 100 / l, LV_ANIM_OFF);
            }
        }
        actualizar_icono_pausa();
        if (modo_pleer) {
            if (et_pleer_tiempo != NULL) {
                lv_label_set_text(et_pleer_tiempo, texto_tiempo);
            }
            if (barra_pleer != NULL) {
                if (!lv_obj_has_state(barra_pleer, LV_STATE_PRESSED)) {
                    lv_slider_set_value(barra_pleer, l > 0 ? s * 1000 / l : 0, LV_ANIM_OFF);
                }
            }
            if (et_pleer_estado != NULL) {
                if (audio_en_pausa()) {
                    lv_label_set_text(et_pleer_estado, TR("Paused", "Пауза"));
                } else if (estado == AUDIO_CONECTANDO) {
                    lv_label_set_text(et_pleer_estado, TR("Reading file...", "Читаю файл..."));
                } else {
                    lv_label_set_text(et_pleer_estado, "");
                }
            }
        }
    }
}

lv_obj_t *pantalla_archivos(void)
{
    /* Entering the SD player from radio/video must stop that source. If an
     * SD track is already active, keep it when merely reopening its screen. */
    if (!audio_modo_archivo()) ui_archivos_cancelar_reproduccion();
    pantalla_actual = comun_pantalla();
    lista = NULL;
    panel_pleer = NULL;
    barra = NULL;
    etiqueta_tiempo = NULL;
    icono_pausa = NULL;
    btn_pleer = NULL;
    btn_explorador = NULL;
    btn_play_pleer = NULL;
    icono_pausa_pleer = NULL;
    et_pleer_nombre = NULL;
    et_pleer_tiempo = NULL;
    et_pleer_estado = NULL;
    barra_pleer = NULL;
    slider_volumen = NULL;
    etiqueta_volumen = NULL;
    icono_volumen = NULL;
    fallo_repro = false;
    /* Сразу открываем плеер; файл выбирается отдельной кнопкой обзора. */
    modo_pleer = true;
    /* Restore the last selected MP3 every time the music player is opened.
     * If it is already playing, only rebuild its row index; otherwise start it. */
    bool archivo_activo = audio_modo_archivo() &&
        (audio_estado() == AUDIO_SONANDO || audio_estado() == AUDIO_CONECTANDO ||
         audio_en_pausa());
    if (archivo_activo && ajustes.ultimo_mp3[0] != '\0') {
        char ruta[256];
        strncpy(ruta, ajustes.ultimo_mp3, sizeof(ruta) - 1);
        ruta[sizeof(ruta) - 1] = '\0';
        char *nombre = strrchr(ruta, '/');
        if (nombre != NULL && nombre[1] != '\0') {
            *nombre++ = '\0';
            if (strlen(ruta) < sizeof(dir_actual)) {
                strncpy(dir_actual, ruta, sizeof(dir_actual) - 1);
                dir_actual[sizeof(dir_actual) - 1] = '\0';
                num_entradas = hal_sd_entradas(dir_actual, nombres, tipos, MAX_ENTRADAS);
                reproducida = -1;
                for (int i = 0; i < num_entradas; i++) {
                    if (tipos[i] == FILA_MP3 && strcmp(nombres[i], nombre) == 0) {
                        reproducida = i;
                        break;
                    }
                }
                pedida_repro = reproducida >= 0;
                modo_pleer = true;
            }
        }
    } else {
        if (pedida_repro && audio_estado() == AUDIO_PARADO && !audio_en_pausa()) {
            pedida_repro = false;
            reproducida = -1;
        }
        bool restaurado = ajustes.ultimo_mp3[0] != '\0' &&
            ui_archivos_reanudar(ajustes.ultimo_mp3);
        if (!restaurado) {
            char primero[256];
            if (hal_sd_buscar_primero(HAL_SD_MP3, primero, sizeof(primero))) {
                printf("[music] saved track unavailable; starting first MP3: %s\\n", primero);
                (void)ui_archivos_reanudar(primero);
            } else {
                printf("[music] no MP3 files found on SD\\n");
            }
        }
    }

    comun_cabecera(pantalla_actual, TR("Music", "Музыка"), false, &titulo);

    cargar_carpeta();
    if (vigilante == NULL) {
        vigilante = lv_timer_create(vigilar, 300, NULL);
    }
    lv_obj_add_event_cb(pantalla_actual, al_borrar_pantalla, LV_EVENT_DELETE, NULL);
    return pantalla_actual;
}
