/**
 * Главное меню: открывается после логотипа и служит домом.
 *
 * Четыре крупные кнопки со значками: «Радио» (карта мира), «Плеер» (mp3 с
 * карты), «Настройки» (та же панель, что по долгому нажатию заголовка) и
 * «Выключение» (глубокий сон; чтобы не выключить случайно, выключение нужно
 * подтвердить вторым касанием в течение 3 секунд). Текста на кнопках нет:
 * значки крупные и понятные, полоса батареи внизу остаётся свободной.
 *
 * Звук глобальный: если играет станция или файл, в меню они продолжают
 * звучать — навигация их не трогает.
 */
#include "nav.h"
#include "common.h"
#include "ui.h"
#include "hal.h"
#include "alarms.h"
#include "settings.h"
#include "language.h"

#include <lvgl.h>
#include <string.h>

/* Полоса внизу для значков батареи и Wi-Fi (рисуются на слое поверх) */
#define Y_FILA_1 36
#define Y_FILA_2 118
#define ALTO_BOTON 74

static lv_obj_t *pantalla_actual;
static lv_obj_t *boton_apagar;
static lv_obj_t *etiqueta_apagar;
static lv_timer_t *confirmacion;  /* второе касание в течение 3 с выключает */

static void al_borrar(lv_event_t *e)
{
    (void)e;
    if (confirmacion != NULL) {
        lv_timer_del(confirmacion);
        confirmacion = NULL;
    }
    boton_apagar = NULL;
    etiqueta_apagar = NULL;
}

static void apagar_radio(void)
{
    audio_parar();
    ajustes_guardar();
    hal_apagar(alarmas_segundos_para_despertar());
}

static void quitar_confirmacion(lv_timer_t *t)
{
    (void)t;
    confirmacion = NULL;
    if (etiqueta_apagar != NULL && boton_apagar != NULL) {
        lv_obj_set_style_bg_color(boton_apagar, lv_color_hex(COLOR_LINEA), 0);
    }
}

/* Первое касание просит подтвердить, второе выключает */
static void al_apagar(lv_event_t *e)
{
    (void)e;
    if (confirmacion == NULL) {
        confirmacion = lv_timer_create(quitar_confirmacion, 3000, NULL);
        if (etiqueta_apagar != NULL && boton_apagar != NULL) {
            lv_obj_set_style_bg_color(boton_apagar, lv_color_hex(COLOR_ERROR), 0);
        }
    } else {
        apagar_radio();
    }
}

static void al_radio(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_MUNDO);
}

static void al_pleer(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_ARCHIVOS);
}

static void al_ajustes(lv_event_t *e)
{
    (void)e;
    ui_ajustes_abrir();
}

static lv_obj_t *boton_grande(lv_coord_t x, lv_coord_t y, const char *icono, lv_event_cb_t accion)
{
    lv_obj_t *b = lv_btn_create(pantalla_actual);
    lv_obj_set_size(b, 148, ALTO_BOTON);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x111F2D), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_CABECERA), LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_30, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, accion, LV_EVENT_CLICKED, NULL);
    lv_obj_t *etiqueta = lv_label_create(b);
    lv_label_set_text(etiqueta, icono);
    lv_obj_set_style_text_font(etiqueta, &radio_28, 0);
    lv_obj_center(etiqueta);
    return b;
}

lv_obj_t *pantalla_menu(void)
{
    pantalla_actual = comun_pantalla();
    boton_apagar = NULL;
    etiqueta_apagar = NULL;
    confirmacion = NULL;

    comun_cabecera(pantalla_actual, TR("Menu", "Меню"), false, NULL);

    boton_grande(8, Y_FILA_1, LV_SYMBOL_VOLUME_MAX, al_radio);
    boton_grande(164, Y_FILA_1, LV_SYMBOL_AUDIO, al_pleer);

    boton_grande(8, Y_FILA_2, LV_SYMBOL_SETTINGS, al_ajustes);
    boton_apagar = boton_grande(164, Y_FILA_2, LV_SYMBOL_POWER, al_apagar);
    etiqueta_apagar = lv_obj_get_child(boton_apagar, 0);

    lv_obj_add_event_cb(pantalla_actual, al_borrar, LV_EVENT_DELETE, NULL);
    return pantalla_actual;
}
