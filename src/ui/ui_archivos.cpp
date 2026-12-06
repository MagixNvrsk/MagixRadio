/**
 * MP3 с карты памяти.
 *
 * Карта FAT32 (порт SD на плате). В списке — папки и mp3-файлы: тап по
 * папке открывает её, тап по файлу включает воспроизведение. Внизу, пока
 * играет файл, — полоса прогресса, время и управление: предыдущий, пауза,
 * следующий и стоп. Когда файл доиграл, включается следующий mp3 этой
 * папки, так что папка играет как сборник.
 *
 * Кнопка «назад» в шапке: из подпапки — на уровень выше, из корня — на
 * карту мира. Сам файл продолжает играть после ухода с экрана; вернуться
 * можно снова через настройки.
 *
 * Интерпретатор экрана работает на карте так же, как остальные экраны:
 * экран пересоздаётся при входе, состояние держится в статике файла.
 */
#include "nav.h"
#include "comun.h"
#include "bateria.h"
#include "hal.h"
#include "idioma.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define MAX_ENTRADAS 60
#define TAM_NOMBRE   72
#define ALTO_PLEER   62   /* нижняя панель: прогресс, время и кнопки */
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

static lv_obj_t *pantalla_actual;
static lv_obj_t *lista;
static lv_obj_t *titulo;             /* надпись в шапке */
static lv_obj_t *panel_pleer;        /* нижняя панель управления */
static lv_obj_t *barra;
static lv_obj_t *etiqueta_tiempo;
static lv_obj_t *icono_pausa;        /* надпись на кнопке паузы */
static lv_timer_t *vigilante;
static int filas_extra;              /* служебные строки сверху списка */
static char texto_tiempo[24];

static void cargar_carpeta(void);
static void crear_interfaz(void);
static void reproducir(int i);
static void actualizar_icono_pausa(void);

/* ---------- Интерфейс ---------- */

static void al_borrar_pantalla(lv_event_t *e)
{
    (void)e;
    if (vigilante != NULL) {
        lv_timer_del(vigilante);
        vigilante = NULL;
    }
    lista = NULL;
    titulo = NULL;
    panel_pleer = NULL;
    barra = NULL;
    etiqueta_tiempo = NULL;
    icono_pausa = NULL;
}

/* Кнопка в шапке: из подпапки — выше, из корня — на карту мира */
static void al_atras(lv_event_t *e)
{
    (void)e;
    if (dir_actual[0] != '\0') {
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
    crear_interfaz();
}

/* Кнопка с иконкой в нижней панели */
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

/* Панель управления снизу: прогресс, время и кнопки */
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

/* Список заново: подсказки, папки и файлы */
static void crear_interfaz(void)
{
    bool con_panel = pedida_repro && audio_archivo_sonando();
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
    lista = comun_lista(pantalla_actual, al_elegir_fila);
    lv_obj_set_height(lista, PANTALLA_ALTO - ALTO_CABECERA - bateria_reserva()
                                - (con_panel ? ALTO_PLEER : 0));

    filas_extra = 0;
    if (fallo_repro) {
        comun_lista_agregar(lista, LV_SYMBOL_WARNING,
                            TR("Could not play that file", "Не удалось воспроизвести файл"), NULL, true);
        filas_extra = 1;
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
    if (con_panel) {
        crear_panel();
    }
}

static void actualizar_icono_pausa(void)
{
    if (icono_pausa != NULL) {
        lv_label_set_text(icono_pausa, audio_en_pausa() ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    }
}

static void reproducir(int i)
{
    char ruta[160];
    hal_sd_ruta(dir_actual, nombres[i], ruta, sizeof(ruta));
    reproducida = i;
    pedida_repro = true;
    fallo_repro = false;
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
            crear_interfaz();
        }
        return;
    }
    if (pedida_repro && estado == AUDIO_ERROR) {
        pedida_repro = false;
        reproducida = -1;
        fallo_repro = true;
        crear_interfaz();
        return;
    }
    if (pedida_repro && audio_archivo_sonando() && etiqueta_tiempo != NULL) {
        int s, l;
        audio_progreso(&s, &l);
        if (l > 0) {
            snprintf(texto_tiempo, sizeof(texto_tiempo), "%02d:%02d/%02d:%02d", s / 60, s % 60, l / 60, l % 60);
            if (barra != NULL) {
                lv_bar_set_value(barra, s * 100 / l, LV_ANIM_OFF);
            }
        } else {
            snprintf(texto_tiempo, sizeof(texto_tiempo), "%02d:%02d", s / 60, s % 60);
        }
        lv_label_set_text(etiqueta_tiempo, texto_tiempo);
        actualizar_icono_pausa();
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
    fallo_repro = false;

    lv_obj_t *cabecera = comun_cabecera(pantalla_actual, TR("Music", "Музыка"), false, &titulo);
    /* Шапка «как на карте» рисует логотип (глобус) слева, а наша кнопка
     * «назад» ложилась прямо на него. Логотип в плеере не нужен: убираем
     * картинку и сдвигаем заголовок правее, оставив место под стрелку */
    lv_obj_t *logo = lv_obj_get_child(cabecera, 0);
    if (logo != NULL && lv_obj_check_type(logo, &lv_img_class)) {
        lv_obj_del(logo);
    }
    lv_obj_align(titulo, LV_ALIGN_LEFT_MID, 36, 0);
    lv_obj_t *atras = comun_boton_cabecera(cabecera, LV_SYMBOL_LEFT, al_atras);
    lv_obj_align(atras, LV_ALIGN_LEFT_MID, 0, 0);

    cargar_carpeta();

    vigilante = lv_timer_create(vigilar, 300, NULL);
    lv_obj_add_event_cb(pantalla_actual, al_borrar_pantalla, LV_EVENT_DELETE, NULL);
    return pantalla_actual;
}
