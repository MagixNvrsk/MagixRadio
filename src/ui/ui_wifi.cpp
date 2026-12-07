/**
 * Выбор Wi-Fi сети на самой радио.
 *
 * Сканирует эфир и показывает список найденных сетей (иконка замка у
 * закрытых, уровень сигнала справа). Тап по открытой сети подключает
 * сразу; по закрытой — просит пароль. Пароли набираются и кириллической
 * раскладкой? нет: латиницей, цифрами и символами; сети со сложными
 * паролями или кириллическим именем всегда можно подключить старым
 * способом — кнопка Wi-Fi в шапке открывает портал с QR-кодом для
 * телефона.
 *
 * Подключённая сеть запоминается и станет сетью по умолчанию.
 */
#include "nav.h"
#include "common.h"
#include "battery.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define ALTO_TECLADO 150
#define MAX_REDES    14
#define SEGUNDOS_ESPERA 20    /* сколько ждать подключения до «не получилось» */
#define SIMBOLO_CANDADO "\xEF\x80\xA3"  /* U+F023, добавлен в build_fonts.py */

typedef struct {
    char ssid[33];      /* байты как они есть: их же передаём WiFi.begin */
    int senal;          /* dBm */
    bool abierta;
} Red;

static Red redes[MAX_REDES];
static int num_redes;
static bool escaneando;
static bool conectando;      /* ждём результат подключения */
static bool fallo;           /* предыдущая попытка не удалась */
static uint32_t inicio_conexion;

static lv_obj_t *pantalla_actual;
static lv_obj_t *lista;
static lv_obj_t *campo;      /* поле пароля (только в режиме ввода) */
static lv_obj_t *teclado;
static lv_timer_t *vigilante;
static bool teclado_visible;
static int filas_estado;     /* сколько служебных строк в начале списка */
static int fila_actualizar = -1; /* точная строка «Сканировать ещё раз» */
static int primera_fila_red = -1; /* первая строка найденной сети */
static char ssid_elegida[33];
static bool elegida_abierta;
static char texto_seguro_ssid[40];  /* ssid, приведённый к нашей шрифтовой карте */
static int motivo_mostrado = -1;    /* причина, уже нарисованная на экране */
static int segundos_mostrados = -1; /* секунды, уже нарисованные на экране */

static void conectar(void);
static void construir_interfaz(void);
static void construir_lista(void);
static void construir_entrada_clave(void);
static void ajustar_alto_lista(void);

static void copiar_bytes(const char *origen, char *destino, size_t n)
{
    if (origen == NULL) origen = "";
    size_t i = 0;
    for (; i + 1 < n && origen[i] != '\0'; i++) destino[i] = origen[i];
    destino[i] = '\0';
}

/* Высота списка: под клавиатуру, если она видна */
static void ajustar_alto_lista(void)
{
    if (lista != NULL) {
        lv_obj_set_height(lista, PANTALLA_ALTO - ALTO_CABECERA - bateria_reserva()
                                   - (teclado_visible ? ALTO_TECLADO : 0));
    }
}

/* ---------- Клавиатура для пароля: латиница, цифры и символы ---------- */

/* Кнопки «abc» и «ABC» LVGL сам понимает: переключают регистр */
static const char *mapa_teclas[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "abc", "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "1#", "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
    " ", LV_SYMBOL_CLOSE, LV_SYMBOL_OK, ""};
static const char *mapa_teclas_bajas[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "ABC", "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "1#", "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, "\n",
    " ", LV_SYMBOL_CLOSE, LV_SYMBOL_OK, ""};
static const lv_btnmatrix_ctrl_t control_teclas[] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    LV_KEYBOARD_CTRL_BTN_FLAGS | 2, 2, 2, 2, 2, 2, 2, 2, LV_BTNMATRIX_CTRL_CHECKED | 3,
    6, LV_KEYBOARD_CTRL_BTN_FLAGS | 2, LV_KEYBOARD_CTRL_BTN_FLAGS | 2};

static const char *mapa_simbolos[] = {
    "1", "2", "3", "4", "5", "6", "\n",
    "7", "8", "9", "0", "-", ".", "\n",
    "@", "#", "$", "%", "&", "*", "\n",
    "(", ")", "_", "+", "=", "?", "\n",
    "!", ";", ":", ",", "/", "'", "\n",
    "ABC", " ", LV_SYMBOL_BACKSPACE, LV_SYMBOL_CLOSE, LV_SYMBOL_OK, ""};
static const lv_btnmatrix_ctrl_t control_simbolos[] = {
    1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1,
    LV_KEYBOARD_CTRL_BTN_FLAGS | 1, 2, LV_BTNMATRIX_CTRL_CHECKED | 1,
    LV_KEYBOARD_CTRL_BTN_FLAGS | 1, LV_KEYBOARD_CTRL_BTN_FLAGS | 1};

static lv_obj_t *crear_teclado(lv_obj_t *pantalla, lv_obj_t *campo_txt, lv_coord_t alto)
{
    lv_obj_t *t = lv_keyboard_create(pantalla);
    lv_obj_set_size(t, PANTALLA_ANCHO, alto);
    /* Над батарейкой, если она есть */
    lv_obj_align(t, LV_ALIGN_BOTTOM_MID, 0, -bateria_reserva());
    lv_obj_set_style_text_font(t, &radio_14, 0);
    lv_obj_set_style_pad_all(t, 2, 0);
    lv_obj_set_style_pad_gap(t, 2, 0);
    lv_keyboard_set_map(t, LV_KEYBOARD_MODE_TEXT_UPPER, mapa_teclas, control_teclas);
    lv_keyboard_set_map(t, LV_KEYBOARD_MODE_TEXT_LOWER, mapa_teclas_bajas, control_teclas);
    lv_keyboard_set_map(t, LV_KEYBOARD_MODE_SPECIAL, mapa_simbolos, control_simbolos);
    lv_keyboard_set_mode(t, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_keyboard_set_textarea(t, campo_txt);
    return t;
}

/* ---------- Подключение и ожидание ---------- */

static void al_elegir_fila(uint16_t fila);
static void al_refrescar(lv_event_t *e);

/* Ищет в списке сканера сеть с этим именем (для пометки «выбрана») */
static void llenar_redes(int n)
{
    num_redes = 0;
    for (int i = 0; i < n && num_redes < MAX_REDES; i++) {
        char ssid[33];
        int senal;
        bool abierta;
        hal_red_scan_red(i, ssid, sizeof(ssid), &senal, &abierta);
        if (ssid[0] == '\0') {
            continue;  /* скрытые сети на радио не подключить: для них портал */
        }
        /* Вставка по убыванию сигнала */
        int pos = num_redes;
        while (pos > 0 && redes[pos - 1].senal < senal) {
            redes[pos] = redes[pos - 1];
            pos--;
        }
        redes[pos].senal = senal;
        redes[pos].abierta = abierta;
        copiar_bytes(ssid, redes[pos].ssid, sizeof(redes[pos].ssid));
        num_redes++;
    }
}

static void construir_entrada_clave(void);

/* Человекочитаемая подсказка по коду разрыва (esp_wifi_types) */
static const char *texto_motivo(int r)
{
    switch (r) {
    case 15:  /* FOURWAY_HANDSHAKE_TIMEOUT */
        return TR("Password seems wrong", "Похоже, пароль неверный");
    case 2:   /* AUTH_EXPIRE */
    case 204: /* HANDSHAKE_TIMEOUT */
        return TR("Network did not answer. Check the password", "Сеть не ответила. Проверьте пароль");
    case 202: /* NO_AP_FOUND */
        return TR("Not found. Radio sees only 2.4 GHz", "Сеть не найдена. Плата видит только 2,4 ГГц");
    case 201: /* CONNECTION_FAIL */
    case 203: /* ASSOC_FAIL */
        return TR("Could not link. Weak signal?", "Связь не удалась. Слабый сигнал?");
    case 208: /* ASSOC_COMEBACK_TIME_TOO_LONG */
        return TR("Router asks to wait. Reboot it", "Роутер просит подождать. Перезагрузите его");
    default:
        return NULL;
    }
}

static void conectar(void)
{
    const char *clave = elegida_abierta ? "" : lv_textarea_get_text(campo);
    conectando = true;
    fallo = false;
    inicio_conexion = hal_millis();
    motivo_mostrado = -1;
    hal_red_conectar(ssid_elegida, clave);
    /* Поле больше не нужно: убрать его, иначе construir_interfaz считал,
     * что мы всё ещё в режиме пароля, и пересоздавал клавиатуру с пустым
     * полем — попытка шла в фоне, а на экране «ничего не происходило» */
    if (campo != NULL) {
        lv_obj_del(campo);
        campo = NULL;
    }
    construir_interfaz();
}

static void al_teclado(lv_event_t *e)
{
    lv_event_code_t codigo = lv_event_get_code(e);
    if (codigo == LV_EVENT_READY) {
        conectar();
    } else if (codigo == LV_EVENT_CANCEL) {
        /* ✕ у поля: вернуться к списку сетей */
        if (campo != NULL) {
            lv_obj_del(campo);
            campo = NULL;
        }
        teclado = NULL;
        construir_interfaz();
    }
}

/* Режим ввода пароля: поле в шапке, имя сети снизу, клавиатура внизу */
static void construir_entrada_clave(void)
{
    if (lista != NULL) {
        lv_obj_del(lista);
        lista = NULL;
    }
    if (teclado != NULL) {
        lv_obj_del(teclado);
        teclado = NULL;
    }
    teclado_visible = true;

    snprintf(texto_seguro_ssid, sizeof(texto_seguro_ssid), "%s", ssid_elegida);
    comun_texto_seguro(ssid_elegida, texto_seguro_ssid, sizeof(texto_seguro_ssid));

    campo = lv_textarea_create(pantalla_actual);
    lv_textarea_set_one_line(campo, true);
    lv_textarea_set_password_mode(campo, true);
    lv_textarea_set_max_length(campo, 32);
    lv_textarea_set_placeholder_text(campo, TR("Password", "Пароль"));
    lv_obj_set_size(campo, PANTALLA_ANCHO - 16, 30);
    lv_obj_set_pos(campo, 8, ALTO_CABECERA + 6);
    lv_obj_set_style_text_font(campo, &radio_14, 0);
    lv_obj_set_style_pad_ver(campo, 4, 0);
    lv_obj_set_style_bg_color(campo, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_set_style_radius(campo, 8, 0);
    lv_obj_add_event_cb(campo, al_teclado, LV_EVENT_CLICKED, NULL);
    lv_obj_add_state(campo, LV_STATE_FOCUSED);

    lv_obj_t *nombre = lv_label_create(pantalla_actual);
    char texto[64];
    snprintf(texto, sizeof(texto), TR("Password for «%s»", "Пароль для «%s»"), texto_seguro_ssid);
    lv_label_set_text(nombre, texto);
    lv_label_set_long_mode(nombre, LV_LABEL_LONG_DOT);
    lv_obj_set_width(nombre, PANTALLA_ANCHO - 16);
    lv_obj_set_pos(nombre, 8, ALTO_CABECERA + 42);
    lv_obj_set_style_text_font(nombre, &radio_14, 0);
    lv_obj_set_style_text_color(nombre, lv_color_hex(COLOR_SECUNDARIO), 0);

    teclado = crear_teclado(pantalla_actual, campo, ALTO_TECLADO);
    lv_obj_add_event_cb(teclado, al_teclado, LV_EVENT_ALL, NULL);
}

/* Список сетей (и служебные строки состояния) */
static void construir_lista(void)
{
    filas_estado = 0;
    fila_actualizar = -1;
    primera_fila_red = -1;
    if (campo != NULL) {
        lv_obj_del(campo);
        campo = NULL;
    }
    if (teclado != NULL) {
        lv_obj_del(teclado);
        teclado = NULL;
    }
    teclado_visible = false;
    if (lista != NULL) {
        lv_obj_del(lista);
        lista = NULL;
    }
    lista = comun_lista(pantalla_actual, al_elegir_fila);
    ajustar_alto_lista();

    /* QR — отдельное действие пользователя, всегда первая строка списка.
     * Сам экран QR никогда не открывается автоматически при потере Wi-Fi. */
    comun_lista_agregar(lista, "QR", TR("Show QR code / connect by phone", "QR-код: подключить телефон"), NULL, false);
    filas_estado = 1;

    if (conectando) {
        comun_texto_seguro(ssid_elegida, texto_seguro_ssid, sizeof(texto_seguro_ssid));
        int segundos = (int)((hal_millis() - inicio_conexion) / 1000UL);
        char texto[72];
        snprintf(texto, sizeof(texto), TR("Connecting to «%s»... %d s", "Подключаемся к «%s»... %d с"),
                 texto_seguro_ssid, segundos);
        comun_lista_agregar(lista, LV_SYMBOL_WIFI, texto, NULL, true);
        filas_estado++;
        int motivo = hal_red_motivo_fallo();
        if (motivo != 0) {
            char fila2[96];
            const char *pista = texto_motivo(motivo);
            if (pista != NULL) {
                snprintf(fila2, sizeof(fila2), "%s (код %d)", pista, motivo);
            } else {
                snprintf(fila2, sizeof(fila2), TR("Failed, code %d", "Не подключилось (код %d)"), motivo);
            }
            comun_lista_agregar(lista, LV_SYMBOL_CLOSE, fila2, NULL, true);
            filas_estado++;
        }
        return;
    }
    if (fallo) {
        comun_lista_agregar(lista, LV_SYMBOL_CLOSE,
                            TR("Failed. The radio keeps trying", "Не получилось. Радио продолжает пробовать"), NULL, true);
        filas_estado++;
        int motivo = hal_red_motivo_fallo();
        if (motivo != 0) {
            char fila2[96];
            const char *pista = texto_motivo(motivo);
            if (pista != NULL) {
                snprintf(fila2, sizeof(fila2), "%s (код %d)", pista, motivo);
            } else {
                snprintf(fila2, sizeof(fila2), TR("Failed, code %d", "Не подключилось (код %d)"), motivo);
            }
            comun_lista_agregar(lista, LV_SYMBOL_CLOSE, fila2, NULL, true);
            filas_estado++;
        }
    } else if (escaneando) {
        comun_lista_agregar(lista, LV_SYMBOL_WIFI, TR("Scanning...", "Ищем сети..."), NULL, true);
        filas_estado++;
    } else if (num_redes == 0) {
        comun_lista_agregar(lista, LV_SYMBOL_WIFI, TR("No networks found", "Сети не найдены"), NULL, true);
        filas_estado++;
    }
    fila_actualizar = filas_estado;
    comun_lista_agregar(lista, LV_SYMBOL_REFRESH, TR("Scan again", "Сканировать ещё раз"), NULL, false);
    filas_estado++;
    primera_fila_red = filas_estado;
    for (int i = 0; i < num_redes; i++) {
        char fila[40];
        comun_texto_seguro(redes[i].ssid, fila, sizeof(fila));
        char nota[20];
        snprintf(nota, sizeof(nota), "%d dBm", redes[i].senal);
        comun_lista_agregar(lista, redes[i].abierta ? LV_SYMBOL_WIFI : SIMBOLO_CANDADO,
                            fila, nota, false);
    }
}

static void construir_interfaz(void)
{
    if (campo != NULL) {
        construir_entrada_clave();  /* уже в режиме пароля: оставить как есть */
        return;
    }
    construir_lista();
}

static void vigilar(lv_timer_t *t)
{
    (void)t;
    if (escaneando) {
        int r = hal_red_scan_resultado();
        if (r >= 0) {
            escaneando = false;
            llenar_redes(r);
            construir_lista();
        }
        return;
    }
    if (conectando) {
        EstadoRed estado = hal_red_estado();
        if (estado == RED_CONECTADA) {
            conectando = false;
            nav_atras();  /* подключились: вернуться к радио */
        } else if (estado == RED_PORTAL) {
            conectando = false;
            fallo = true;
            construir_lista();  /* портал открывается только по явному выбору QR */
        } else if (hal_millis() - inicio_conexion > SEGUNDOS_ESPERA * 1000UL) {
            conectando = false;
            fallo = true;
            construir_lista();
        } else {
            /* Раз в секунду обновлять счётчик: видно, что попытка идёт */
            int segundos = (int)((hal_millis() - inicio_conexion) / 1000UL);
            if (segundos != segundos_mostrados) {
                segundos_mostrados = segundos;
                construir_lista();
            }
        }
    } else if (fallo && hal_red_motivo_fallo() != motivo_mostrado) {
        motivo_mostrado = hal_red_motivo_fallo();
        construir_lista();  /* причина изменилась: показать новую */
    }
}

static void al_elegir_fila(uint16_t fila)
{
    if (conectando || escaneando) {
        return;
    }
    if (fila == 0) {
        hal_red_configurar();
        nav_atras();
        return;
    }
    if ((int)fila == fila_actualizar) {
        al_refrescar(NULL);
        return;
    }
    int red = (int)fila - primera_fila_red;
    if (red < 0 || red >= num_redes) return;
    Red *r = &redes[red];
    copiar_bytes(r->ssid, ssid_elegida, sizeof(ssid_elegida));
    elegida_abierta = r->abierta;
    if (r->abierta) {
        conectar();
    } else {
        construir_entrada_clave();
    }
}

static void al_refrescar(lv_event_t *e)
{
    (void)e;
    if (escaneando || conectando) {
        return;
    }
    fallo = false;
    escaneando = true;
    hal_red_scan();
    construir_lista();
}

/* При удалении экрана убрать таймер */
static void al_borrar_pantalla(lv_event_t *e)
{
    (void)e;
    if (vigilante != NULL) {
        lv_timer_del(vigilante);
        vigilante = NULL;
    }
    lista = NULL;  /* список удаляется вместе с экраном */
    campo = NULL;
    teclado = NULL;
}

lv_obj_t *pantalla_red(void)
{
    pantalla_actual = comun_pantalla();
    lista = NULL;
    campo = NULL;
    teclado = NULL;
    num_redes = 0;
    conectando = false;
    fallo = false;
    motivo_mostrado = -1;
    segundos_mostrados = -1;
    teclado_visible = false;
    ssid_elegida[0] = '\0';

    comun_cabecera(pantalla_actual, TR("Wi-Fi", "Wi-Fi"), true, NULL);

    escaneando = true;
    hal_red_scan();
    construir_lista();

    vigilante = lv_timer_create(vigilar, 400, NULL);
    lv_obj_add_event_cb(pantalla_actual, al_borrar_pantalla, LV_EVENT_DELETE, NULL);
    return pantalla_actual;
}
