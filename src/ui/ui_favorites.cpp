/**
 * Listas de emisoras favoritas (se añaden y quitan con la estrella de
 * «Reproduciendo») y recientes (se abren con el botón de la cabecera de
 * Favoritos). A la derecha, el código del país de cada una.
 */
#include "nav.h"
#include "common.h"
#include "settings.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <string.h>

static void poner(const EmisoraGuardada *f)
{
    nav.emisora = f->emisora;
    memset(&nav.pais, 0, sizeof(nav.pais));
    strncpy(nav.pais.codigo, f->pais, sizeof(nav.pais.codigo) - 1);
    strncpy(nav.pais.nombre, f->nombre_pais, sizeof(nav.pais.nombre) - 1);
    nav.aleatoria = false;
    nav_ir(PANT_SONANDO);
}

static void al_elegir(uint16_t fila)
{
    poner(&ajustes.favoritos[fila]);
}

static void al_elegir_reciente(uint16_t fila)
{
    poner(&ajustes.recientes[fila]);
}

static void al_abrir_recientes(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_RECIENTES);
}

static void agregar_boton_recientes(lv_obj_t *pantalla)
{
    lv_obj_t *b = lv_btn_create(pantalla);
    lv_obj_set_size(b, 36, 26);
    lv_obj_set_pos(b, PANTALLA_ANCHO - 44, ALTO_CABECERA + 2);
    lv_obj_set_style_radius(b, 7, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_CABECERA), 0);
    lv_obj_add_event_cb(b, al_abrir_recientes, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(b), LV_SYMBOL_LOOP);
}

lv_obj_t *pantalla_recientes(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    comun_cabecera(pantalla, TR("Recent", "Недавние"), true, NULL);

    if (ajustes.num_recientes == 0) {
        lv_obj_t *aviso = lv_label_create(pantalla);
        lv_label_set_text(aviso, TR("Nothing here yet.\n\nThe stations you play\nwill appear here.",
                                     "Здесь пока пусто.\n\nВключённые станции\nпоявятся здесь."));
        lv_obj_set_style_text_font(aviso, &radio_20, 0);
        lv_obj_set_style_text_color(aviso, lv_color_hex(COLOR_SECUNDARIO), 0);
        lv_obj_set_style_text_align(aviso, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(aviso, LV_ALIGN_CENTER, 0, ALTO_CABECERA / 2);
        return pantalla;
    }

    lv_obj_t *lista = comun_lista(pantalla, al_elegir_reciente);
    for (uint8_t i = 0; i < ajustes.num_recientes; i++) {
        const EmisoraGuardada *f = &ajustes.recientes[i];
        bool suena = nav.hay_sonando && strcmp(nav.sonando.url, f->emisora.url) == 0;
        comun_lista_agregar(lista, suena ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_AUDIO, f->emisora.nombre, f->pais, false);
    }
    lv_obj_t *recentes = lv_btn_create(pantalla);
    lv_obj_set_size(recentes, 36, 26);
    lv_obj_set_pos(recentes, PANTALLA_ANCHO - 44, ALTO_CABECERA + 2);
    lv_obj_add_event_cb(recentes, al_abrir_recientes, LV_EVENT_CLICKED, NULL);
    return pantalla;
}

lv_obj_t *pantalla_favoritos(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    comun_cabecera(pantalla, TR("Favorites", "Избранное"), true, NULL);

    if (ajustes.num_favoritos == 0) {
        lv_obj_t *aviso = lv_label_create(pantalla);
        lv_label_set_text(aviso, TR("No favorites yet.\n\nTap " SIMBOLO_ESTRELLA " while a station\nis playing to save it.",
                                     "Избранных пока нет.\n\nНажмите " SIMBOLO_ESTRELLA ", когда играет\nстанция, чтобы её добавить."));
        lv_obj_set_style_text_font(aviso, &radio_20, 0);
        lv_obj_set_style_text_color(aviso, lv_color_hex(COLOR_SECUNDARIO), 0);
        lv_obj_set_style_text_align(aviso, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(aviso, LV_ALIGN_CENTER, 0, ALTO_CABECERA / 2);
        agregar_boton_recientes(pantalla);
        return pantalla;
    }

    lv_obj_t *lista = comun_lista(pantalla, al_elegir);
    lv_obj_set_pos(lista, 0, ALTO_CABECERA + 28);
    lv_obj_set_height(lista, PANTALLA_ALTO - ALTO_CABECERA - 28 - bateria_reserva());
    for (uint8_t i = 0; i < ajustes.num_favoritos; i++) {
        const EmisoraGuardada *f = &ajustes.favoritos[i];
        bool suena = nav.hay_sonando && strcmp(nav.sonando.url, f->emisora.url) == 0;
        comun_lista_agregar(lista, suena ? LV_SYMBOL_VOLUME_MAX : SIMBOLO_ESTRELLA, f->emisora.nombre, f->pais, false);
    }
    agregar_boton_recientes(pantalla);
    return pantalla;
}
