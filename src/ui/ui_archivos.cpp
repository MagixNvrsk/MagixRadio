/**
 * MP3 с карты памяти.
 *
 * Два вида: проводник (папки и mp3-файлы карты) и окно плеера по образу
 * экрана «Играет»: имя файла, время, полоса прогресса, большая кнопка
 * воспроизведения/паузы, предыдущий/следующий, стоп и громкость. Тап по
 * файлу сразу открывает плеер; файл продолжает играть и после ухода с
 * экрана, вернуться можно снова через настройки. Когда файл доиграл,
 * включается следующий mp3 этой папки, так что папка играет как сборник.
 *
 * Кнопка «назад» в шапке: из окна плеера — в проводник, из подпапки — на
 * уровень выше, из корня — на карту мира. Экран пересоздаётся при входе,
 * состояние держится в статике файла.
 */
#include "nav.h"
#include "comun.h"
#include "bateria.h"
#include "ajustes.h"
#include "hal.h"
#include "idioma.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define MAX_ENTRADAS 60
#define TAM_NOMBRE   72
#define ALTO_PLEER   62   /* нижняя панель проводника: прогресс и кнопки */
#define ICONO_CARPETA "\xEF\x81\xBB"  /* U+F07B, добавлен в build_fonts.py */

typedef enum {
    FILA_CARPETA,
    FILA_MP3,
} TipoFila;

static char nombres[MAX_ENTRADAS][TAM_NOMBRE];
static uint8_t tipos[MAX_ENTRADAS];  /* TipoFila */
static int num_entradas;
static char dir_actual[120];         /* каталог от корня SD; "" — корень */
static int reproducida;              /* индекс играющего файла; -1 если нет */
static bool pedida_repro;            /* мы включили файл: следим за концом */
static bool fallo_repro;             /* предыдущий файл не заиграл */
static bool modo_pleer;              /* окно плеера вместо проводника */

static lv_obj_t *pantalla_actual;
static lv_obj_t *lista;
static lv_obj_t *titulo;             /* надпись в шапке */
static lv_obj_t *panel_pleer;        /* нижняя панель проводника */
static lv_obj_t *barra;
static lv_obj_t *etiqueta_tiempo;
static lv_obj_t *icono_pausa;        /* надпись на кнопке паузы проводника */
static lv_timer_t *vigilante;
static int filas_extra;              /* служебные строки сверху списка */
static char texto_tiempo[24];

/* окно плеера */
static lv_obj_t *btn_pleer;          /* шапка: проводник → плеер */
static lv_obj_t *btn_explorador;     /* шапка: плеер → проводник */
static lv_obj_t *btn_play_pleer;     /* большая кнопка воспроизведения */
static lv_obj_t *icono_pausa_pleer;  /* надпись на ней */
static lv_obj_t *et_pleer_nombre;
static lv_obj_t *et_pleer_tiempo;
static lv_obj_t *et_pleer_estado;
static lv_obj_t *barra_pleer;
static lv_obj_t *slider_volumen;
static lv_obj_t *etiqueta_volumen;
static lv_obj_t *icono_volumen;
static lv_coord_t reserva_volumen;

static void cargar_carpeta(void);
static void crear_interfaz(void);
static void reproducir(int i);
static void actualizar_icono_pausa(void);
static void colocar_volumen(void);

/* ---------- Интерфейс ---------- */

static void al_borrar_pantalla(lv_event_t *e)
{
    (void)e;
    if (vigilante != NULL) {
        lv_timer_del(vigilante);
        vigilante = NULL;
    }
    bateria_al_cambiar_quitar(colocar_volumen);
    lista = NULL;
    titulo = NULL;
    panel_pleer = NULL;
    barra = NULL;
    etiqueta_tiempo = NULL;
    icono_pausa = NULL;
    btn_pleer = NULL;
    btn_explorador = NULL;
    btn_play_pleer = NULL;
    icono_pausa_pleer = NULL;
    et_pleer_nombre = NULL;
    et_pleer_tiempo = NULL;
    et_pleer_estado = NULL;
    barra_pleer = NULL;
    slider_volumen = NULL;
    etiqueta_volumen = NULL;
    icono_volumen = NULL;
}

/* Кнопка в шапке: из окна плеера — в проводник, из подпапки — выше,
 * из корня — на карту мира */
static void al_atras(lv_event_t *e)
{
    (void)e;
    if (modo_pleer) {
        modo_pleer = false;
        crear_interfaz();
    } else if (dir_actual[0] != '\0') {
        char *corte = strrchr(dir_actual, '/');
        if (corte != NULL) {
            *corte = '\0';
        } else {
            dir_actual[0] = '\0';
        }
        cargar_carpeta();
    } else {
        nav_atras();
    }
}

static void al_abrir_pleer(lv_event_t *e)
{
    (void)e;
    modo_pleer = true;
    crear_interfaz();
}

static void al_volver_explorador(lv_event_t *e)
{
    (void)e;
    modo_pleer = false;
    crear_interfaz();
}

static void al_elegir_fila(uint16_t fila);

static void al_previo(lv_event_t *e)
{
    (void)e;
    for (int i = reproducida - 1; i >= 0; i--) {
        if (tipos[i] == FILA_MP3) {
            reproducir(i);
            return;
        }
    }
}

static void al_siguiente(lv_event_t *e)
{
    (void)e;
    for (int i = reproducida + 1; i < num_entradas; i++) {
        if (tipos[i] == FILA_MP3) {
            reproducir(i);
            return;
        }
    }
}

static void al_pausa_btn(lv_event_t *e)
{
    (void)e;
    audio_pausa();
    actualizar_icono_pausa();
}

static void al_parar(lv_event_t *e)
{
    (void)e;
    audio_parar();
    pedida_repro = false;
    reproducida = -1;
    fallo_repro = false;
    modo_pleer = false;
    crear_interfaz();
}

/* Громкость: как на экране «Играет» — двигается сразу, пишется при отпускании */
static void al_mover_volumen(lv_event_t *e)
{
    lv_obj_t *barra_vol = lv_event_get_target(e);
    ajustes.volumen = (uint8_t)lv_slider_get_value(barra_vol);
    lv_label_set_text_fmt(etiqueta_volumen, "%d", ajustes.volumen);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        audio_volumen(ajustes.volumen);
        ajustes_guardar();
    }
}

static void actualizar_icono_pausa(void)
{
    const char *icono = audio_en_pausa() ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE;
    if (icono_pausa != NULL) {
        lv_label_set_text(icono_pausa, icono);
    }
    if (icono_pausa_pleer != NULL) {
        lv_label_set_text(icono_pausa_pleer, icono);
    }
}

/* Кнопка с иконкой в нижней панели проводника */
static lv_obj_t *boton_icono(lv_obj_t *padre, lv_coord_t x, const char *simbolo, lv_event_cb_t accion)
{
    lv_obj_t *b = lv_btn_create(padre);
    lv_obj_set_size(b, 44, 30);
    lv_obj_set_pos(b, x, 28);
    lv_obj_set_style_bg_color(b, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_add_event_cb(b, accion, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ic = lv_label_create(b);
    lv_label_set_text(ic, simbolo);
    lv_obj_set_style_text_font(ic, &radio_20, 0);
    lv_obj_center(ic);
    return b;
}

/* Круглая кнопка плеера: чуть сжимается при нажатии */
static lv_obj_t *boton_redondo(lv_obj_t *padre, int ancho, int alto, uint32_t color,
                               const lv_font_t *fuente, const char *simbolo, lv_event_cb_t accion)
{
    lv_obj_t *boton = lv_btn_create(padre);
    lv_obj_set_size(boton, ancho, alto);
    lv_obj_set_style_radius(boton, alto / 2, 0);
    lv_obj_set_style_bg_color(boton, lv_color_hex(color), 0);
    lv_obj_set_style_transform_width(boton, -3, LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(boton, -3, LV_STATE_PRESSED);
    lv_obj_add_event_cb(boton, accion, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ic = lv_label_create(boton);
    lv_label_set_text(ic, simbolo);
    lv_obj_set_style_text_font(ic, fuente, 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_center(ic);
    return boton;
}

/* Панель управления проводника снизу: прогресс, время и кнопки */
static void crear_panel(void)
{
    panel_pleer = lv_obj_create(pantalla_actual);
    lv_obj_remove_style_all(panel_pleer);
    lv_obj_set_size(panel_pleer, PANTALLA_ANCHO, ALTO_PLEER);
    lv_obj_set_pos(panel_pleer, 0, PANTALLA_ALTO - ALTO_PLEER - bateria_reserva());
    lv_obj_set_style_bg_color(panel_pleer, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_set_style_bg_opa(panel_pleer, LV_OPA_COVER, 0);
    lv_obj_clear_flag(panel_pleer, LV_OBJ_FLAG_SCROLLABLE);

    barra = lv_bar_create(panel_pleer);
    lv_obj_set_size(barra, 150, 10);
    lv_obj_set_pos(barra, 8, 9);
    lv_bar_set_range(barra, 0, 100);
    lv_obj_set_style_bg_color(barra, lv_color_hex(COLOR_LINEA), LV_PART_MAIN);
    lv_obj_set_style_bg_color(barra, lv_color_hex(COLOR_ACENTO), LV_PART_INDICATOR);
    lv_obj_set_style_radius(barra, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(barra, 5, LV_PART_INDICATOR);

    etiqueta_tiempo = lv_label_create(panel_pleer);
    lv_label_set_text(etiqueta_tiempo, "");
    lv_obj_set_pos(etiqueta_tiempo, 168, 7);
    lv_obj_set_style_text_font(etiqueta_tiempo, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta_tiempo, lv_color_hex(COLOR_SECUNDARIO), 0);

    /* четыре кнопки по центру: 4 * 44 + 3 * 8 = 200 */
    static const lv_coord_t X_BOTONES[] = {60, 112, 164, 216};
    boton_icono(panel_pleer, X_BOTONES[0], LV_SYMBOL_PREV, al_previo);
    lv_obj_t *pausa = boton_icono(panel_pleer, X_BOTONES[1], LV_SYMBOL_PAUSE, al_pausa_btn);
    icono_pausa = lv_obj_get_child(pausa, 0);
    boton_icono(panel_pleer, X_BOTONES[2], LV_SYMBOL_NEXT, al_siguiente);
    boton_icono(panel_pleer, X_BOTONES[3], LV_SYMBOL_STOP, al_parar);
}

/* Ставит ряд громкости, когда у батарейного значка другой размер */
static void colocar_volumen(void)
{
    lv_coord_t reserva = bateria_hay() ? bateria_reserva_ancho() : 0;
    if (reserva == reserva_volumen) {
        return;
    }
    reserva_volumen = reserva;
    if (slider_volumen != NULL) {
        lv_obj_align(slider_volumen, LV_ALIGN_BOTTOM_MID, reserva / 2, -18);
    }
    if (icono_volumen != NULL) {
        lv_obj_align_to(icono_volumen, slider_volumen, LV_ALIGN_OUT_LEFT_MID, -10, 0);
    }
}

/* Окно плеера: имя файла, время, полоса прогресса и управление */
static void crear_pleer(void)
{
    char seguro[TAM_NOMBRE + 4];
    comun_texto_seguro(nombres[reproducida], seguro, sizeof(seguro));

    et_pleer_nombre = lv_label_create(pantalla_actual);
    lv_label_set_long_mode(et_pleer_nombre, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_label_set_text(et_pleer_nombre, seguro);
    lv_obj_set_width(et_pleer_nombre, PANTALLA_ANCHO - 24);
    lv_obj_set_style_text_font(et_pleer_nombre, &radio_28, 0);
    lv_obj_set_style_text_color(et_pleer_nombre, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_style_text_align(et_pleer_nombre, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(et_pleer_nombre, LV_ALIGN_TOP_MID, 0, ALTO_CABECERA + 14);

    et_pleer_tiempo = lv_label_create(pantalla_actual);
    lv_label_set_text(et_pleer_tiempo, "");
    lv_obj_set_style_text_font(et_pleer_tiempo, &radio_14, 0);
    lv_obj_set_style_text_color(et_pleer_tiempo, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_align(et_pleer_tiempo, LV_ALIGN_TOP_MID, 0, ALTO_CABECERA + 52);

    et_pleer_estado = lv_label_create(pantalla_actual);
    lv_label_set_text(et_pleer_estado, "");
    lv_obj_set_style_text_font(et_pleer_estado, &radio_14, 0);
    lv_obj_set_style_text_color(et_pleer_estado, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_align(et_pleer_estado, LV_ALIGN_TOP_MID, 0, ALTO_CABECERA + 70);

    barra_pleer = lv_bar_create(pantalla_actual);
    lv_obj_set_size(barra_pleer, 290, 10);
    lv_obj_align(barra_pleer, LV_ALIGN_TOP_MID, 0, ALTO_CABECERA + 98);
    lv_bar_set_range(barra_pleer, 0, 100);
    lv_obj_set_style_bg_color(barra_pleer, lv_color_hex(COLOR_LINEA), LV_PART_MAIN);
    lv_obj_set_style_bg_color(barra_pleer, lv_color_hex(COLOR_ACENTO), LV_PART_INDICATOR);
    lv_obj_set_style_radius(barra_pleer, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(barra_pleer, 5, LV_PART_INDICATOR);

    /* воспроизведение/пауза — большая, по центру; по бокам предыдущий,
     * следующий и стоп */
    btn_play_pleer = boton_redondo(pantalla_actual, 72, 60, COLOR_ACENTO, &radio_28,
                                   LV_SYMBOL_PAUSE, al_pausa_btn);
    lv_obj_align(btn_play_pleer, LV_ALIGN_TOP_MID, 0, ALTO_CABECERA + 120);
    icono_pausa_pleer = lv_obj_get_child(btn_play_pleer, 0);

    lv_obj_t *prev = boton_redondo(pantalla_actual, 46, 44, COLOR_LINEA, &radio_20,
                                   LV_SYMBOL_PREV, al_previo);
    lv_obj_align_to(prev, btn_play_pleer, LV_ALIGN_OUT_LEFT_MID, -16, 0);
    lv_obj_t *sig = boton_redondo(pantalla_actual, 46, 44, COLOR_LINEA, &radio_20,
                                  LV_SYMBOL_NEXT, al_siguiente);
    lv_obj_align_to(sig, btn_play_pleer, LV_ALIGN_OUT_RIGHT_MID, 16, 0);
    lv_obj_t *parada = boton_redondo(pantalla_actual, 46, 44, COLOR_LINEA, &radio_20,
                                     LV_SYMBOL_STOP, al_parar);
    lv_obj_align_to(parada, sig, LV_ALIGN_OUT_RIGHT_MID, 12, 0);

    /* громкость, как на «Играет» */
    icono_volumen = lv_label_create(pantalla_actual);
    lv_label_set_text(icono_volumen, LV_SYMBOL_VOLUME_MID);
    lv_obj_set_style_text_font(icono_volumen, &radio_20, 0);
    lv_obj_set_style_text_color(icono_volumen, lv_color_hex(COLOR_SECUNDARIO), 0);

    slider_volumen = lv_slider_create(pantalla_actual);
    lv_slider_set_range(slider_volumen, 0, 100);
    lv_slider_set_value(slider_volumen, ajustes.volumen, LV_ANIM_OFF);
    lv_obj_set_width(slider_volumen, 190);
    lv_obj_set_ext_click_area(slider_volumen, 12);
    lv_obj_add_event_cb(slider_volumen, al_mover_volumen, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(slider_volumen, al_mover_volumen, LV_EVENT_RELEASED, NULL);

    etiqueta_volumen = lv_label_create(pantalla_actual);
    lv_label_set_text_fmt(etiqueta_volumen, "%d", ajustes.volumen);
    lv_obj_set_style_text_color(etiqueta_volumen, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_align(etiqueta_volumen, LV_ALIGN_BOTTOM_RIGHT, -14, -16);

    reserva_volumen = -1;   /* пересчитать место, даже если размер не менялся */
    colocar_volumen();
    bateria_al_cambiar(colocar_volumen);

    actualizar_icono_pausa();
}
static void crear_interfaz(void)
{
    bool jugando = pedida_repro && (audio_archivo_sonando() || audio_en_pausa() ||
                                    audio_estado() == AUDIO_CONECTANDO);
    bool con_pleer = modo_pleer && (jugando || pedida_repro);

    if (lista != NULL) {
        lv_obj_del(lista);
        lista = NULL;
    }
    if (panel_pleer != NULL) {
        lv_obj_del(panel_pleer);
        panel_pleer = NULL;
        barra = NULL;
        etiqueta_tiempo = NULL;
        icono_pausa = NULL;
    }
    if (btn_play_pleer != NULL) {
        lv_obj_del(btn_play_pleer);
        btn_play_pleer = NULL;
    }
    if (et_pleer_nombre != NULL) {
        lv_obj_del(et_pleer_nombre);
        et_pleer_nombre = NULL;
    }
    if (et_pleer_tiempo != NULL) {
        lv_obj_del(et_pleer_tiempo);
        et_pleer_tiempo = NULL;
    }
    if (et_pleer_estado != NULL) {
        lv_obj_del(et_pleer_estado);
        et_pleer_estado = NULL;
    }
    if (barra_pleer != NULL) {
        lv_obj_del(barra_pleer);
        barra_pleer = NULL;
    }
    if (slider_volumen != NULL) {
        lv_obj_del(slider_volumen);
        slider_volumen = NULL;
    }
    if (etiqueta_volumen != NULL) {
        lv_obj_del(etiqueta_volumen);
        etiqueta_volumen = NULL;
    }
    if (icono_volumen != NULL) {
        lv_obj_del(icono_volumen);
        icono_volumen = NULL;
    }

    /* видимость кнопок шапки: плеер ↔ проводник */
    if (btn_pleer != NULL) {
        if (jugando && !con_pleer) {
            lv_obj_clear_flag(btn_pleer, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(btn_pleer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (btn_explorador != NULL) {
        if (con_pleer) {
            lv_obj_clear_flag(btn_explorador, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(btn_explorador, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (con_pleer) {
        crear_pleer();
        return;
    }

    lista = comun_lista(pantalla_actual, al_elegir_fila);
    lv_obj_set_height(lista, PANTALLA_ALTO - ALTO_CABECERA - bateria_reserva()
                                - (pedida_repro && audio_archivo_sonando() ? ALTO_PLEER : 0));

    filas_extra = 0;
    if (fallo_repro) {
        comun_lista_agregar(lista, LV_SYMBOL_WARNING,
                            TR("Could not play that file", "Не удалось воспроизвести файл"), NULL, true);
        filas_extra = 1;
        /* техническое сообщение библиотеки: видно, в чём дело */
        const char *aviso = audio_ultimo_aviso();
        if (aviso[0] != '\0') {
            char fila[52];
            comun_texto_seguro(aviso, fila, sizeof(fila));
            comun_lista_agregar(lista, LV_SYMBOL_CLOSE, fila, NULL, true);
            filas_extra = 2;
        }
    } else if (num_entradas < 0) {
        comun_lista_agregar(lista, LV_SYMBOL_WARNING,
                            TR("Insert a FAT32 card", "Вставьте карту памяти (FAT32)"), NULL, true);
        filas_extra = 1;
    } else if (num_entradas == 0) {
        comun_lista_agregar(lista, LV_SYMBOL_WARNING,
                            TR("Card is empty", "На карте ничего нет"), NULL, true);
        filas_extra = 1;
    }
    for (int i = 0; i < num_entradas; i++) {
        char fila[TAM_NOMBRE + 4];
        comun_texto_seguro(nombres[i], fila, sizeof(fila));
        const char *nota = (pedida_repro && i == reproducida) ? TR("Playing", "Играет") : NULL;
        comun_lista_agregar(lista, tipos[i] == FILA_CARPETA ? ICONO_CARPETA : LV_SYMBOL_AUDIO,
                            fila, nota, false);
    }
    if (pedida_repro && audio_archivo_sonando()) {
        crear_panel();
    }
}

static void reproducir(int i)
{
    char ruta[160];
    hal_sd_ruta(dir_actual, nombres[i], ruta, sizeof(ruta));
    reproducida = i;
    pedida_repro = true;
    fallo_repro = false;
    modo_pleer = true;   /* тап по файлу — сразу окно плеера */
    audio_reproducir_archivo(ruta);
    crear_interfaz();
}

static void cargar_carpeta(void)
{
    num_entradas = hal_sd_entradas(dir_actual, nombres, tipos, MAX_ENTRADAS);
    /* заголовок — имя текущей папки */
    if (titulo != NULL) {
        char texto[64];
        if (dir_actual[0] == '\0') {
            snprintf(texto, sizeof(texto), "%s", TR("Music", "Музыка"));
        } else {
            const char *fin = strrchr(dir_actual, '/');
            const char *nombre = fin != NULL ? fin + 1 : dir_actual;
            comun_texto_seguro(nombre, texto, sizeof(texto));
        }
        lv_label_set_text(titulo, texto);
    }
    crear_interfaz();
}

static void al_elegir_fila(uint16_t fila)
{
    int i = fila - filas_extra;
    if (i < 0 || i >= num_entradas) {
        return;
    }
    if (tipos[i] == FILA_CARPETA) {
        char ruta[160];
        hal_sd_ruta(dir_actual, nombres[i], ruta, sizeof(ruta));
        strncpy(dir_actual, ruta, sizeof(dir_actual) - 1);
        dir_actual[sizeof(dir_actual) - 1] = '\0';
        cargar_carpeta();
    } else {
        reproducir(i);
    }
}

/* Следим за концом файла, ошибкой и прогрессом */
static void vigilar(lv_timer_t *t)
{
    (void)t;
    EstadoAudio estado = audio_estado();
    if (pedida_repro && reproducida >= 0 && estado == AUDIO_PARADO) {
        /* файл доиграл: следующий mp3 этой папки, а их нет — стоп */
        int siguiente = -1;
        for (int i = reproducida + 1; i < num_entradas; i++) {
            if (tipos[i] == FILA_MP3) {
                siguiente = i;
                break;
            }
        }
        if (siguiente >= 0) {
            reproducir(siguiente);
        } else {
            pedida_repro = false;
            reproducida = -1;
            modo_pleer = false;
            crear_interfaz();
        }
        return;
    }
    if (pedida_repro && estado == AUDIO_ERROR) {
        pedida_repro = false;
        reproducida = -1;
        modo_pleer = false;
        fallo_repro = true;
        crear_interfaz();
        return;
    }
    if (pedida_repro && (audio_archivo_sonando() || audio_en_pausa() || estado == AUDIO_CONECTANDO)) {
        int s, l;
        audio_progreso(&s, &l);
        if (estado == AUDIO_CONECTANDO) {
            texto_tiempo[0] = '\0';
        } else if (l > 0) {
            snprintf(texto_tiempo, sizeof(texto_tiempo), "%02d:%02d / %02d:%02d",
                     s / 60, s % 60, l / 60, l % 60);
        } else {
            snprintf(texto_tiempo, sizeof(texto_tiempo), "%02d:%02d", s / 60, s % 60);
        }
        if (etiqueta_tiempo != NULL) {
            lv_label_set_text(etiqueta_tiempo, texto_tiempo);
            if (barra != NULL && l > 0) {
                lv_bar_set_value(barra, s * 100 / l, LV_ANIM_OFF);
            }
        }
        actualizar_icono_pausa();
        if (modo_pleer) {
            if (et_pleer_tiempo != NULL) {
                lv_label_set_text(et_pleer_tiempo, texto_tiempo);
            }
            if (barra_pleer != NULL) {
                lv_bar_set_value(barra_pleer, l > 0 ? s * 100 / l : 0, LV_ANIM_OFF);
            }
            if (et_pleer_estado != NULL) {
                if (audio_en_pausa()) {
                    lv_label_set_text(et_pleer_estado, TR("Paused", "Пауза"));
                } else if (estado == AUDIO_CONECTANDO) {
                    lv_label_set_text(et_pleer_estado, TR("Reading file...", "Читаю файл…"));
                } else {
                    lv_label_set_text(et_pleer_estado, "");
                }
            }
        }
    }
}

lv_obj_t *pantalla_archivos(void)
{
    pantalla_actual = comun_pantalla();
    lista = NULL;
    panel_pleer = NULL;
    barra = NULL;
    etiqueta_tiempo = NULL;
    icono_pausa = NULL;
    btn_pleer = NULL;
    btn_explorador = NULL;
    btn_play_pleer = NULL;
    icono_pausa_pleer = NULL;
    et_pleer_nombre = NULL;
    et_pleer_tiempo = NULL;
    et_pleer_estado = NULL;
    barra_pleer = NULL;
    slider_volumen = NULL;
    etiqueta_volumen = NULL;
    icono_volumen = NULL;
    fallo_repro = false;
    /* если файл играет или на паузе — открываем окно плеера */
    modo_pleer = audio_archivo_sonando() || audio_en_pausa();
    /* если играет станция или файл давно доигран, старый заказ забываем */
    if (pedida_repro && !audio_archivo_sonando() && !audio_en_pausa() &&
        (audio_estado() == AUDIO_SONANDO || audio_estado() == AUDIO_PARADO)) {
        pedida_repro = false;
        reproducida = -1;
    }

    lv_obj_t *cabecera = comun_cabecera(pantalla_actual, TR("Music", "Музыка"), false, &titulo);
    /* Шапка «как на карте» рисует логотип (глобус) слева, а наша кнопка
     * «назад» ложилась прямо на него. Логотип в плеере не нужен: убираем
     * картинку и сдвигаем заголовок правее, оставив место под стрелку */
    lv_obj_t *logo = lv_obj_get_child(cabecera, 0);
    if (logo != NULL && lv_obj_check_type(logo, &lv_img_class)) {
        lv_obj_del(logo);
    }
    lv_obj_align(titulo, LV_ALIGN_LEFT_MID, 36, 0);
    lv_obj_set_width(titulo, PANTALLA_ANCHO - 36 - 2 * 44);
    lv_obj_t *atras = comun_boton_cabecera(cabecera, LV_SYMBOL_LEFT, al_atras);
    lv_obj_align(atras, LV_ALIGN_LEFT_MID, 0, 0);
    /* перекидные кнопки: плеер ↔ проводник; их видимость правит
     * crear_interfaz() */
    btn_pleer = comun_boton_cabecera(cabecera, LV_SYMBOL_PLAY, al_abrir_pleer);
    lv_obj_align(btn_pleer, LV_ALIGN_RIGHT_MID, -44, 0);
    btn_explorador = comun_boton_cabecera(cabecera, ICONO_CARPETA, al_volver_explorador);
    lv_obj_align(btn_explorador, LV_ALIGN_RIGHT_MID, -44, 0);

    cargar_carpeta();

    vigilante = lv_timer_create(vigilar, 300, NULL);
    lv_obj_add_event_cb(pantalla_actual, al_borrar_pantalla, LV_EVENT_DELETE, NULL);
    return pantalla_actual;
}
