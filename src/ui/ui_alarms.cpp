/**
 * Alarmas: lista, editor de una alarma y aviso a pantalla completa cuando
 * suena. La lista se abre desde el menú de ajustes.
 */
#include "nav.h"
#include "common.h"
#include "battery.h"
#include "ui.h"
#include "settings.h"
#include "alarms.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define ALTO_RODILLO 96

/* Días en pantalla, de lunes a domingo: su bit en Alarma.dias */
static const uint8_t ORDEN_DIAS[7] = {1, 2, 3, 4, 5, 6, 0};

static int editando;          /* posición en ajustes.alarmas */
static lv_obj_t *capa_aviso;  /* aviso de alarma sonando */

/* ---------- Lista ---------- */

static void al_elegir(uint16_t fila)
{
    if (fila >= ajustes.num_alarmas) {  /* «Nueva alarma» */
        Alarma *a = &ajustes.alarmas[ajustes.num_alarmas++];
        a->hora = 7;
        a->minuto = 30;
        a->dias = 0x3E;  /* lunes a viernes */
        a->activa = true;
        a->volumen = 85;
        a->con_emisora = false;
        a->amanecer = false;
    }
    editando = fila;
    nav_ir(PANT_ALARMA);
}

lv_obj_t *pantalla_alarmas(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    comun_cabecera(pantalla, TR("Alarms", "Будильники"), true, NULL);
    lv_obj_t *lista = comun_lista(pantalla, al_elegir);
    for (uint8_t i = 0; i < ajustes.num_alarmas; i++) {
        const Alarma *a = &ajustes.alarmas[i];
        char texto[40];
        snprintf(texto, sizeof(texto), "%02d:%02d   %s", a->hora, a->minuto, alarmas_texto_dias(a->dias));
        comun_lista_agregar(lista, LV_SYMBOL_BELL, texto, NULL, false);
        if (!a->activa) {
            comun_lista_gris(lista);
        }
    }
    if (ajustes.num_alarmas < MAX_ALARMAS) {
        comun_lista_agregar(lista, LV_SYMBOL_PLUS, TR("New alarm", "Новый будильник"), NULL, false);
    }
    return pantalla;
}

/* ---------- Editor ---------- */

static void al_cambiar_hora(lv_event_t *e)
{
    lv_obj_t *rodillo = lv_event_get_target(e);
    uint8_t *campo = (uint8_t *)lv_event_get_user_data(e);
    *campo = (uint8_t)lv_roller_get_selected(rodillo);
}

static void al_cambiar_dia(lv_event_t *e)
{
    lv_obj_t *boton = lv_event_get_target(e);
    uint8_t bit = 1 << (uintptr_t)lv_event_get_user_data(e);
    Alarma *a = &ajustes.alarmas[editando];
    if (lv_obj_has_state(boton, LV_STATE_CHECKED)) {
        a->dias |= bit;
    } else {
        a->dias &= (uint8_t)~bit;
    }
}

static void al_cambiar_activa(lv_event_t *e)
{
    ajustes.alarmas[editando].activa = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
}

static void al_borrar_alarma(lv_event_t *e)
{
    /* un segundo toque durante la animación borraría otra alarma */
    lv_obj_add_state(lv_event_get_target(e), LV_STATE_DISABLED);
    for (int i = editando; i + 1 < ajustes.num_alarmas; i++) {
        ajustes.alarmas[i] = ajustes.alarmas[i + 1];
    }
    ajustes.num_alarmas--;
    nav_atras();
}

/* Se guarda una sola vez, al salir, para no gastar la memoria en cada toque */
static void al_salir(lv_event_t *e)
{
    (void)e;
    ajustes_guardar();
}

static void al_abrir_sonido(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_ALARMA_SONIDO);
}

static lv_obj_t *rodillo(lv_obj_t *padre, int cuantos, int actual, int x, uint8_t *campo)
{
    static char opciones[60 * 3 + 1];
    char *p = opciones;
    for (int i = 0; i < cuantos; i++) {
        p += sprintf(p, "%02d\n", i);
    }
    p[-1] = '\0';
    lv_obj_t *r = lv_roller_create(padre);
    lv_roller_set_options(r, opciones, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, 84);
    lv_obj_set_style_text_font(r, &radio_28, LV_PART_SELECTED);
    lv_obj_set_style_text_font(r, &radio_20, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(COLOR_LINEA), LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_hex(COLOR_ACENTO), LV_PART_SELECTED);
    lv_roller_set_selected(r, actual, LV_ANIM_OFF);
    lv_obj_align(r, LV_ALIGN_TOP_MID, x, ALTO_CABECERA + 4);
    lv_obj_add_event_cb(r, al_cambiar_hora, LV_EVENT_VALUE_CHANGED, campo);
    return r;
}

lv_obj_t *pantalla_alarma(void)
{
    Alarma *a = &ajustes.alarmas[editando];
    lv_obj_t *pantalla = comun_pantalla();
    comun_cabecera(pantalla, TR("Alarm", "Будильник"), true, NULL);
    lv_obj_add_event_cb(pantalla, al_salir, LV_EVENT_DELETE, NULL);

    lv_obj_t *rodillo_hora = rodillo(pantalla, 24, a->hora, -52, &a->hora);
    rodillo(pantalla, 60, a->minuto, 52, &a->minuto);
    lv_obj_t *dos_puntos = lv_label_create(pantalla);
    lv_label_set_text(dos_puntos, ":");
    lv_obj_set_style_text_font(dos_puntos, &radio_28, 0);
    lv_obj_set_style_text_color(dos_puntos, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_align(dos_puntos, LV_ALIGN_TOP_MID, 0, ALTO_CABECERA + 4 + ALTO_RODILLO / 2 - 16);

    /* Días, de lunes a domingo; ninguno marcado = suena una vez */
    const char *letras = TR("MTWTFSS", "ПВСЧПС");
    const char *lp = letras;
    for (int i = 0; i < 7; i++) {
        const char *l = lp;
        /* символ может занимать два байта (кириллица): шагаем по нему целиком */
        if ((unsigned char)*l & 0x80) {
            lp += 2;
        } else {
            lp += 1;
        }
        lv_obj_t *b = lv_btn_create(pantalla);
        lv_obj_set_size(b, 40, 36);
        lv_obj_set_pos(b, 11 + i * 43, 142);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CHECKABLE);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_LINEA), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_ACENTO), LV_STATE_CHECKED);
        lv_obj_set_style_text_color(b, lv_color_hex(COLOR_TEXTO), 0);
        lv_obj_set_style_text_color(b, lv_color_hex(COLOR_FONDO), LV_STATE_CHECKED);
        if (a->dias & (1 << ORDEN_DIAS[i])) {
            lv_obj_add_state(b, LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(b, al_cambiar_dia, LV_EVENT_VALUE_CHANGED, (void *)(uintptr_t)ORDEN_DIAS[i]);
        char letra[3];
        letra[0] = *l;
        if ((unsigned char)*l & 0x80) {
            letra[1] = *(l + 1);
            letra[2] = '\0';
        } else {
            letra[1] = '\0';
        }
        lv_obj_t *e = lv_label_create(b);
        lv_label_set_text(e, letra);
        lv_obj_set_style_text_font(e, &radio_20, 0);
        lv_obj_center(e);
    }

    lv_obj_t *interruptor = lv_switch_create(pantalla);
    lv_obj_set_size(interruptor, 56, 30);
    /* A la izquierda de la hora (antes estaba abajo a la izquierda, donde
     * ahora va el icono de batería, si hay batería) */
    lv_obj_align_to(interruptor, rodillo_hora, LV_ALIGN_OUT_LEFT_MID, -12, 0);
    lv_obj_set_style_bg_color(interruptor, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_set_style_bg_color(interruptor, lv_color_hex(COLOR_ACENTO), (unsigned)LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (a->activa) {
        lv_obj_add_state(interruptor, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(interruptor, al_cambiar_activa, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_set_ext_click_area(interruptor, 8);

    lv_obj_t *sonido = lv_btn_create(pantalla);
    lv_obj_set_size(sonido, 116, 40);
    lv_obj_set_pos(sonido, 78, 192);
    lv_obj_set_style_radius(sonido, 10, 0);
    lv_obj_set_style_shadow_width(sonido, 0, 0);
    lv_obj_set_style_bg_color(sonido, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_add_event_cb(sonido, al_abrir_sonido, LV_EVENT_CLICKED, NULL);
    lv_obj_t *texto_sonido = lv_label_create(sonido);
    lv_label_set_text(texto_sonido, TR(LV_SYMBOL_AUDIO " Sound", LV_SYMBOL_AUDIO " Звук"));
    lv_obj_set_style_text_font(texto_sonido, &radio_20, 0);
    lv_obj_set_style_text_color(texto_sonido, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_center(texto_sonido);

    lv_obj_t *borrar = lv_btn_create(pantalla);
    lv_obj_set_size(borrar, 112, 40);
    lv_obj_set_pos(borrar, 200, 192);
    lv_obj_set_style_radius(borrar, 10, 0);
    lv_obj_set_style_shadow_width(borrar, 0, 0);
    lv_obj_set_style_bg_color(borrar, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_add_event_cb(borrar, al_borrar_alarma, LV_EVENT_CLICKED, NULL);
    lv_obj_t *texto_borrar = lv_label_create(borrar);
    lv_label_set_text(texto_borrar, TR(LV_SYMBOL_TRASH " Delete", LV_SYMBOL_TRASH " Удалить"));
    lv_obj_set_style_text_font(texto_borrar, &radio_20, 0);
    lv_obj_set_style_text_color(texto_borrar, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_center(texto_borrar);
    return pantalla;
}

/* ---------- Sonido de una alarma ---------- */

static lv_obj_t *texto_volumen;

static void poner_texto_volumen(int v)
{
    lv_label_set_text_fmt(texto_volumen, TR(LV_SYMBOL_VOLUME_MAX "  Volume %d %%", LV_SYMBOL_VOLUME_MAX "  Громкость %d %%"), v);
}

static void al_cambiar_volumen(lv_event_t *e)
{
    int v = lv_slider_get_value(lv_event_get_target(e));
    ajustes.alarmas[editando].volumen = (uint8_t)v;
    poner_texto_volumen(v);
}

static void al_cambiar_amanecer(lv_event_t *e)
{
    ajustes.alarmas[editando].amanecer = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
}

/* true si la alarma tiene una emisora que ya no está entre las favoritas: la
 * lista la enseña en una fila propia, para que se vea cuál va a sonar */
static bool emisora_suelta(const Alarma *a)
{
    return a->con_emisora && !ajustes_es_favorito(a->emisora.emisora.url);
}

/* Fila 0: la última emisora; después, la emisora suelta si la hay, y las
 * favoritas */
static void al_elegir_sonido(uint16_t fila)
{
    Alarma *a = &ajustes.alarmas[editando];
    int primera = emisora_suelta(a) ? 2 : 1;
    if (fila == 0) {
        a->con_emisora = false;
    } else if (fila >= primera) {
        a->con_emisora = true;
        a->emisora = ajustes.favoritos[fila - primera];
    }
    nav_atras();
}

lv_obj_t *pantalla_alarma_sonido(void)
{
    const Alarma *a = &ajustes.alarmas[editando];
    lv_obj_t *pantalla = comun_pantalla();
    comun_cabecera(pantalla, TR("Alarm sound", "Звук будильника"), true, NULL);
    lv_obj_add_event_cb(pantalla, al_salir, LV_EVENT_DELETE, NULL);

    texto_volumen = lv_label_create(pantalla);
    lv_obj_set_style_text_color(texto_volumen, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_pos(texto_volumen, 16, ALTO_CABECERA + 8);
    poner_texto_volumen(a->volumen);

    lv_obj_t *texto_amanecer = lv_label_create(pantalla);
    lv_label_set_text(texto_amanecer, TR("Sunrise", "Рассвет"));
    lv_obj_set_style_text_color(texto_amanecer, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_align(texto_amanecer, LV_ALIGN_TOP_RIGHT, -66, ALTO_CABECERA + 8);
    lv_obj_t *interruptor = lv_switch_create(pantalla);
    lv_obj_set_size(interruptor, 46, 24);
    lv_obj_align(interruptor, LV_ALIGN_TOP_RIGHT, -12, ALTO_CABECERA + 4);
    lv_obj_set_style_bg_color(interruptor, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_set_style_bg_color(interruptor, lv_color_hex(COLOR_ACENTO), (unsigned)LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (a->amanecer) {
        lv_obj_add_state(interruptor, LV_STATE_CHECKED);
    }
    lv_obj_add_event_cb(interruptor, al_cambiar_amanecer, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *barra = lv_slider_create(pantalla);
    lv_obj_set_size(barra, PANTALLA_ANCHO - 48, 12);
    lv_obj_set_pos(barra, 24, ALTO_CABECERA + 34);
    lv_slider_set_range(barra, 10, 100);
    lv_slider_set_value(barra, a->volumen, LV_ANIM_OFF);
    lv_obj_set_ext_click_area(barra, 10);
    lv_obj_add_event_cb(barra, al_cambiar_volumen, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *lista = comun_lista(pantalla, al_elegir_sonido);
    lv_obj_set_pos(lista, 0, ALTO_CABECERA + 58);
    lv_obj_set_size(lista, PANTALLA_ANCHO, PANTALLA_ALTO - ALTO_CABECERA - 58 - bateria_reserva());
    comun_lista_agregar(lista, a->con_emisora ? "  " : LV_SYMBOL_OK, TR("Last station", "Последняя станция"), NULL, false);
    if (emisora_suelta(a)) {
        comun_lista_agregar(lista, LV_SYMBOL_OK, a->emisora.emisora.nombre, a->emisora.pais, false);
    }
    for (uint8_t i = 0; i < ajustes.num_favoritos; i++) {
        const EmisoraGuardada *f = &ajustes.favoritos[i];
        bool es = a->con_emisora && strcmp(a->emisora.emisora.url, f->emisora.url) == 0;
        comun_lista_agregar(lista, es ? LV_SYMBOL_OK : "  ", f->emisora.nombre, f->pais, false);
    }
    if (ajustes.num_favoritos == 0 && !emisora_suelta(a)) {
        comun_lista_agregar(lista, SIMBOLO_ESTRELLA, TR("No favorites saved yet", "Избранных пока нет"), NULL, true);
    }
    return pantalla;
}

/* ---------- Aviso cuando suena ---------- */

void alarma_cerrar(void)
{
    if (capa_aviso != NULL) {
        lv_obj_del_async(capa_aviso);
        capa_aviso = NULL;
    }
}

static void al_apagar(lv_event_t *e)
{
    (void)e;
    alarmas_apagar();
    alarma_cerrar();
    lv_disp_trig_activity(NULL);
}

static void al_posponer(lv_event_t *e)
{
    (void)e;
    alarmas_posponer();
    alarma_cerrar();
    lv_disp_trig_activity(NULL);
}

void alarma_mostrar(int hora, int minuto)
{
    if (capa_aviso != NULL) {
        return;
    }
    capa_aviso = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(capa_aviso);
    lv_obj_set_size(capa_aviso, PANTALLA_ANCHO, PANTALLA_ALTO);
    lv_obj_set_style_bg_color(capa_aviso, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(capa_aviso, LV_OPA_COVER, 0);
    lv_obj_add_flag(capa_aviso, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *titulo = lv_label_create(capa_aviso);
    lv_label_set_text(titulo, TR(LV_SYMBOL_BELL "  Alarm", LV_SYMBOL_BELL "  Будильник"));
    lv_obj_set_style_text_font(titulo, &radio_20, 0);
    lv_obj_set_style_text_color(titulo, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_align(titulo, LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t *reloj = lv_label_create(capa_aviso);
    lv_label_set_text_fmt(reloj, "%02d:%02d", hora, minuto);
    lv_obj_set_style_text_font(reloj, &radio_reloj_72, 0);
    lv_obj_set_style_text_color(reloj, lv_color_hex(0xFFE9C2), 0);
    lv_obj_align(reloj, LV_ALIGN_CENTER, 0, -24);

    lv_obj_t *posponer = lv_btn_create(capa_aviso);
    lv_obj_set_size(posponer, 132, 64);
    lv_obj_align(posponer, LV_ALIGN_BOTTOM_LEFT, 12, -14);
    lv_obj_set_style_radius(posponer, 14, 0);
    lv_obj_set_style_shadow_width(posponer, 0, 0);
    lv_obj_set_style_bg_color(posponer, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_add_event_cb(posponer, al_posponer, LV_EVENT_CLICKED, NULL);
    lv_obj_t *texto_posponer = lv_label_create(posponer);
    lv_label_set_text(texto_posponer, TR("Snooze\n10 min", "Отложить\n10 мин"));
    lv_obj_set_style_text_font(texto_posponer, &radio_20, 0);
    lv_obj_set_style_text_color(texto_posponer, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_style_text_align(texto_posponer, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(texto_posponer);

    lv_obj_t *apagar = lv_btn_create(capa_aviso);
    lv_obj_set_size(apagar, 152, 64);
    lv_obj_align(apagar, LV_ALIGN_BOTTOM_RIGHT, -12, -14);
    lv_obj_set_style_radius(apagar, 14, 0);
    lv_obj_set_style_shadow_width(apagar, 0, 0);
    lv_obj_set_style_bg_color(apagar, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_add_event_cb(apagar, al_apagar, LV_EVENT_CLICKED, NULL);
    lv_obj_t *texto = lv_label_create(apagar);
    lv_label_set_text(texto, TR("Turn off", "Выключить"));
    lv_obj_set_style_text_font(texto, &radio_28, 0);
    lv_obj_set_style_text_color(texto, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_center(texto);
}
