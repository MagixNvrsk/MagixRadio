/**
 * Pantalla del mapamundi: tocas una región, se resalta y al soltar se entra.
 *
 *   +-----------------------------+  0
 *   | logo Radio Mundial    ★  🔀 |  cabecera (30 px): favoritos y aleatoria
 *   +-----------------------------+  30
 *   |        mapamundi            |  imagen (alto según el mapa)
 *   +-----------------------------+
 *   |  región tocada / sonando    |  pie
 *   +-----------------------------+  240
 */
#include "ui.h"
#include "nav.h"
#include "common.h"
#include "battery.h"
#include "map.h"
#include "settings.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define PERIODO_PIE 1000  /* ms entre actualizaciones del pie */

static Mapa mapa_mundo;
static lv_obj_t *img_mundo;
static lv_obj_t *etiqueta_pie;
static lv_timer_t *temporizador_pie;
static bool tocando;  /* mientras se toca el mapa, el pie muestra la región */
static char ultimo_pie[200];
static int pie_y;               /* fila donde empieza el hueco del pie */
static lv_coord_t pie_reserva;  /* reserva de batería ya aplicada al pie */
static bool pie_colocado;       /* false si faltan los mapas: el pie es un aviso */

static void poner_pie(const char *texto, uint32_t color)
{
    /* Solo si cambia, para no reiniciar el desplazamiento del texto */
    if (strcmp(ultimo_pie, texto) != 0) {
        strncpy(ultimo_pie, texto, sizeof(ultimo_pie) - 1);
        lv_label_set_text(etiqueta_pie, texto);
    }
    lv_obj_set_style_text_color(etiqueta_pie, lv_color_hex(color), 0);
}

/* Texto del pie cuando no se toca nada: lo que suena (y su canción), o una pista */
static void pie_por_defecto(void)
{
    EstadoAudio estado = audio_estado();
    if (nav.hay_sonando && (estado == AUDIO_SONANDO || estado == AUDIO_CONECTANDO)) {
        char titulo[120], texto[200];
        comun_texto_seguro(audio_titulo(), titulo, sizeof(titulo));
        /* con el DAC externo, «DAC ·» delante: el altavoz no suena */
        const char *dac = ajustes.salida_externa ? "DAC · " : "";
        if (titulo[0] != '\0') {
            snprintf(texto, sizeof(texto), LV_SYMBOL_AUDIO "  %s%s · %s", dac, nav.sonando.nombre, titulo);
        } else {
            snprintf(texto, sizeof(texto), LV_SYMBOL_AUDIO "  %s%s", dac, nav.sonando.nombre);
        }
        poner_pie(texto, COLOR_ACENTO);
    } else {
        if (estado == AUDIO_ERROR) {
            audio_parar(); /* la emisora se cortó mientras navegábamos */
        }
        nav.hay_sonando = false;
        if (hal_red_estado() == RED_CONECTANDO) {
            /* sin icono: ya está el rojo de la esquina (bateria.cpp) */
            poner_pie(TR("Connecting to Wi-Fi...", "Подключение к Wi-Fi..."), COLOR_SECUNDARIO);
        } else {
            poner_pie(TR("Tap a region", "Выберите регион"), COLOR_SECUNDARIO);
        }
    }
}

/* Vuelve a medir y colocar el pie según los iconos de batería y WiFi. El nivel
 * puede cambiar con la pantalla ya construida (de llena a media, o al
 * revés) y el texto tiene que arrancar a la derecha del icono, no pasar
 * por debajo. Si la reserva no cambió no se toca nada: reasignar el
 * tamaño relanzaría el desplazamiento del texto */
static void recolocar_pie(void)
{
    if (!pie_colocado) {
        return;
    }
    lv_coord_t reserva = bateria_reserva_ancho();
    if (reserva == pie_reserva) {
        return;
    }
    pie_reserva = reserva;
    lv_obj_set_size(etiqueta_pie, PANTALLA_ANCHO - 16 - reserva, LV_SIZE_CONTENT);
    lv_obj_align(etiqueta_pie, LV_ALIGN_TOP_MID, reserva / 2,
                 pie_y + (PANTALLA_ALTO - pie_y - 24) / 2);
}

static void al_refrescar_pie(lv_timer_t *t)
{
    (void)t;
    recolocar_pie();  /* por si el icono de batería acaba de aparecer o desaparecer */
    if (!tocando) {
        pie_por_defecto();
    }
}

/* Región que hay bajo el dedo, según la rejilla de zonas */
static const Region *region_bajo_dedo(void)
{
    lv_indev_t *entrada = lv_indev_get_act();
    if (entrada == NULL) {
        return NULL;
    }
    lv_point_t punto;
    lv_indev_get_point(entrada, &punto);

    lv_area_t zona;
    lv_obj_get_coords(img_mundo, &zona);
    uint8_t color = mapa_indice_en(&mapa_mundo, punto.x - zona.x1, punto.y - zona.y1);
    return datos_region_por_indice(&nav.indice, color);
}

static void al_tocar_mapa(lv_event_t *e)
{
    lv_event_code_t codigo = lv_event_get_code(e);

    if (codigo == LV_EVENT_PRESSED || codigo == LV_EVENT_PRESSING) {
        const Region *region = region_bajo_dedo();
        mapa_resaltar(&mapa_mundo, region ? region->indice : 0, img_mundo);
        tocando = (region != NULL);
        if (region != NULL) {
            poner_pie(region->nombre, COLOR_TEXTO);
        } else {
            pie_por_defecto();
        }
    } else if (codigo == LV_EVENT_RELEASED) {
        const Region *region = region_bajo_dedo();
        tocando = false;
        if (region != NULL) {
            nav.region = *region;
            nav_ir(PANT_REGION);
        } else {
            mapa_resaltar(&mapa_mundo, 0, img_mundo);
            pie_por_defecto();
        }
    } else if (codigo == LV_EVENT_PRESS_LOST) {
        tocando = false;
        mapa_resaltar(&mapa_mundo, 0, img_mundo);
        pie_por_defecto();
    }
}

/* Tocar el pie mientras suena algo lleva a «Reproduciendo». La última
 * emisora guardada en los ajustes es la que suena, con su país. */
static void al_tocar_pie(lv_event_t *e)
{
    (void)e;
    if (!nav.hay_sonando) {
        return;
    }
    if (ajustes.hay_ultima) {
        nav.emisora = ajustes.ultima.emisora;
        memset(&nav.pais, 0, sizeof(nav.pais));
        strncpy(nav.pais.codigo, ajustes.ultima.pais, sizeof(nav.pais.codigo) - 1);
        strncpy(nav.pais.nombre, ajustes.ultima.nombre_pais, sizeof(nav.pais.nombre) - 1);
        nav.aleatoria = false;
        nav_ir(PANT_SONANDO);
    } else {
        /* última no recordada: abrir lo que suena ahora mismo */
        nav.emisora = nav.sonando;
        nav.aleatoria = false;
        nav_ir(PANT_SONANDO);
    }
}

static void al_pulsar_favoritos(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_FAVORITOS);
}

/* Короткий тап по шапке — главное меню (долгое — настройки) */
static void al_menu(lv_event_t *e)
{
    (void)e;
    nav_ir(PANT_MENU);
}

static void al_mantener_cabecera(lv_event_t *e)
{
    (void)e;
    ui_ajustes_abrir();
}

static void al_pulsar_buscar(lv_event_t *e)
{
    (void)e;
    buscar_desde_cero();
    nav_ir(PANT_BUSCAR);
}

static void al_pulsar_aleatoria(lv_event_t *e)
{
    (void)e;
    if (datos_emisora_aleatoria(&nav.emisora, &nav.pais)) {
        nav.aleatoria = true;
        nav_ir(PANT_SONANDO);
    }
}

static void al_borrar(lv_event_t *e)
{
    (void)e;
    lv_timer_del(temporizador_pie);
    temporizador_pie = NULL;
    pie_colocado = false;
    /* Solo si sigue siendo el nuestro: «Reproduciendo» puede haber puesto
     * ya el suyo (se construye antes de que este mapa se borre) */
    bateria_al_cambiar_quitar(recolocar_pie);
    mapa_liberar(&mapa_mundo);
}

lv_obj_t *pantalla_mundo(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    lv_obj_add_event_cb(pantalla, al_borrar, LV_EVENT_DELETE, NULL);
    lv_obj_t *cabecera = comun_cabecera(pantalla, TR("Radio", "Радио"), false, NULL);
    /* Acciones del mapa flotan justo debajo de la cabecera, sin tapar
     * la fecha, la hora ni el botón de apagar pantalla. */

    /* El pie se crea antes que el mapa por si falta el mapa */
    etiqueta_pie = lv_label_create(pantalla);
    pie_colocado = false;
    ultimo_pie[0] = '\0';
    tocando = false;
    temporizador_pie = lv_timer_create(al_refrescar_pie, PERIODO_PIE, NULL);

    if (!mapa_cargar(&mapa_mundo, nav.indice.imagen, nav.indice.zonas)) {
        lv_label_set_text(etiqueta_pie, "Maps missing in data/\nRun tools/build_maps.py");
        lv_obj_center(etiqueta_pie);
        return pantalla;
    }

    img_mundo = lv_img_create(pantalla);
    lv_img_set_src(img_mundo, &mapa_mundo.imagen);
    lv_obj_set_pos(img_mundo, 0, ALTO_CABECERA);
    lv_obj_add_flag(img_mundo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(img_mundo, al_tocar_mapa, LV_EVENT_ALL, NULL);

    const char *simbolos[] = {SIMBOLO_ALEATORIO, SIMBOLO_ESTRELLA, SIMBOLO_BUSCAR};
    lv_event_cb_t acciones[] = {al_pulsar_aleatoria, al_pulsar_favoritos, al_pulsar_buscar};
    const lv_coord_t xs[] = {188, 232, 276};
    for (int i = 0; i < 3; ++i) {
        lv_obj_t *b = lv_btn_create(pantalla);
        lv_obj_set_size(b, 36, 26);
        lv_obj_set_pos(b, xs[i], ALTO_CABECERA + 2);
        lv_obj_set_style_radius(b, 7, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_CABECERA), 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(COLOR_ACENTO), 0);
        lv_obj_set_style_border_opa(b, LV_OPA_50, 0);
        lv_obj_add_event_cb(b, acciones[i], LV_EVENT_CLICKED, NULL);
        lv_obj_t *ic = lv_label_create(b);
        lv_label_set_text(ic, simbolos[i]);
        lv_obj_set_style_text_font(ic, &radio_14, 0);
        lv_obj_center(ic);
    }

    /* Pie: ocupa todo el hueco bajo el mapa para que sea fácil de tocar.
     * Siempre en el mismo sitio; solo arranca a la derecha del icono de
     * batería (si lo hay) para que el texto no pase por encima */
    pie_y = ALTO_CABECERA + mapa_mundo.imagen.header.h;
    lv_label_set_long_mode(etiqueta_pie, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_font(etiqueta_pie, &radio_20, 0);
    lv_obj_set_style_text_align(etiqueta_pie, LV_TEXT_ALIGN_CENTER, 0);
    pie_colocado = true;
    pie_reserva = -1;  /* fuerza la primera colocación, aunque no cambie */
    recolocar_pie();
    /* y en cuanto aparezca o desaparezca un icono de la esquina, al momento:
     * esperando al refresco del pie, el icono pisaba el texto un instante */
    bateria_al_cambiar(recolocar_pie);
    lv_obj_add_flag(etiqueta_pie, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(etiqueta_pie, 16);
    lv_obj_add_event_cb(etiqueta_pie, al_tocar_pie, LV_EVENT_CLICKED, NULL);
    pie_por_defecto();

    return pantalla;
}

void ui_inicio(void)
{
    /* Tema oscuro de LVGL con nuestros colores y fuente */
    lv_disp_t *disp = lv_disp_get_default();
    lv_theme_t *tema = lv_theme_default_init(disp, lv_color_hex(0x2F6FA8), lv_color_hex(COLOR_ACENTO),
                                             true, &radio_14);
    lv_disp_set_theme(disp, tema);

    printf("[boot] UI: loading settings\n");
    ajustes_cargar();
    printf("[boot] UI: settings loaded\n");
    /* Iconos de batería y WiFi, encima de cualquier pantalla. DESPUÉS de
     * cargar los ajustes: la batería puede guardarlos (bateria_vista) y,
     * antes de cargarlos, se guardarían vacíos y se perdería todo */
    printf("[boot] UI: battery init start\n");
    bateria_iniciar();
    printf("[boot] UI: battery init complete\n");
    audio_salida(ajustes.salida_externa);
    audio_volumen(ajustes.volumen);

    printf("[boot] UI: region index load start\n");
    if (!datos_cargar_indice(&nav.indice)) {
        lv_obj_t *error = lv_label_create(lv_scr_act());
        lv_label_set_text(error, "data/regiones.json not found\nRun tools/build_maps.py");
        lv_obj_center(error);
        return;
    }
    printf("Índice cargado: %d regiones\n", nav.indice.num_regiones);
    reposo_iniciar();
    red_ui_iniciar();
    ui_arranque();
}
