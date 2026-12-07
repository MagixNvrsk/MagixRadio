/**
 * Quick settings menu: open it by holding the world-map title.
 * It lets the user change the language, Wi-Fi, LED and weather location,
 * and power off the radio. It is drawn on the LVGL top layer.
 *
 * Layout (320x240): title at the top; large buttons in two columns on the
 * left (language and alarms, Wi-Fi and light, power-off slider, brightness
 * and Close), plus a right-hand icon column (location, station update, audio output).
 */
#include "ui.h"
#include "nav.h"
#include "common.h"
#include "settings.h"
#include "battery.h"
#include "alarms.h"
#include "hal.h"
#include "language.h"
#include "radio_time.h"
#include "light.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define X_IZQUIERDA    8
#define ANCHO_BOTON    120
#define SEPARACION     8
#define ANCHO_IZQUIERDA (2 * ANCHO_BOTON + SEPARACION)    /* 248 */
#define X_ICONOS       (PANTALLA_ANCHO - 8 - ANCHO_ICONO)  /* 266 */
#define ANCHO_ICONO    46
#define Y_FILA(n)      (44 + (n) * 48)                     /* 44, 92, 140, 188 */

static lv_obj_t *capa;
static bool apagar_armado;
static bool apagando;
static lv_obj_t *boton_apagar;
static lv_obj_t *confirmacion_reset;
static lv_timer_t *temporizador_apagar;
static lv_timer_t *temporizador_mantener;

/* Current local date and time, refreshed while the settings overlay is open. */
static lv_obj_t *etiqueta_reloj;
static lv_timer_t *temporizador_reloj;

static void al_pedir_reset(lv_event_t *e);

static void boton_modo_personalizado(lv_obj_t *padre)
{
    lv_obj_t *b = lv_btn_create(padre);
    lv_obj_set_size(b, 46, 40);
    lv_obj_set_pos(b, PANTALLA_ANCHO - 54, Y_FILA(3));
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ajustes_usa_personalizados() ? COLOR_ACENTO : 0x111F2D), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_add_event_cb(b, al_pedir_reset, LV_EVENT_CLICKED, NULL);
    lv_obj_t *etiqueta = lv_label_create(b);
    lv_label_set_text(etiqueta, ajustes_usa_personalizados() ? "USR ON" : "USR OFF");
    lv_obj_set_style_text_font(etiqueta, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta, lv_color_hex(ajustes_usa_personalizados() ? COLOR_FONDO : COLOR_TEXTO), 0);
    lv_obj_center(etiqueta);
}

static lv_obj_t *boton(lv_obj_t *padre, const char *texto, bool marcado, lv_event_cb_t accion, void *dato,
                       lv_coord_t ancho);

static void actualizar_reloj(lv_timer_t *t)
{
    (void)t;
    if (etiqueta_reloj == NULL) return;

    int anio, mes, dia, dia_semana, hora, minuto;
    char texto[24];
    if (hal_fecha(&anio, &mes, &dia, &dia_semana) && hal_hora(&hora, &minuto)) {
        snprintf(texto, sizeof(texto), "%02d.%02d.%02d %02d:%02d", dia, mes, anio % 100, hora, minuto);
    } else {
        snprintf(texto, sizeof(texto), "%s", TR("--.-- --:--", "--.-- --:--"));
    }
    lv_label_set_text(etiqueta_reloj, texto);
}

static void crear_reloj(lv_obj_t *padre)
{
    etiqueta_reloj = lv_label_create(padre);
    lv_obj_set_width(etiqueta_reloj, 140);
    lv_label_set_long_mode(etiqueta_reloj, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(etiqueta_reloj, &radio_14, 0);
    lv_obj_set_style_text_align(etiqueta_reloj, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(etiqueta_reloj, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_align(etiqueta_reloj, LV_ALIGN_TOP_RIGHT, -8, 14);
    actualizar_reloj(NULL);
    temporizador_reloj = lv_timer_create(actualizar_reloj, 15000, NULL);
}

/* Brief notice at the top (e.g. when switching to the DAC); temporarily covers the title. */
#define TIEMPO_AVISO_DAC 3500  /* ms */
static lv_obj_t *aviso;
static lv_timer_t *temporizador_aviso;

static void quitar_aviso(void)
{
    if (temporizador_aviso != NULL) {
        lv_timer_del(temporizador_aviso);
        temporizador_aviso = NULL;
    }
    if (aviso != NULL) {
        lv_obj_del(aviso);
        aviso = NULL;
    }
}

static void al_acabar_aviso(lv_timer_t *t)
{
    (void)t;
    temporizador_aviso = NULL;  /* de una sola vez: LVGL lo borra al acabar */
    quitar_aviso();
}

static void mostrar_aviso(const char *texto)
{
    quitar_aviso();
    aviso = lv_obj_create(capa);
    lv_obj_remove_style_all(aviso);
    lv_obj_set_size(aviso, PANTALLA_ANCHO - 16, 40);
    lv_obj_set_pos(aviso, 8, 2);
    lv_obj_set_style_radius(aviso, 8, 0);
    lv_obj_set_style_bg_color(aviso, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_bg_opa(aviso, LV_OPA_COVER, 0);
    lv_obj_clear_flag(aviso, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *etiqueta = lv_label_create(aviso);
    lv_label_set_text(etiqueta, texto);
    lv_label_set_long_mode(etiqueta, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(etiqueta, PANTALLA_ANCHO - 32);
    lv_obj_set_style_text_font(etiqueta, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_set_style_text_align(etiqueta, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(etiqueta);
    temporizador_aviso = lv_timer_create(al_acabar_aviso, TIEMPO_AVISO_DAC, NULL);
    lv_timer_set_repeat_count(temporizador_aviso, 1);
}

static void cerrar(void)
{
    if (temporizador_apagar != NULL) {
        lv_timer_del(temporizador_apagar);
        temporizador_apagar = NULL;
    }
    if (temporizador_mantener != NULL) {
        lv_timer_del(temporizador_mantener);
        temporizador_mantener = NULL;
    }
    apagar_armado = false;
    boton_apagar = NULL;
    confirmacion_reset = NULL;
    if (temporizador_reloj != NULL) {
        lv_timer_del(temporizador_reloj);
        temporizador_reloj = NULL;
    }
    etiqueta_reloj = NULL;
    if (temporizador_aviso != NULL) {
        lv_timer_del(temporizador_aviso);
        temporizador_aviso = NULL;
    }
    aviso = NULL;  /* se borra con la capa */
    if (capa != NULL) {
        lv_obj_del_async(capa);
        capa = NULL;
    }
    bateria_al_frente(false);
}

static void cerrar_confirmacion_reset(void)
{
    if (confirmacion_reset != NULL) {
        lv_obj_del(confirmacion_reset);
        confirmacion_reset = NULL;
    }
}

static void al_cancelar_reset(lv_event_t *e)
{
    (void)e;
    cerrar_confirmacion_reset();
}

static void al_confirmar_reset(lv_event_t *e)
{
    (void)e;
    cerrar_confirmacion_reset();
    bool activar = !ajustes_usa_personalizados();
    /* Do not persist the final playback state while leaving custom mode. */
    if (!activar) ajustes_personalizados_poner(false);
    audio_parar();
    if (activar) ajustes_personalizados_poner(true);
    hal_reiniciar();
}

static void al_pedir_reset(lv_event_t *e)
{
    (void)e;
    if (confirmacion_reset != NULL) return;

    confirmacion_reset = lv_obj_create(capa);
    lv_obj_remove_style_all(confirmacion_reset);
    lv_obj_set_size(confirmacion_reset, PANTALLA_ANCHO, PANTALLA_ALTO);
    lv_obj_set_style_bg_color(confirmacion_reset, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(confirmacion_reset, LV_OPA_80, 0);
    lv_obj_add_flag(confirmacion_reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(confirmacion_reset, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *panel = lv_obj_create(confirmacion_reset);
    lv_obj_set_size(panel, 292, 164);
    lv_obj_center(panel);
    lv_obj_set_style_radius(panel, 12, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *mensaje = lv_label_create(panel);
    lv_label_set_text(mensaje, TR(
        "Change settings mode? When enabled, saved settings are loaded and changes are stored. When disabled, factory defaults are used and user settings are neither read nor saved.",
        "Изменить режим настроек? Если включено — сохранённые настройки загружаются и изменения записываются. Если выключено — используются значения по умолчанию, пользовательские данные не читаются и не сохраняются."));
    lv_obj_set_width(mensaje, 268);
    lv_label_set_long_mode(mensaje, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(mensaje, &radio_14, 0);
    lv_obj_set_style_text_align(mensaje, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(mensaje, LV_ALIGN_TOP_MID, 0, 12);

    lv_obj_t *cancelar = boton(panel, TR("Cancel", "Отмена"), false, al_cancelar_reset, NULL, 112);
    lv_obj_align(cancelar, LV_ALIGN_BOTTOM_LEFT, 8, -8);
    lv_obj_t *confirmar = boton(panel, ajustes_usa_personalizados() ? TR("Disable", "Выключить") : TR("Enable", "Включить"), false, al_confirmar_reset, NULL, 112);
    lv_obj_set_style_border_color(confirmar, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_align(confirmar, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
}

static void al_cerrar(lv_event_t *e)
{
    (void)e;
    cerrar();
}

static void al_elegir_idioma(lv_event_t *e)
{
    bool ruso = (bool)(uintptr_t)lv_event_get_user_data(e);
    cerrar();
    if (ruso != ajustes.ruso) {
        ajustes_poner_idioma(ruso);
        datos_cargar_indice(&nav.indice);  /* nombres de regiones en el nuevo idioma */
        nav_reiniciar();                   /* rehace el mapamundi con los textos nuevos */
    }
}

static void al_alarmas(lv_event_t *e)
{
    (void)e;
    cerrar();
    nav_ir(PANT_ALARMAS);
}

static void al_actualizar(lv_event_t *e)
{
    (void)e;
    cerrar();
    nav_ir(PANT_ACTUALIZAR);
}

static void al_horas(lv_event_t *e)
{
    (void)e;
    cerrar();
    nav_ir(PANT_HORAS);
}

static const char *texto_zastavka(void)
{
    return ajustes.zastavka_foto
        ? TR(LV_SYMBOL_IMAGE " Photos", LV_SYMBOL_IMAGE " Фото")
        : TR("Time", "Время");
}

static void al_zastavka(lv_event_t *e)
{
    ajustes.zastavka_foto = !ajustes.zastavka_foto;
    ajustes_guardar();
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), texto_zastavka());
}

static void al_ubicacion(lv_event_t *e)
{
    (void)e;
    cerrar();
    nav_ir(PANT_UBICACION);
}

static void al_wifi(lv_event_t *e)
{
    (void)e;
    cerrar();
    nav_ir(PANT_RED);  /* скан сетей на самой радио; портал по QR — из его шапки */
}

/* Light button label for the selected mode. */
static const char *texto_luz(void)
{
    switch (ajustes.luz) {
    case LUZ_APAGADA: return TR("Light: off", "Свет: выкл");
    case LUZ_ESTADO: return TR("Light: on", "Свет: постоянно");
    default: return TR("Light: beat", "Свет: ритм");
    }
}

/* Each tap cycles through beat -> off -> steady -> beat. */
static void al_luz(lv_event_t *e)
{
    ajustes.luz = (uint8_t)((ajustes.luz + 1) % NUM_MODOS_LUZ);
    ajustes_guardar();
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), texto_luz());
}

static const char *texto_brillo(void)
{
    switch (ajustes.luz_brillo) {
    case 0: return TR("Glow: low", "Экран: низкая");
    case 1: return TR("Glow: medium", "Экран: средняя");
    default: return TR("Glow: high", "Экран: высокая");
    }
}

/* Each tap advances brightness: low -> medium -> high. */
static void al_brillo(lv_event_t *e)
{
    ajustes.luz_brillo = (uint8_t)((ajustes.luz_brillo + 1) % NUM_BRILLOS_LUZ);
    ajustes_guardar();
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), texto_brillo());
}

/* Audio output: built-in speaker or external I2S DAC connected to an
 * amplifier. If a station is playing, playback continues through the new output. */
static const char *texto_salida(void)
{
    return ajustes.salida_externa ? "DAC" : LV_SYMBOL_VOLUME_MAX;
}

static void al_salida(lv_event_t *e)
{
    ajustes.salida_externa = !ajustes.salida_externa;
    ajustes_guardar();
    audio_salida(ajustes.salida_externa);
    /* Highlight the button while the external DAC is selected. */
    lv_obj_t *b = lv_event_get_target(e);
    lv_obj_t *etiqueta = lv_obj_get_child(b, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ajustes.salida_externa ? COLOR_ACENTO : COLOR_LINEA), 0);
    lv_obj_set_style_text_color(etiqueta, lv_color_hex(ajustes.salida_externa ? COLOR_FONDO : COLOR_TEXTO), 0);
    lv_label_set_text(etiqueta, texto_salida());
    lv_obj_set_style_text_font(etiqueta, ajustes.salida_externa ? &radio_14 : &radio_20, 0);
    if (ajustes.salida_externa) {
        mostrar_aviso(TR("Sound now goes to the external DAC: the speaker stays silent",
                         "Звук идёт на внешний DAC: динамик молчит"));
    } else {
        quitar_aviso();
    }
}

/* Compact power control: tap once to arm, then hold for a deliberate shutdown.
 * The arm expires after four seconds, so a stray tap cannot leave it armed. */
static void desarmar_apagado(lv_timer_t *t)
{
    (void)t;
    temporizador_apagar = NULL;
    if (temporizador_mantener != NULL) {
        lv_timer_del(temporizador_mantener);
        temporizador_mantener = NULL;
    }
    apagar_armado = false;
    if (boton_apagar != NULL) {
        lv_obj_t *etiqueta = lv_obj_get_child(boton_apagar, 0);
        if (etiqueta != NULL) lv_label_set_text(etiqueta, LV_SYMBOL_POWER);
        lv_obj_set_style_bg_color(boton_apagar, lv_color_hex(0x111F2D), 0);
    }
}

static void al_tocar_apagar(lv_event_t *e)
{
    (void)e;
    if (apagar_armado || apagando) return;
    apagar_armado = true;
    lv_label_set_text(lv_obj_get_child(boton_apagar, 0), "!");
    lv_obj_set_style_bg_color(boton_apagar, lv_color_hex(COLOR_ERROR), 0);
    temporizador_apagar = lv_timer_create(desarmar_apagado, 4000, NULL);
    lv_timer_set_repeat_count(temporizador_apagar, 1);
}

static void apagar_ahora(void)
{
    if (!apagar_armado || apagando) return;
    if (temporizador_apagar != NULL) {
        lv_timer_del(temporizador_apagar);
        temporizador_apagar = NULL;
    }
    apagar_armado = false;
    apagando = true;
    audio_parar();
    ajustes_guardar();
    hal_apagar(alarmas_segundos_para_despertar());
}

static void al_acabar_espera_apagar(lv_timer_t *t)
{
    (void)t;
    temporizador_mantener = NULL;
    apagar_ahora();
}

static void al_presionar_apagar(lv_event_t *e)
{
    (void)e;
    if (!apagar_armado || apagando || temporizador_mantener != NULL) return;
    temporizador_mantener = lv_timer_create(al_acabar_espera_apagar, 1000, NULL);
    lv_timer_set_repeat_count(temporizador_mantener, 1);
}

static void al_soltar_apagar(lv_event_t *e)
{
    (void)e;
    if (temporizador_mantener != NULL) {
        lv_timer_del(temporizador_mantener);
        temporizador_mantener = NULL;
    }
}

static void boton_apagado(lv_obj_t *padre)
{
    boton_apagar = lv_btn_create(padre);
    lv_obj_set_size(boton_apagar, 30, 30);
    lv_obj_set_pos(boton_apagar, 136, 4);
    lv_obj_set_style_radius(boton_apagar, 15, 0);
    lv_obj_set_style_bg_color(boton_apagar, lv_color_hex(0x111F2D), 0);
    lv_obj_set_style_border_width(boton_apagar, 1, 0);
    lv_obj_set_style_border_color(boton_apagar, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_add_event_cb(boton_apagar, al_tocar_apagar, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(boton_apagar, al_presionar_apagar, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(boton_apagar, al_soltar_apagar, LV_EVENT_RELEASED, NULL);
    lv_obj_t *etiqueta = lv_label_create(boton_apagar);
    lv_label_set_text(etiqueta, LV_SYMBOL_POWER);
    lv_obj_set_style_text_font(etiqueta, &radio_14, 0);
    lv_obj_center(etiqueta);
}

static lv_obj_t *boton(lv_obj_t *padre, const char *texto, bool marcado, lv_event_cb_t accion, void *dato,
                       lv_coord_t ancho = 260)
{
    lv_obj_t *b = lv_btn_create(padre);
    lv_obj_set_size(b, ancho, 40);
    lv_obj_set_style_radius(b, 13, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(marcado ? COLOR_ACENTO : 0x111F2D), 0);
    lv_obj_set_style_border_width(b, marcado ? 0 : 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_border_opa(b, marcado ? LV_OPA_COVER : LV_OPA_30, 0);
    lv_obj_add_event_cb(b, accion, LV_EVENT_CLICKED, dato);
    lv_obj_t *etiqueta = lv_label_create(b);
    lv_label_set_text(etiqueta, texto);
    lv_obj_set_style_text_font(etiqueta, &radio_20, 0);
    lv_obj_set_style_text_color(etiqueta, lv_color_hex(marcado ? COLOR_FONDO : COLOR_TEXTO), 0);
    /* Use a smaller font if the label does not fit (e.g. "Light: beat"). */
    if (lv_txt_get_width(texto, strlen(texto), &radio_20, 0, LV_TEXT_FLAG_NONE) > ancho - 12) {
        lv_obj_set_style_text_font(etiqueta, &radio_14, 0);
    }
    lv_obj_center(etiqueta);
    return b;
}

/* Button at a fixed screen position. */
static lv_obj_t *boton_en(lv_coord_t x, lv_coord_t y, lv_coord_t ancho, const char *texto, bool marcado,
                          lv_event_cb_t accion, void *dato = NULL)
{
    lv_obj_t *b = boton(capa, texto, marcado, accion, dato, ancho);
    lv_obj_set_pos(b, x, y);
    return b;
}

void ui_ajustes_abrir(void)
{
    if (capa != NULL) {
        return;
    }
    capa = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(capa);
    lv_obj_set_size(capa, PANTALLA_ANCHO, PANTALLA_ALTO);
    lv_obj_set_style_bg_color(capa, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_set_style_bg_opa(capa, LV_OPA_COVER, 0);
    lv_obj_add_flag(capa, LV_OBJ_FLAG_CLICKABLE);  /* que no pasen toques debajo */
    lv_obj_clear_flag(capa, LV_OBJ_FLAG_SCROLLABLE);  /* que nada lo desplace */

    /* Title above the large buttons. */
    lv_obj_t *titulo = lv_label_create(capa);
    lv_label_set_text(titulo, TR(LV_SYMBOL_SETTINGS "  Settings", LV_SYMBOL_SETTINGS "  Настройки"));
    lv_obj_set_style_text_font(titulo, &radio_20, 0);
    lv_obj_set_style_text_color(titulo, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_pos(titulo, X_IZQUIERDA + 4, 12);
    crear_reloj(capa);

    /* Large buttons in two columns on the left. */
    const lv_coord_t x1 = X_IZQUIERDA, x2 = X_IZQUIERDA + ANCHO_BOTON + SEPARACION;
    boton_en(x1, Y_FILA(0), ANCHO_BOTON, ajustes.ruso ? "Русский" : "English", false, al_elegir_idioma,
             (void *)(uintptr_t)!ajustes.ruso);
    boton_en(x2, Y_FILA(0), ANCHO_BOTON, TR(LV_SYMBOL_BELL " Alarms", LV_SYMBOL_BELL " Будильники"), false,
             al_alarmas);
    /* Show the Wi-Fi signal strength (dBm) when connected. */
    char texto_wifi[24];
    int senal = hal_red_senal();
    if (senal != 0) {
        snprintf(texto_wifi, sizeof(texto_wifi), LV_SYMBOL_WIFI " %d dBm", senal);
    } else {
        snprintf(texto_wifi, sizeof(texto_wifi), "%s", TR(LV_SYMBOL_WIFI " Wi-Fi", LV_SYMBOL_WIFI " Wi-Fi"));
    }
    boton_en(x1, Y_FILA(1), ANCHO_BOTON, texto_wifi, false, al_wifi);
    boton_en(x2, Y_FILA(1), ANCHO_BOTON, texto_luz(), false, al_luz);
    boton_en(x1, Y_FILA(2), ANCHO_BOTON, TR("Clock", "Часы"), false, al_horas);
    boton_en(x2, Y_FILA(2), ANCHO_BOTON, texto_zastavka(), ajustes.zastavka_foto, al_zastavka);

    boton_en(x1, Y_FILA(3), ANCHO_BOTON, texto_brillo(), false, al_brillo);
    boton_en(x2, Y_FILA(3), ANCHO_BOTON, TR("Close", "Закрыть"), false, al_cerrar);

    /* Right-hand icon column: weather/time location, station updates and audio
     * output. Active options (manual location or external DAC) are highlighted. */
    boton_en(X_ICONOS, Y_FILA(0), ANCHO_ICONO, "\xEF\x8F\x85", ajustes.ubicacion_fija, al_ubicacion);
    boton_en(X_ICONOS, Y_FILA(1), ANCHO_ICONO, LV_SYMBOL_DOWNLOAD, false, al_actualizar);
    lv_obj_t *salida = boton_en(X_ICONOS, Y_FILA(2), ANCHO_ICONO, texto_salida(), ajustes.salida_externa,
                                al_salida);
    if (ajustes.salida_externa) {
        lv_obj_set_style_text_font(lv_obj_get_child(salida, 0), &radio_14, 0);
    }
    boton_apagado(capa);
    boton_modo_personalizado(capa);
    bateria_al_frente(true);
}

void ui_ajustes_cerrar(void)
{
    if (capa != NULL) cerrar();
}
