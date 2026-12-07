/**
 * "Location": choose the city used for weather and the sleep-screen clock.
 *
 * By default, the radio locates itself using the connection's IP address,
 * but some Internet providers report a city that is far away. Enter a city
 * name with the on-screen keyboard, search using the Open-Meteo geocoder
 * (free, no API key required), and select a result from the list.
 * The first row switches back to automatic location.
 */
#include "nav.h"
#include "common.h"
#include "battery.h"
#include "settings.h"
#include "radio_time.h"
#include "hal.h"
#include "language.h"

#include <ArduinoJson.h>
#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define ALTO_TECLADO 130
#define MAX_CIUDADES 8
#define ICONO_UBICACION "\xEF\x8F\x85"  /* f3c5, en nuestras fuentes */
#define ANCHO_TEXTO_FILA 230             /* px de texto que caben en una línea de la lista */

typedef struct {
    char nombre[40];   /* Stored and shown on the sleep screen: "Lima, Peru" */
    char fila[64];     /* Displayed in the list, with region to distinguish
                        * cities with the same name: "Lima, Lima Province" */
    char corta[40];    /* City name only, if the full row does not fit on one line. */
    char pais[3];      /* Country code, displayed to the right of the row: "PE" */
    float latitud, longitud;
} Ciudad;

enum { BUSQUEDA_NADA, BUSQUEDA_EN_CURSO, BUSQUEDA_LISTA, BUSQUEDA_FALLO };

/* Shared by the UI and background task: the task writes only while state
 * is BUSQUEDA_EN_CURSO, and the UI reads only after that. */
static char url_busqueda[360];
static Ciudad ciudades[MAX_CIUDADES];
static int num_ciudades;
static volatile int estado = BUSQUEDA_NADA;

static lv_obj_t *pantalla_actual;
static lv_obj_t *campo;
static lv_obj_t *teclado;
static lv_obj_t *lista;
static lv_timer_t *vigilante;
static bool teclado_visible;
static bool con_actual;  /* The second row is the currently selected city. */

/* Copy response text while replacing characters unsupported by the font. */
static void copiar_seguro(char *destino, size_t tam, const char *origen)
{
    comun_texto_seguro(origen ? origen : "", destino, tam);
}

/* Tarea de fondo: pregunta al geocodificador y rellena «ciudades» */
static void buscar_en_fondo(void)
{
    num_ciudades = 0;
    char *texto = hal_http_get(url_busqueda);
    if (texto == NULL) {
        estado = BUSQUEDA_FALLO;
        return;
    }
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, texto);
    free(texto);
    if (error) {
        estado = BUSQUEDA_FALLO;
        return;
    }
    for (JsonObjectConst r : doc["results"].as<JsonArrayConst>()) {
        if (num_ciudades >= MAX_CIUDADES) {
            break;
        }
        Ciudad *c = &ciudades[num_ciudades++];
        char nombre[80];
        const char *pais = r["country"] | "";
        snprintf(nombre, sizeof(nombre), pais[0] ? "%s, %s" : "%s", r["name"] | "?", pais);
        copiar_seguro(c->nombre, sizeof(c->nombre), nombre);
        /* Fila: ciudad y región (o país, si no hay región o se llama igual).
         * El texto largo se queda en la columna ancha; a la derecha solo va el
         * código del país, que no se parte. */
        const char *region = r["admin1"] | "";
        const char *ciudad = r["name"] | "?";
        char fila[96];
        if (region[0] != '\0' && strcmp(region, ciudad) != 0) {
            snprintf(fila, sizeof(fila), "%s, %s", ciudad, region);
        } else {
            snprintf(fila, sizeof(fila), "%s", nombre);
        }
        copiar_seguro(c->fila, sizeof(c->fila), fila);
        copiar_seguro(c->corta, sizeof(c->corta), ciudad);
        strncpy(c->pais, r["country_code"] | "", sizeof(c->pais) - 1);
        c->pais[sizeof(c->pais) - 1] = '\0';
        c->latitud = r["latitude"] | 0.0f;
        c->longitud = r["longitude"] | 0.0f;
    }
    estado = BUSQUEDA_LISTA;
}

static void ajustar_alto_lista(void)
{
    /* Move the keyboard above the battery icon, if present. */
    lv_obj_set_height(lista, PANTALLA_ALTO - ALTO_CABECERA - bateria_reserva() - (teclado_visible ? ALTO_TECLADO : 0));
}

static void mostrar_teclado(bool visible)
{
    teclado_visible = visible;
    if (visible) {
        lv_obj_clear_flag(teclado, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(teclado, LV_OBJ_FLAG_HIDDEN);
    }
    ajustar_alto_lista();
}

/* Guarda la elección, pide el tiempo del nuevo sitio y vuelve atrás */
static void elegir(const Ciudad *c)
{
    if (c == NULL) {
        ajustes.ubicacion_fija = false;
        ajustes.ciudad[0] = '\0';
        ajustes.codigo_pais[0] = '\0';
    } else {
        ajustes.ubicacion_fija = true;
        strncpy(ajustes.ciudad, c->nombre, sizeof(ajustes.ciudad) - 1);
        ajustes.ciudad[sizeof(ajustes.ciudad) - 1] = '\0';
        ajustes.latitud = c->latitud;
        ajustes.longitud = c->longitud;
        strncpy(ajustes.codigo_pais, c->pais, sizeof(ajustes.codigo_pais) - 1);
        ajustes.codigo_pais[sizeof(ajustes.codigo_pais) - 1] = '\0';
    }
    ajustes_guardar();
    tiempo_reubicar();
    printf("[ubicacion] %s\n", ajustes.ubicacion_fija ? ajustes.ciudad : "automática");
    nav_atras();
}

static void al_elegir_fila(uint16_t fila);

/* Primeras filas, siempre: «Automática» y, si la hay, la ciudad elegida */
static void nueva_lista(void)
{
    if (lista != NULL) {
        lv_obj_del(lista);
    }
    lista = comun_lista(pantalla_actual, al_elegir_fila);
    lv_obj_move_background(lista);  /* el teclado queda por encima */
    ajustar_alto_lista();

    comun_lista_agregar(lista, LV_SYMBOL_WIFI, TR("Automatic", "Автоматически"),
                        ajustes.ubicacion_fija ? NULL : LV_SYMBOL_OK, false);
    con_actual = ajustes.ubicacion_fija;
    if (con_actual) {
        comun_lista_agregar(lista, ICONO_UBICACION, ajustes.ciudad, LV_SYMBOL_OK, false);
    }
}

static void mostrar_resultados(void)
{
    nueva_lista();
    if (estado == BUSQUEDA_EN_CURSO) {
        comun_lista_agregar(lista, NULL, TR("Searching...", "Ищем..."), NULL, true);
    } else if (estado == BUSQUEDA_FALLO) {
        comun_lista_agregar(lista, NULL, TR("No connection, try again", "Нет связи, попробуйте снова"), NULL, true);
    } else if (estado == BUSQUEDA_LISTA && num_ciudades == 0) {
        comun_lista_agregar(lista, NULL, TR("No cities found", "Город не найден"), NULL, true);
    } else if (estado == BUSQUEDA_LISTA) {
        for (int i = 0; i < num_ciudades; i++) {
            /* Una línea por fila: si ciudad y región no caben, solo la ciudad */
            const char *texto = ciudades[i].fila;
            if (lv_txt_get_width(texto, strlen(texto), &radio_20, 0, LV_TEXT_FLAG_NONE) > ANCHO_TEXTO_FILA) {
                texto = ciudades[i].corta;
            }
            comun_lista_agregar(lista, ICONO_UBICACION, texto, ciudades[i].pais, false);
        }
    }
}

static void al_elegir_fila(uint16_t fila)
{
    if (fila == 0) {
        elegir(NULL);
        return;
    }
    fila--;
    if (con_actual) {
        if (fila == 0) {
            nav_atras();  /* la que ya estaba: nada que cambiar */
            return;
        }
        fila--;
    }
    if (estado == BUSQUEDA_LISTA && fila < num_ciudades) {
        elegir(&ciudades[fila]);
    }
}

/* Espera a que la tarea de fondo termine y pinta la lista */
static void vigilar(lv_timer_t *t)
{
    (void)t;
    if (estado != BUSQUEDA_EN_CURSO) {
        lv_timer_pause(vigilante);
        mostrar_resultados();
    }
}

/* UTF-8 must be percent-encoded in an HTTP URL (especially Cyrillic city names). */
static void codificar_nombre_url(const char *origen, char *destino, size_t tam)
{
    static const char HEX[] = "0123456789ABCDEF";
    size_t n = 0;
    bool espacio = true;
    for (const unsigned char *p = (const unsigned char *)origen; *p; ++p) {
        if (*p == ' ' || *p == '\\t') {
            if (!espacio && p[1] != '\0') {
                if (n + 3 >= tam) break;
                memcpy(destino + n, "%20", 3);
                n += 3;
            }
            espacio = true;
            continue;
        }
        espacio = false;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
            (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            if (n + 1 >= tam) break;
            destino[n++] = (char)*p;
        } else {
            if (n + 3 >= tam) break;
            destino[n++] = '%';
            destino[n++] = HEX[*p >> 4];
            destino[n++] = HEX[*p & 0x0F];
        }
    }
    destino[n] = '\0';
}

/* ✓ en el teclado: buscar lo escrito */
static void buscar(void)
{
    if (estado == BUSQUEDA_EN_CURSO) {
        return;  /* ya hay una búsqueda en marcha */
    }
    const char *texto = lv_textarea_get_text(campo);
    char nombre[220];
    codificar_nombre_url(texto, nombre, sizeof(nombre));
    if (strlen(nombre) < 2) {
        return;  /* el geocodificador pide al menos dos letras */
    }
    snprintf(url_busqueda, sizeof(url_busqueda),
             "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=%d&language=%s&format=json", nombre,
             MAX_CIUDADES, language_ru ? "ru" : "en");
    estado = BUSQUEDA_EN_CURSO;
    mostrar_teclado(false);
    mostrar_resultados();
    hal_segundo_plano(buscar_en_fondo);
    lv_timer_resume(vigilante);
}

static void al_cambiar_campo(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        mostrar_teclado(true);
    }
}

static void al_usar_teclado(lv_event_t *e)
{
    lv_event_code_t codigo = lv_event_get_code(e);
    if (codigo == LV_EVENT_READY) {
        buscar();
    } else if (codigo == LV_EVENT_CANCEL) {
        mostrar_teclado(false);
    }
}

static void al_borrar(lv_event_t *e)
{
    (void)e;
    if (vigilante != NULL) {
        lv_timer_del(vigilante);
        vigilante = NULL;
    }
    lista = NULL;  /* se borra con la pantalla */
}

lv_obj_t *pantalla_ubicacion(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    pantalla_actual = pantalla;
    lista = NULL;
    lv_obj_add_event_cb(pantalla, al_borrar, LV_EVENT_DELETE, NULL);

    /* Cabecera con «Atrás» y el campo para escribir la ciudad */
    lv_obj_t *titulo;
    lv_obj_t *cabecera = comun_cabecera(pantalla, "", true, &titulo);
    lv_obj_add_flag(titulo, LV_OBJ_FLAG_HIDDEN);

    campo = lv_textarea_create(cabecera);
    lv_textarea_set_one_line(campo, true);
    lv_textarea_set_max_length(campo, 30);
    lv_textarea_set_placeholder_text(campo, TR(ICONO_UBICACION "  Type your city", ICONO_UBICACION "  Введите свой город"));
    lv_obj_set_size(campo, PANTALLA_ANCHO - 48 - 8, ALTO_CABECERA - 4);
    lv_obj_align(campo, LV_ALIGN_LEFT_MID, 48, 0);
    lv_obj_set_style_text_font(campo, &radio_14, 0);
    lv_obj_set_style_pad_ver(campo, 4, 0);
    lv_obj_set_style_border_width(campo, 0, 0);
    lv_obj_set_style_bg_color(campo, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_add_event_cb(campo, al_cambiar_campo, LV_EVENT_ALL, NULL);

    teclado = comun_teclado(pantalla, campo, ALTO_TECLADO);
    if (language_ru) {
        /* Полная русская раскладка: можно искать город кириллицей, а не
         * транслитерацией. Клавиатура оставлена в верхнем регистре. */
        static const char *const ru_keys[] = {
            "Й","Ц","У","К","Е","Н","Г","Ш","Щ","З","Х","\\n",
            "Ф","Ы","В","А","П","Р","О","Л","Д","Ж","Э","\\n",
            "Я","Ч","С","М","И","Т","Ь","Б","Ю","Ё","Ъ","\\n",
            " ","" /* keep the map terminated below */
        };
        static const lv_btnmatrix_ctrl_t ru_ctrl[] = {
            1,1,1,1,1,1,1,1,1,1,1,
            1,1,1,1,1,1,1,1,1,1,1,
            1,1,1,1,1,1,1,1,1,1,1,
            6
        };
        /* Backspace and OK occupy the final row with Space. */
        static const char *const ru_map[] = {
            "Й","Ц","У","К","Е","Н","Г","Ш","Щ","З","Х","\\n",
            "Ф","Ы","В","А","П","Р","О","Л","Д","Ж","Э","\\n",
            "Я","Ч","С","М","И","Т","Ь","Б","Ю","Ё","Ъ","\\n",
            " ",LV_SYMBOL_BACKSPACE,LV_SYMBOL_OK,""
        };
        static const lv_btnmatrix_ctrl_t ru_map_ctrl[] = {
            1,1,1,1,1,1,1,1,1,1,1,
            1,1,1,1,1,1,1,1,1,1,1,
            1,1,1,1,1,1,1,1,1,1,1,
            6,LV_BTNMATRIX_CTRL_CHECKED | 3,LV_KEYBOARD_CTRL_BTN_FLAGS | 2
        };
        (void)ru_keys;
        (void)ru_ctrl;
        lv_keyboard_set_map(teclado, LV_KEYBOARD_MODE_TEXT_UPPER, ru_map, ru_map_ctrl);
        lv_keyboard_set_mode(teclado, LV_KEYBOARD_MODE_TEXT_UPPER);
    }
    lv_obj_add_event_cb(teclado, al_usar_teclado, LV_EVENT_ALL, NULL);

    vigilante = lv_timer_create(vigilar, 200, NULL);
    lv_timer_pause(vigilante);

    /* Si quedó una búsqueda en marcha de antes, se espera a que acabe;
     * si no, se empieza de cero con el teclado a la vista */
    if (estado == BUSQUEDA_EN_CURSO) {
        teclado_visible = false;
        lv_obj_add_flag(teclado, LV_OBJ_FLAG_HIDDEN);
        lv_timer_resume(vigilante);
    } else {
        estado = BUSQUEDA_NADA;
        teclado_visible = true;
    }
    mostrar_resultados();
    return pantalla;
}
