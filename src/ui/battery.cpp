/**
 * Indicadores de la esquina: batería y WiFi.
 *
 * Cada 5 segundos se miran los dos:
 *   - Batería: getBatteryLevel() (el ADC (Analog-to-Digital Converter) de la
 *     placa). Si hay batería y no está llena, se muestra su icono; sin
 *     batería o llena, no.
 *   - Interruptor de la batería: hal_bateria_conectada(). Si la radio ha
 *     tenido alguna vez batería (ajustes.bateria_vista) y ahora no la ve, el
 *     interruptor está apagado: batería gris con una ✕ (va solo con el USB, la
 *     batería ni se carga ni se usa). En una radio sin batería nunca sale.
 *   - WiFi: hal_red_senal(), la señal en dBm. Con buena señal no se muestra
 *     nada; débil, el icono en amarillo; sin conexión, en rojo. Así se ve si
 *     la radio pierde la WiFi por estar lejos del router.
 * Los iconos van en la esquina inferior izquierda: la batería pegada al
 * borde y la WiFi a su derecha (o pegada al borde si no hay batería). Sin
 * nada que avisar, las pantallas usan todo el alto.
 *
 * Los iconos viven en la capa superior de LVGL, por encima de cualquier
 * pantalla: sobreviven a los cambios de pantalla y no se borran nunca.
 * Sin LV_OBJ_FLAG_CLICKABLE los toques pasan al mapa o botón de debajo.
 * Las capas que tapan toda la pantalla (portal WiFi, menú de ajustes, aviso
 * de alarma) se crean después, así que los tapan mientras están abiertas y
 * al cerrarse vuelven a verse. La del reposo no: se dibuja encima pero la
 * sube consigo con bateria_al_frente(), para que en sus páginas se siga
 * viendo la batería en la misma esquina que en las demás pantallas.
 *
 * Las pantallas reservan esa esquina con bateria_reserva() (alto) y
 * bateria_reserva_ancho() (ancho) para no poner nada debajo de los iconos
 * (listas, teclado, pie del mapamundi...).
 */
#include "battery.h"
#include "common.h"
#include "hal.h"
#include "settings.h"
#include "nav.h"
#include "ui.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define PERIODO_MS   5000  /* ms entre lecturas */
#define MARGEN_X     8
#define MARGEN_Y     4

/* Lo que ocupan el icono de batería y su margen: lo que las pantallas
 * reservan (alto, y ancho si solo está la batería) */
#define ALTO_RESERVA 26

/* Señal WiFi (dBm): por debajo de SENAL_DEBIL se avisa; deja de avisarse al
 * subir de SENAL_BUENA. El hueco entre las dos evita que el icono parpadee
 * cuando la señal ronda el límite */
#define SENAL_DEBIL  -75
#define SENAL_BUENA  -70

typedef enum { WIFI_BIEN, WIFI_DEBIL, WIFI_SIN } NivelWifi;

static lv_obj_t *icono;       /* batería */
static lv_obj_t *icono_wifi;
static BatteryLevel nivel = BAT_LEVEL_EMPTY;  /* nivel actual, para no actualizar si no cambia */
static bool conectada = true;           /* hay batería (interruptor encendido) */
static bool indicadores_visibles = false;
static bool interruptor_apagado = false; /* se ve la batería con la ✕ */
static NivelWifi nivel_wifi = WIFI_SIN;
static lv_coord_t ancho_reserva = 0;
static void (*aviso_cambio)(void) = NULL;

static const char *simbolo(BatteryLevel n)
{
    switch (n) {
    case BAT_LEVEL_EMPTY: return LV_SYMBOL_BATTERY_EMPTY;
    case BAT_LEVEL_1:     return LV_SYMBOL_BATTERY_1;
    case BAT_LEVEL_2:     return LV_SYMBOL_BATTERY_2;
    case BAT_LEVEL_3:     return LV_SYMBOL_BATTERY_3;
    default:              return LV_SYMBOL_BATTERY_FULL;
    }
}

/* Texto del icono de batería: su nivel o, con el interruptor apagado,
 * la batería vacía con una ✕ */
static const char *texto_bateria(void)
{
    return interruptor_apagado ? LV_SYMBOL_BATTERY_EMPTY LV_SYMBOL_CLOSE : simbolo(nivel);
}

static lv_coord_t ancho_texto(const char *texto)
{
    return lv_txt_get_width(texto, strlen(texto), &radio_20, 0, LV_TEXT_FLAG_NONE);
}

/* Постоянные индикаторы в нижних углах. */
static void al_wifi(lv_event_t *e)
{
    (void)e;
    ui_ajustes_cerrar();
    if (!nav_actual_es(PANT_RED)) nav_ir(PANT_RED);
}

static void colocar(void)
{
    lv_obj_set_pos(icono_wifi, MARGEN_X, PANTALLA_ALTO - 24);
    lv_obj_set_pos(icono, PANTALLA_ANCHO - MARGEN_X - 24, PANTALLA_ALTO - 24);
    ancho_reserva = 0;
}

static bool mirar_bateria(void)
{
    conectada = hal_bateria_conectada();
    if (conectada && !ajustes.bateria_vista) {
        ajustes.bateria_vista = true;  /* desde ahora, avisar si se apaga el interruptor */
        ajustes_guardar();
    }
    bool apagado = !conectada && ajustes.bateria_vista;
    BatteryLevel nuevo = getBatteryLevel();
    if (nuevo == nivel && apagado == interruptor_apagado) {
        return false;
    }
    nivel = nuevo;
    interruptor_apagado = apagado;

    if (interruptor_apagado) {
        lv_obj_add_flag(icono, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(icono, texto_bateria());
        lv_obj_set_style_text_color(icono, lv_color_hex(COLOR_SECUNDARIO), 0);
        return true;
    }

    if (indicadores_visibles) lv_obj_clear_flag(icono, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(icono, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(icono, simbolo(nivel));
    /* vacía en rojo, un nivel en amarillo y dos o más en verde */
    uint32_t color = COLOR_VERDE;
    if (nivel == BAT_LEVEL_EMPTY) {
        color = COLOR_ERROR;
    } else if (nivel == BAT_LEVEL_1) {
        color = COLOR_ACENTO;
    }
    lv_obj_set_style_text_color(icono, lv_color_hex(color), 0);
    return true;
}

static bool mirar_wifi(void)
{
    int senal = hal_red_senal();
    NivelWifi nuevo;
    if (hal_red_estado() != RED_CONECTADA || senal == 0) {
        nuevo = WIFI_SIN;
    } else if (senal <= SENAL_DEBIL) {
        nuevo = WIFI_DEBIL;
    } else if (senal >= SENAL_BUENA) {
        nuevo = WIFI_BIEN;
    } else {
        /* entre los dos límites se queda como estaba (si volvía de no
         * tener conexión, débil) */
        nuevo = nivel_wifi == WIFI_SIN ? WIFI_DEBIL : nivel_wifi;
    }
    if (nuevo == nivel_wifi) {
        return false;
    }
    nivel_wifi = nuevo;
    printf("[wifi] %d dBm: %s\n", senal,
           nuevo == WIFI_BIEN ? "buena" : (nuevo == WIFI_DEBIL ? "débil" : "sin conexión"));

    if (indicadores_visibles) lv_obj_clear_flag(icono_wifi, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(icono_wifi, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(icono_wifi, lv_color_hex(nuevo == WIFI_BIEN ? COLOR_VERDE : (nuevo == WIFI_DEBIL ? 0xF2B84B : COLOR_ERROR)), 0);
    return true;
}

static void mirar(lv_timer_t *t)
{
    (void)t;
    bool cambio = mirar_bateria();
    cambio = mirar_wifi() || cambio;
    if (cambio) {
        colocar();
        if (aviso_cambio != NULL) {
            aviso_cambio();
        }
    }
}

void bateria_iniciar(void)
{
    icono = lv_label_create(lv_layer_top());
    lv_obj_set_style_text_font(icono, &radio_20, 0);
    nivel = getBatteryLevel();
    lv_label_set_text(icono, simbolo(nivel));
    lv_obj_set_style_text_color(icono, lv_color_hex(
        nivel == BAT_LEVEL_EMPTY ? COLOR_ERROR : (nivel == BAT_LEVEL_1 ? 0xF2B84B : COLOR_VERDE)), 0);
    lv_obj_set_pos(icono, PANTALLA_ANCHO - MARGEN_X - 24, PANTALLA_ALTO - 24);
    lv_obj_clear_flag(icono, LV_OBJ_FLAG_HIDDEN);

    icono_wifi = lv_label_create(lv_layer_top());
    lv_obj_set_style_text_font(icono_wifi, &radio_20, 0);
    lv_label_set_text(icono_wifi, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_color(icono_wifi, lv_color_hex(COLOR_ERROR), 0);
    lv_obj_clear_flag(icono_wifi, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(icono_wifi, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(icono_wifi, al_wifi, LV_EVENT_CLICKED, NULL);
    lv_obj_set_ext_click_area(icono_wifi, 8);

    mirar_wifi();
    lv_timer_create(mirar, PERIODO_MS, NULL);
    mirar_bateria();
    colocar();
}

/* Sube los dos iconos al final de la capa superior (quedan por delante de
 * las capas que tapan toda la pantalla, como la del reposo) o al principio
 * (su sitio: se crearon los primeros, así que quedan debajo de ellas). La
 * posición en pantalla es la misma en los dos casos */
void bateria_al_frente(bool frente)
{
    if (frente) {
        lv_obj_move_to_index(icono, -1);
        lv_obj_move_to_index(icono_wifi, -1);
    } else {
        lv_obj_move_to_index(icono, 0);
        lv_obj_move_to_index(icono_wifi, 1);
    }
}

void bateria_mostrar(bool mostrar)
{
    indicadores_visibles = mostrar;
    if (icono != NULL) {
        if (mostrar && !interruptor_apagado) lv_obj_clear_flag(icono, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(icono, LV_OBJ_FLAG_HIDDEN);
    }
    if (icono_wifi != NULL) {
        if (mostrar) lv_obj_clear_flag(icono_wifi, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(icono_wifi, LV_OBJ_FLAG_HIDDEN);
    }
}

bool bateria_hay(void)
{
    return true;
}

bool bateria_conectada(void)
{
    return conectada;
}

lv_coord_t bateria_reserva(void)
{
    return ALTO_RESERVA;
}

lv_coord_t bateria_reserva_ancho(void)
{
    return ancho_reserva;
}

void bateria_al_cambiar(void (*aviso)(void))
{
    aviso_cambio = aviso;
}

/* Al borrarse una pantalla, quita su aviso solo si nadie lo ha cambiado
 * desde entonces: la pantalla que la sustituye ya puede haber puesto el
 * suyo, y ese no se toca (comparar punteros a función es válido en C) */
void bateria_al_cambiar_quitar(void (*aviso)(void))
{
    if (aviso_cambio == aviso) {
        aviso_cambio = NULL;
    }
}
