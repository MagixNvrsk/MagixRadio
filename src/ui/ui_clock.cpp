#include "nav.h"
#include "common.h"
#include "settings.h"
#include "radio_time.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

static lv_obj_t *pantalla;
static lv_obj_t *estado_hora;
static lv_obj_t *estado_zona;
static lv_obj_t *boton_verano;
static lv_timer_t *temporizador;

static void actualizar(lv_timer_t *t)
{
    (void)t;
    if (estado_hora == NULL) return;
    int h, m, y, mes, d, dow;
    char texto[64];
    if (hal_hora(&h, &m) && hal_fecha(&y, &mes, &d, &dow)) {
        snprintf(texto, sizeof(texto), "%02d:%02d   %02d.%02d.%04d", h, m, d, mes, y);
    } else {
        snprintf(texto, sizeof(texto), "%s", TR("Waiting for NTP...", "Ожидание синхронизации NTP..."));
    }
    lv_label_set_text(estado_hora, texto);
}

static void actualizar_verano(void)
{
    if (boton_verano != NULL) {
        lv_obj_t *label = lv_obj_get_child(boton_verano, 0);
        lv_label_set_text(label, ajustes.horario_verano
            ? TR("Daylight saving: automatic", "Летнее время: автоматически")
            : TR("Daylight saving: off", "Летнее время: выключено"));
    }
}

static void al_verano(lv_event_t *e)
{
    (void)e;
    ajustes.horario_verano = !ajustes.horario_verano;
    ajustes_guardar();
    tiempo_zona_actualizar();
    actualizar_verano();
}

static void al_ubicacion(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_UBICACION);
}

static void al_atras(lv_event_t *e)\n{\n    (void)e;\n    nav_atras();\n}\n\nstatic void al_borrar(lv_event_t *e)
{
    (void)e;
    if (temporizador != NULL) {
        lv_timer_del(temporizador);
        temporizador = NULL;
    }
    estado_hora = NULL;
    estado_zona = NULL;
    boton_verano = NULL;
}

static lv_obj_t *crear_boton(lv_obj_t *padre, const char *texto, lv_event_cb_t accion, int y)
{
    lv_obj_t *b = lv_btn_create(padre);
    lv_obj_set_size(b, 276, 42);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x142638), 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_add_event_cb(b, accion, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(b);
    lv_label_set_text(label, texto);
    lv_obj_set_style_text_font(label, &radio_14, 0);
    lv_obj_center(label);
    return b;
}

lv_obj_t *pantalla_horas(void)
{
    pantalla = comun_pantalla();
    lv_obj_t *cabecera = comun_cabecera(pantalla, TR("Clock", "Часы"), false, NULL);
    lv_obj_t *atras = comun_boton_cabecera(cabecera, LV_SYMBOL_LEFT, al_atras);
    (void)atras;

    lv_obj_t *titulo = lv_label_create(pantalla);
    lv_label_set_text(titulo, TR("Local date and time", "Местные дата и время"));
    lv_obj_set_style_text_font(titulo, &radio_20, 0);
    lv_obj_set_style_text_color(titulo, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_align(titulo, LV_ALIGN_TOP_MID, 0, 44);

    estado_hora = lv_label_create(pantalla);
    lv_obj_set_style_text_font(estado_hora, &radio_20, 0);
    lv_obj_set_style_text_color(estado_hora, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_align(estado_hora, LV_ALIGN_TOP_MID, 0, 76);
    actualizar(NULL);
    temporizador = lv_timer_create(actualizar, 10000, NULL);

    estado_zona = lv_label_create(pantalla);
    lv_obj_set_width(estado_zona, 290);
    lv_obj_set_style_text_font(estado_zona, &radio_14, 0);
    lv_obj_set_style_text_color(estado_zona, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_align(estado_zona, LV_TEXT_ALIGN_CENTER, 0);
    char zona[80];
    if (ajustes.codigo_pais[0]) {
        snprintf(zona, sizeof(zona), TR("Timezone follows location: %s", "Часовой пояс по местоположению: %s"),
                 ajustes.codigo_pais);
    } else {
        snprintf(zona, sizeof(zona), "%s", TR("Timezone will be detected from Wi-Fi location",
                                               "Часовой пояс будет определён по местоположению Wi-Fi"));
    }
    lv_label_set_text(estado_zona, zona);
    lv_obj_align(estado_zona, LV_ALIGN_TOP_MID, 0, 108);

    boton_verano = crear_boton(pantalla, "", al_verano, 142);
    actualizar_verano();
    crear_boton(pantalla, TR("Choose timezone / city", "Выбрать часовой пояс / город"), al_ubicacion, 190);

    lv_obj_add_event_cb(pantalla, al_borrar, LV_EVENT_DELETE, NULL);
    return pantalla;
}
