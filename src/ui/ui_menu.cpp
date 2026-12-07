/**
 * Main hub: Radio, Music, Photos and Video.
 * Settings stay in the compact header action; power-off remains in Settings.
 */
#include "nav.h"
#include "common.h"
#include "ui.h"
#include "language.h"
#include "settings.h"
#include "hal.h"
#include <string.h>

#include <lvgl.h>

#define Y_FILA_1 40
#define Y_FILA_2 124
#define ALTO_BOTON 74

static lv_obj_t *pantalla_actual;

static void al_radio(lv_event_t *e)
{
    (void)e;
    if (ajustes.hay_ultima) {
        nav.emisora = ajustes.ultima.emisora;
        memset(&nav.pais, 0, sizeof(nav.pais));
        strncpy(nav.pais.codigo, ajustes.ultima.pais, sizeof(nav.pais.codigo) - 1);
        strncpy(nav.pais.nombre, ajustes.ultima.nombre_pais, sizeof(nav.pais.nombre) - 1);
        nav.aleatoria = false;
        nav.sonando = nav.emisora;
        nav.hay_sonando = !audio_modo_archivo() &&
            (audio_estado() == AUDIO_SONANDO || audio_estado() == AUDIO_CONECTANDO);
        nav_ir(PANT_SONANDO);
    } else {
        nav_ir(PANT_MUNDO);
    }
}

static void al_pleer(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_ARCHIVOS);
}

static void al_fotos(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_FOTOS);
}

static void al_video(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_VIDEOS);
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
    lv_obj_t *cabecera = comun_cabecera(pantalla_actual, "MagixRadio", false, NULL);
    lv_obj_t *ajustes = comun_boton_cabecera(cabecera, LV_SYMBOL_SETTINGS, al_ajustes);
    lv_obj_align(ajustes, LV_ALIGN_RIGHT_MID, -44, 0);

    boton_grande(8, Y_FILA_1, LV_SYMBOL_VOLUME_MAX, al_radio);
    boton_grande(164, Y_FILA_1, LV_SYMBOL_AUDIO, al_pleer);
    boton_grande(8, Y_FILA_2, LV_SYMBOL_IMAGE, al_fotos);
    boton_grande(164, Y_FILA_2, LV_SYMBOL_VIDEO, al_video);
    return pantalla_actual;
}
