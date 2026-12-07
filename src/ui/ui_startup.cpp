/**
 * Startup screen: creator logo, project name, signature and version.
 * Displayed for TIEMPO_ARRANQUE ms or until the screen is touched.
 */
#include "ui.h"
#include "nav.h"
#include "common.h"
#include "hal.h"
#include "image.h"
#include "brand.h"
#include "settings.h"
#include "battery.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define TIEMPO_ARRANQUE 3000  /* ms */
#define TIEMPO_FUNDIDO  600   /* ms de la aparición del logo */

static Imagen logo;
static lv_timer_t *temporizador;

/* Always boot to Home. Restore audio in the background only; never
 * restore the last player screen. Video and slideshow are intentionally not
 * resumed after a reboot. */
static void empezar(void)
{
    nav_ir(PANT_MENU);

    /* Never enter a reboot loop by restoring audio after a panic/watchdog. */
    Reinicios reinicio = {};
    hal_reinicios(&reinicio);
    if (!strcmp(reinicio.motivo, "panic") ||
        !strcmp(reinicio.motivo, "int wdt") ||
        !strcmp(reinicio.motivo, "task wdt") ||
        !strcmp(reinicio.motivo, "wdt")) {
        printf("[boot] unexpected reset detected; skipping playback resume\\n");
        ajustes_recordar_parada();
        return;
    }

    if (!ajustes.reanudar || !ajustes.sonaba) {
        printf("[boot] playback resume disabled/stopped; opening Home\n");
        return;
    }

    if (ajustes.modo_ultimo == 1 && ajustes.hay_ultima) {
        nav.emisora = ajustes.ultima.emisora;
        memset(&nav.pais, 0, sizeof(nav.pais));
        strncpy(nav.pais.codigo, ajustes.ultima.pais, sizeof(nav.pais.codigo) - 1);
        strncpy(nav.pais.nombre, ajustes.ultima.nombre_pais, sizeof(nav.pais.nombre) - 1);
        nav.aleatoria = false;

        printf("[boot] restoring radio in background: %s\n", nav.emisora.nombre);
        nav_reproducir();
        return;
    }

    if (ajustes.modo_ultimo == 2 && ajustes.ultimo_mp3[0] != '\0') {
        printf("[boot] restoring MP3 in background: %s\n", ajustes.ultimo_mp3);
        if (ui_archivos_reanudar(ajustes.ultimo_mp3)) return;
        printf("[boot] saved MP3 is unavailable; keeping Home silent\n");
        ajustes_recordar_parada();
        return;
    }

    printf("[boot] no valid saved audio; keeping Home\n");
    ajustes_recordar_parada();
}

/* ---------- First boot: language selection ---------- */

static void al_elegir_idioma(lv_event_t *e)
{
    bool ruso = (bool)(uintptr_t)lv_event_get_user_data(e);
    ajustes_poner_idioma(ruso);
    datos_cargar_indice(&nav.indice);  /* nombres de regiones en el idioma elegido */
    empezar();
}

static lv_obj_t *boton_idioma(lv_obj_t *pantalla, const char *texto, bool ruso, int y)
{
    lv_obj_t *boton = lv_btn_create(pantalla);
    lv_obj_set_size(boton, 220, 56);
    lv_obj_align(boton, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_radius(boton, 12, 0);
    lv_obj_set_style_bg_color(boton, lv_color_hex(COLOR_CABECERA), 0);
    lv_obj_set_style_border_color(boton, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_border_width(boton, 2, 0);
    lv_obj_add_event_cb(boton, al_elegir_idioma, LV_EVENT_CLICKED, (void *)(uintptr_t)ruso);
    lv_obj_t *etiqueta = lv_label_create(boton);
    lv_label_set_text(etiqueta, texto);
    lv_obj_set_style_text_font(etiqueta, &radio_28, 0);
    lv_obj_center(etiqueta);
    return boton;
}

/* Two large language buttons, with English first. */
static void elegir_idioma(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    lv_obj_t *titulo = lv_label_create(pantalla);
    lv_label_set_text(titulo, "Choose your language\nВыберите язык");
    lv_obj_set_style_text_font(titulo, &radio_20, 0);
    lv_obj_set_style_text_color(titulo, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_text_align(titulo, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(titulo, LV_ALIGN_TOP_MID, 0, 18);
    boton_idioma(pantalla, "English", false, 86);
    boton_idioma(pantalla, "Русский", true, 156);
    lv_scr_load_anim(pantalla, LV_SCR_LOAD_ANIM_FADE_ON, 300, 0, true);
}

static void seguir(void)
{
    if (temporizador != NULL) {
        lv_timer_del(temporizador);
        temporizador = NULL;
        bateria_mostrar(true);  /* Los indicadores aparecen tras la pantalla de arranque. */
        if (ajustes.idioma_elegido) {
            empezar();
        } else {
            elegir_idioma();
        }
    }
}

static void al_acabar_tiempo(lv_timer_t *t)
{
    (void)t;
    seguir();
}

static void al_tocar(lv_event_t *e)
{
    (void)e;
    seguir();
}

static void al_borrar(lv_event_t *e)
{
    (void)e;
    imagen_liberar(&logo);
}

void ui_arranque(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    lv_obj_add_event_cb(pantalla, al_borrar, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(pantalla, al_tocar, LV_EVENT_CLICKED, NULL);

    int y = 22;
    if (imagen_cargar(&logo, "logo.bin")) {
        lv_obj_t *img = lv_img_create(pantalla);
        lv_img_set_src(img, &logo.dsc);
        lv_obj_align(img, LV_ALIGN_TOP_MID, 0, y);
        lv_obj_fade_in(img, TIEMPO_FUNDIDO, 0);
        y += logo.dsc.header.h + 12;
    } else {
        y += 50;
    }

    lv_obj_t *nombre = lv_label_create(pantalla);
    lv_label_set_text(nombre, BRAND_NAME);
    lv_obj_set_style_text_font(nombre, &radio_28, 0);
    lv_obj_set_style_text_color(nombre, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_align(nombre, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_fade_in(nombre, TIEMPO_FUNDIDO, TIEMPO_FUNDIDO / 2);

    lv_obj_t *firma = lv_label_create(pantalla);
    lv_label_set_text(firma, TR("by " BRAND_AUTHOR, "от " BRAND_AUTHOR));
    lv_obj_set_style_text_font(firma, &radio_20, 0);
    lv_obj_set_style_text_color(firma, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_align(firma, LV_ALIGN_TOP_MID, 0, y + 38);
    lv_obj_fade_in(firma, TIEMPO_FUNDIDO, TIEMPO_FUNDIDO);

    /* Russian fork attribution appears below the original author's credit. */
    lv_obj_t *fork = lv_label_create(pantalla);
    lv_label_set_text(fork, BRAND_FORK);
    lv_obj_set_style_text_font(fork, &radio_14, 0);
    lv_obj_set_style_text_color(fork, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_align(fork, LV_ALIGN_TOP_MID, 0, y + 64);
    lv_obj_fade_in(fork, TIEMPO_FUNDIDO, TIEMPO_FUNDIDO);

    lv_obj_t *version = lv_label_create(pantalla);
    lv_label_set_text(version, BRAND_VERSION);
    lv_obj_set_style_text_color(version, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_align(version, LV_ALIGN_BOTTOM_RIGHT, -8, -6);

    lv_scr_load(pantalla);
    temporizador = lv_timer_create(al_acabar_tiempo, TIEMPO_ARRANQUE, NULL);
}
