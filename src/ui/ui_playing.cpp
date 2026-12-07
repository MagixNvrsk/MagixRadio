/**
 * Pantalla «Reproduciendo»: emisora, país, título de la canción,
 * reproducir/parar, favorito y volumen.
 *
 * Robustez: un vigilante consulta cada medio segundo el estado del audio.
 * Si la emisora no arranca o se corta, avisa y vuelve a la lista; en modo
 * aleatorio, salta a otra emisora al azar.
 */
#include "nav.h"
#include "data.h"
#include "common.h"
#include "battery.h"
#include "settings.h"
#include "alarms.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define PERIODO_VIGILANTE 500   /* ms entre comprobaciones */
#define TIEMPO_AVISO      2500  /* ms que se ve el aviso de error */
#define TIEMPO_SALTO      1500  /* ms antes de saltar a otra aleatoria */
#define PERIODO_HORA      5000  /* ms entre repasos de la hora local */

static lv_obj_t *titulo_cabecera;
static lv_obj_t *etiqueta_nombre;
static lv_obj_t *etiqueta_pais;
static lv_obj_t *etiqueta_detalle;
static lv_obj_t *etiqueta_estado;
static lv_obj_t *icono_boton;
static lv_obj_t *icono_favorito;
static lv_obj_t *etiqueta_volumen;
static lv_obj_t *icono_volumen;    /* altavoz o «DAC», a la izquierda de la barra */
static lv_obj_t *barra_volumen;    /* barra deslizante del volumen */
static lv_coord_t volumen_reserva; /* ancho de iconos de la esquina al colocar */
static lv_obj_t *icono_dormir;
static lv_obj_t *base_espectro;
static lv_timer_t *vigilante;
static lv_timer_t *temporizador_espectro;
#define NUM_BARRAS_ESPECTRO 35
static lv_obj_t *barras_espectro[NUM_BARRAS_ESPECTRO];
static uint8_t nivel_espectro[NUM_BARRAS_ESPECTRO];
static uint8_t envolvente_espectro;
static lv_timer_t *temporizador_aviso;
static bool llego_a_sonar;  /* para distinguir «no arrancó» de «se cortó» */

/* Список станций страны текущей станции — для кнопок «предыдущая/следующая» */
static ListaEmisoras pais_lista;
static int pais_pos;
static char ultimo_estado[160];
static uint32_t hora_mirada_ms;

/* Cambia el texto de estado solo si es distinto (evita reiniciar el desplazamiento) */
static void mostrar_estado(const char *texto, uint32_t color)
{
    if (strcmp(ultimo_estado, texto) != 0) {
        strncpy(ultimo_estado, texto, sizeof(ultimo_estado) - 1);
        lv_label_set_text(etiqueta_estado, texto);
    }
    lv_obj_set_style_text_color(etiqueta_estado, lv_color_hex(color), 0);
}

/* «Sonando», o «Sonando por el DAC» si el sonido va al DAC externo (el
 * altavoz se queda en silencio y conviene que se note) */
static const char *texto_sonando(void)
{
    return ajustes.salida_externa ? TR("Playing on the DAC", "Звук через DAC") : TR("Playing", "Играет");
}

static void pintar_favorito(void)
{
    if (icono_favorito == NULL) return;
    bool es = ajustes_es_favorito(nav.emisora.url);
    lv_obj_set_style_text_color(icono_favorito, lv_color_hex(es ? COLOR_ACENTO : COLOR_SECUNDARIO), 0);
}

/* Hora local (de la capital, en los países con varias zonas), códec y kbps */
static void pintar_detalle(void)
{
    char calidad[32], texto[72];
    const char *codec = nav.emisora.codec[0] != '\\0' ? nav.emisora.codec : "Audio";
    if (nav.emisora.bitrate > 0) {
        snprintf(calidad, sizeof(calidad), "%s · %d kbps", codec, nav.emisora.bitrate);
    } else {
        snprintf(calidad, sizeof(calidad), "%s", codec);
    }
    const char *regla = datos_zona_pais(nav.pais.codigo);
    int hora, minuto;
    if (regla != NULL && hal_hora_en(regla, &hora, &minuto)) {
        snprintf(texto, sizeof(texto), "%02d:%02d · %s", hora, minuto, calidad);
    } else {
        snprintf(texto, sizeof(texto), "%s", calidad);
    }
    if (strcmp(lv_label_get_text(etiqueta_detalle), texto) != 0) {
        lv_label_set_text(etiqueta_detalle, texto);  /* si no, reiniciaría el desplazamiento */
    }
    hora_mirada_ms = hal_millis();
}

/* Rellena los textos con la emisora de nav (al entrar o al saltar a otra) */
static void pintar_emisora(void)
{
    if (nav.emisora.url[0] == '\0') {
        lv_label_set_text(etiqueta_nombre, TR("No station selected", "Станция не выбрана"));
        lv_label_set_text(etiqueta_pais, TR("Choose a country with Browse", "Выберите страну через обзор"));
        lv_label_set_text(etiqueta_detalle, "");
        lv_label_set_text(etiqueta_estado, "");
        if (icono_favorito != NULL) lv_obj_add_flag(icono_favorito, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (icono_favorito != NULL) lv_obj_clear_flag(icono_favorito, LV_OBJ_FLAG_HIDDEN);
    Pais pais;
    bool es_pais = strcmp(nav.pais.codigo, "MI") != 0 && datos_buscar_pais(nav.pais.codigo, &pais);
    if (es_pais && strcmp(pais.nombre, nav.pais.nombre) != 0) {
        strncpy(nav.pais.nombre, pais.nombre, sizeof(nav.pais.nombre) - 1);
        nav.pais.nombre[sizeof(nav.pais.nombre) - 1] = '\0';
    }
    es_pais = es_pais && datos_region_de_pais(&nav.indice, nav.pais.codigo) != NULL;
    lv_label_set_text(etiqueta_pais, nav.pais.nombre);
    if (es_pais) lv_obj_add_flag(etiqueta_pais, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_clear_flag(etiqueta_pais, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(etiqueta_nombre, nav.emisora.nombre);
    pintar_detalle();
    pintar_favorito();
}

static void al_tocar_pais(lv_event_t *e)
{
    (void)e;
    nav_ir_al_pais();
}

/* Список станций страны текущей станции (для «Мои станции» — их список);
 * заодно запоминаем позицию играющей. Без списка кнопки не создаются. */
static void cargar_lista_pais(void)
{
    datos_liberar_emisoras(&pais_lista);
    pais_pos = -1;
    if (strcmp(nav.pais.codigo, "MI") == 0) {
        if (!datos_cargar_mis_emisoras(&pais_lista) || pais_lista.num == 0) {
            datos_liberar_emisoras(&pais_lista);
            return;
        }
    } else if (!datos_cargar_emisoras(nav.pais.codigo, &pais_lista) || pais_lista.num == 0) {
        datos_liberar_emisoras(&pais_lista);
        return;
    }
    for (uint16_t i = 0; i < pais_lista.num; i++) {
        if (strcmp(pais_lista.emisoras[i].url, nav.emisora.url) == 0) {
            pais_pos = i;
            break;
        }
    }
}

/* Включить станцию по позиции в списке страны; по кругу, как в сборнике */
static void empezar(void);
static void cambiar_emisora(int pos)
{
    if (pais_lista.num == 0) {
        return;
    }
    if (pos >= pais_lista.num) {
        pos = 0;
    }
    if (pos < 0) {
        pos = pais_lista.num - 1;
    }
    nav.emisora = pais_lista.emisoras[pos];
    pais_pos = pos;
    pintar_emisora();
    empezar();
}

static void al_anterior(lv_event_t *e)
{
    (void)e;
    if (temporizador_aviso != NULL) {
        lv_timer_del(temporizador_aviso);
        temporizador_aviso = NULL;
    }
    cambiar_emisora(pais_pos - 1);
}

static void al_siguiente_btn(lv_event_t *e)
{
    (void)e;
    if (temporizador_aviso != NULL) {
        lv_timer_del(temporizador_aviso);
        temporizador_aviso = NULL;
    }
    cambiar_emisora(pais_pos + 1);
}

static void empezar(void)
{
    nav_reproducir();
    llego_a_sonar = false;
    lv_label_set_text(icono_boton, LV_SYMBOL_STOP);
    mostrar_estado(TR("Connecting...", "Соединение..."), COLOR_SECUNDARIO);
}

static void parar(void)
{
    audio_parar();
    ajustes_recordar_parada();  /* parada a propósito: que no vuelva a sonar sola */
    nav.hay_sonando = false;
    lv_label_set_text(icono_boton, LV_SYMBOL_PLAY);
    mostrar_estado(TR("Stopped", "Остановлено"), COLOR_SECUNDARIO);
}

static void siguiente_aleatoria(void)
{
    if (datos_emisora_aleatoria(&nav.emisora, &nav.pais)) {
        pintar_emisora();
        empezar();
    }
}

static void al_acabar_aviso(lv_timer_t *t)
{
    (void)t;
    temporizador_aviso = NULL;
    if (nav.aleatoria) {
        siguiente_aleatoria();
    } else {
        nav_atras();
    }
}

/* Botón del temporizador: «Zz» o los minutos que quedan */
static void pintar_dormir(void)
{
    if (icono_dormir == NULL) return;

    int resto = alarmas_dormir_restante();
    if (resto == 0) {
        lv_label_set_text(icono_dormir, "Zz");
    } else {
        lv_label_set_text_fmt(icono_dormir, "%d min", resto);
    }
    lv_obj_set_style_text_color(icono_dormir, lv_color_hex(resto == 0 ? COLOR_SECUNDARIO : COLOR_ACENTO), 0);
}

static void al_pulsar_dormir(lv_event_t *e)
{
    (void)e;
    alarmas_dormir_cambiar();
    pintar_dormir();
}

static void vigilar(lv_timer_t *t)
{
    (void)t;
    pintar_dormir();
    if (hal_millis() - hora_mirada_ms >= PERIODO_HORA) {
        pintar_detalle();
    }
    if (!nav.hay_sonando || temporizador_aviso != NULL) {
        return;
    }
    switch (audio_estado()) {
    case AUDIO_SONANDO: {
        llego_a_sonar = true;
        /* Si la emisora envía el título de la canción, se muestra */
        char titulo[140], texto[160];
        comun_texto_seguro(audio_titulo(), titulo, sizeof(titulo));
        if (titulo[0] != '\0') {
            snprintf(texto, sizeof(texto), LV_SYMBOL_AUDIO "  %s", titulo);
            mostrar_estado(texto, COLOR_ACENTO);
        } else {
            mostrar_estado(texto_sonando(), COLOR_ACENTO);
        }
        break;
    }
    case AUDIO_CONECTANDO:
        mostrar_estado(TR("Connecting...", "Соединение..."), COLOR_SECUNDARIO);
        break;
    case AUDIO_ERROR:
    case AUDIO_PARADO:
        /* Solo cuenta si no arrancó con la WiFi bien: una caída de la red o un
         * corte a mitad de canción no dicen nada de la emisora */
        if (!llego_a_sonar && audio_estado() == AUDIO_ERROR && hal_red_estado() == RED_CONECTADA) {
            ajustes_anotar_fallo(nav.emisora.url);
        }
        /* La emisora no arrancó o se cortó: avisar y volver (o saltar) */
        audio_parar();
        nav.hay_sonando = false;
        lv_label_set_text(icono_boton, LV_SYMBOL_PLAY);
        if (nav.aleatoria) {
            mostrar_estado(TR("Not responding: finding another...", "Не отвечает: ищем другую..."), COLOR_ERROR);
        } else {
            mostrar_estado(llego_a_sonar ? TR("The station dropped", "Станция прервалась")
                                         : TR("This station could not be played", "Не удалось воспроизвести станцию"),
                           COLOR_ERROR);
        }
        printf("Fallo: %s\n", nav.emisora.nombre);
        temporizador_aviso = lv_timer_create(al_acabar_aviso, nav.aleatoria ? TIEMPO_SALTO : TIEMPO_AVISO, NULL);
        lv_timer_set_repeat_count(temporizador_aviso, 1);
        break;
    }
}

static void al_pulsar_stop(lv_event_t *e)
{
    (void)e;
    parar();
}

static void al_pulsar_obzor(lv_event_t *e)
{
    (void)e;
    if (nav.pais.codigo[0] == 0) {
        /* Пока страна не выбрана — открыть карту мира. */
        nav_ir(PANT_MUNDO);
    } else if (strcmp(nav.pais.codigo, "MI") == 0) {
        /* Для режима «Мои станции» открываем именно его список. */
        nav_ir(PANT_MIS_EMISORAS);
    } else {
        /* Кнопка обзора в плеере должна вести прямо к списку уже выбранной
         * страны, не возвращая пользователя на карту регионов и стран. */
        nav_ir(PANT_EMISORAS);
    }
}

static void al_pulsar_boton(lv_event_t *e)
{
    (void)e;
    if (nav.emisora.url[0] == '\0') {
        al_pulsar_obzor(NULL);
        return;
    }
    if (nav.hay_sonando) {
        parar();
    } else {
        empezar();
    }
}

static void al_pulsar_otra(lv_event_t *e)
{
    (void)e;
    if (temporizador_aviso != NULL) {
        lv_timer_del(temporizador_aviso);
        temporizador_aviso = NULL;
    }
    siguiente_aleatoria();
}

static void al_pulsar_favorito(lv_event_t *e)
{
    (void)e;
    bool ahora = ajustes_alternar_favorito(&nav.emisora, &nav.pais);
    pintar_favorito();
    if (!ahora && ajustes.num_favoritos >= MAX_FAVORITOS && !ajustes_es_favorito(nav.emisora.url)) {
        mostrar_estado(TR("You already have 20 favorites: remove one", "Уже 20 избранных: уберите один"), COLOR_ERROR);
    }
}

static void al_mover_volumen(lv_event_t *e)
{
    lv_obj_t *barra = lv_event_get_target(e);
    ajustes.volumen = (uint8_t)lv_slider_get_value(barra);
    lv_label_set_text_fmt(etiqueta_volumen, "%d", ajustes.volumen);
    /* El volumen se aplica y se guarda al soltar (en el PC reinicia ffplay) */
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        audio_volumen(ajustes.volumen);
        ajustes_guardar();
    }
}

/* La fila inferior queda reservada para volumen y temporizador. */
static void colocar_volumen(void)
{
    /* Широкий регулятор на всю доступную ширину; таймер убран с экрана. */
    lv_obj_set_pos(icono_volumen, 36, 212);
    lv_obj_set_pos(barra_volumen, 64, 220);
    lv_obj_set_width(barra_volumen, PANTALLA_ANCHO - 142);
    lv_obj_set_pos(etiqueta_volumen, PANTALLA_ANCHO - 70, 212);
}

static void al_borrar(lv_event_t *e)
{
    (void)e;
    lv_timer_del(vigilante);
    if (temporizador_espectro != NULL) {
        lv_timer_del(temporizador_espectro);
        temporizador_espectro = NULL;
    }
    vigilante = NULL;
    if (temporizador_aviso != NULL) {
        lv_timer_del(temporizador_aviso);
        temporizador_aviso = NULL;
    }
    /* Que no nos llamen con la pantalla borrada; pero solo si sigue siendo
     * el nuestro: la pantalla que nos sustituye ya puso el suyo */
    bateria_al_cambiar_quitar(colocar_volumen);
    datos_liberar_emisoras(&pais_lista);
}

/* Analizador continuo: envolvente global con ataque rápido y caída lenta.
 * La señal se suaviza antes de repartirla entre barras; no hay parpadeo
 * por ruido instantáneo ni cambios innecesarios de geometría en LVGL. */
static void actualizar_espectro(lv_timer_t *t)
{
    (void)t;
    uint8_t muestra = audio_nivel();
    if (muestra < 3) muestra = 0;

    if (muestra > envolvente_espectro) {
        envolvente_espectro = (uint8_t)((envolvente_espectro * 5 + muestra * 5) / 10);
    } else {
        envolvente_espectro = (uint8_t)((envolvente_espectro * 9 + muestra) / 10);
    }

    for (int i = 0; i < NUM_BARRAS_ESPECTRO; i++) {
        /* Perfil suave para que el analizador tenga movimiento, no un bloque plano. */
        int perfil = 66 + ((i * 13 + 9) % 31);
        int objetivo = (envolvente_espectro * perfil) / 100;
        if (objetivo > nivel_espectro[i]) {
            nivel_espectro[i] = (uint8_t)((nivel_espectro[i] * 3 + objetivo * 7) / 10);
        } else {
            nivel_espectro[i] = (uint8_t)((nivel_espectro[i] * 9 + objetivo) / 10);
        }
        int alto = 3 + (nivel_espectro[i] * 20) / 255;
        int y = 156 - alto;
        if (lv_obj_get_height(barras_espectro[i]) != alto) {
            lv_obj_set_height(barras_espectro[i], alto);
            lv_obj_set_y(barras_espectro[i], y);
        }
    }
}

static void crear_espectro(lv_obj_t *pantalla)
{
    /* 35 столбцов занимают почти всю ширину экрана. */
    const int ancho = 5, paso = 8;
    const int x0 = (PANTALLA_ANCHO - (NUM_BARRAS_ESPECTRO * paso - 3)) / 2;

    base_espectro = lv_obj_create(pantalla);
    lv_obj_remove_style_all(base_espectro);
    lv_obj_set_size(base_espectro, PANTALLA_ANCHO - 32, 1);
    lv_obj_set_pos(base_espectro, 16, 156);
    lv_obj_set_style_bg_color(base_espectro, lv_color_hex(COLOR_LINEA), 0);
    lv_obj_set_style_bg_opa(base_espectro, LV_OPA_COVER, 0);
    lv_obj_clear_flag(base_espectro, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < NUM_BARRAS_ESPECTRO; i++) {
        barras_espectro[i] = lv_obj_create(pantalla);
        lv_obj_remove_style_all(barras_espectro[i]);
        lv_obj_set_size(barras_espectro[i], ancho, 3);
        lv_obj_set_pos(barras_espectro[i], x0 + i * paso, 153);
        lv_obj_set_style_radius(barras_espectro[i], 2, 0);
        lv_obj_set_style_bg_opa(barras_espectro[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(barras_espectro[i],
            lv_color_hex(i < 4 || i > NUM_BARRAS_ESPECTRO - 5 ? 0x087AAB : COLOR_ACENTO), 0);
        lv_obj_clear_flag(barras_espectro[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        nivel_espectro[i] = 0;
    }
    envolvente_espectro = 0;
    temporizador_espectro = lv_timer_create(actualizar_espectro, 55, NULL);
}

/* Etiqueta de una línea que se desplaza si no cabe */
static lv_obj_t *crear_texto(lv_obj_t *padre, const lv_font_t *fuente, uint32_t color, int y)
{
    lv_obj_t *etiqueta = lv_label_create(padre);
    lv_label_set_long_mode(etiqueta, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(etiqueta, PANTALLA_ANCHO - 24);
    lv_obj_set_style_text_font(etiqueta, fuente, 0);
    lv_obj_set_style_text_color(etiqueta, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(etiqueta, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(etiqueta, LV_ALIGN_TOP_MID, 0, y);
    return etiqueta;
}

/* Botón redondo con un símbolo; se encoge un poco al pulsarlo */
static lv_obj_t *crear_boton_redondo(lv_obj_t *padre, int ancho, int alto, uint32_t color,
                                     const lv_font_t *fuente, lv_event_cb_t accion, lv_obj_t **icono)
{
    lv_obj_t *boton = lv_btn_create(padre);
    lv_obj_set_size(boton, ancho, alto);
    lv_obj_set_style_radius(boton, alto / 2, 0);
    lv_obj_set_style_bg_color(boton, lv_color_hex(color), 0);
    lv_obj_set_style_transform_width(boton, -3, LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(boton, -3, LV_STATE_PRESSED);
    lv_obj_add_event_cb(boton, accion, LV_EVENT_CLICKED, NULL);
    *icono = lv_label_create(boton);
    lv_obj_set_style_text_font(*icono, fuente, 0);
    lv_obj_set_style_text_color(*icono, lv_color_hex(COLOR_FONDO), 0);
    lv_obj_center(*icono);
    return boton;
}

lv_obj_t *pantalla_sonando(void)
{
    lv_obj_t *pantalla = comun_pantalla();
    lv_obj_add_event_cb(pantalla, al_borrar, LV_EVENT_DELETE, NULL);

    /* Верхняя панель. Радио-арт убран: текст станции занимает всю ширину. */
    lv_obj_t *cabecera = comun_cabecera(pantalla, TR("Radio", "Радио"), true, &titulo_cabecera);
    lv_obj_set_style_text_color(titulo_cabecera, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_style_text_align(titulo_cabecera, LV_TEXT_ALIGN_LEFT, 0);

    lv_obj_t *live = lv_label_create(pantalla);
    lv_label_set_text(live, LV_SYMBOL_OK " LIVE");
    lv_obj_set_style_text_font(live, &radio_14, 0);
    lv_obj_set_style_text_color(live, lv_color_hex(COLOR_VERDE), 0);
    lv_obj_set_pos(live, 12, 36);

    etiqueta_nombre = lv_label_create(pantalla);
    lv_label_set_long_mode(etiqueta_nombre, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(etiqueta_nombre, PANTALLA_ANCHO - 24);
    lv_obj_set_style_text_font(etiqueta_nombre, &radio_20, 0);
    lv_obj_set_style_text_color(etiqueta_nombre, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_style_text_align(etiqueta_nombre, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_pos(etiqueta_nombre, 12, 55);

    etiqueta_pais = lv_label_create(pantalla);
    lv_label_set_long_mode(etiqueta_pais, LV_LABEL_LONG_DOT);
    lv_obj_set_width(etiqueta_pais, PANTALLA_ANCHO - 24);
    lv_obj_set_style_text_font(etiqueta_pais, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta_pais, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_pos(etiqueta_pais, 12, 82);
    lv_obj_add_event_cb(etiqueta_pais, al_tocar_pais, LV_EVENT_CLICKED, NULL);

    etiqueta_detalle = lv_label_create(pantalla);
    lv_label_set_long_mode(etiqueta_detalle, LV_LABEL_LONG_DOT);
    /* Справа от LIVE: местное время, тип потока и битрейт в одной строке. */
    lv_obj_set_width(etiqueta_detalle, PANTALLA_ANCHO - 94);
    lv_obj_set_style_text_font(etiqueta_detalle, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta_detalle, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_pos(etiqueta_detalle, 86, 36);

    etiqueta_estado = lv_label_create(pantalla);
    lv_label_set_long_mode(etiqueta_estado, LV_LABEL_LONG_DOT);
    lv_obj_set_width(etiqueta_estado, PANTALLA_ANCHO - 24);
    lv_obj_set_style_text_font(etiqueta_estado, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta_estado, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_pos(etiqueta_estado, 12, 120);
    ultimo_estado[0] = '\0';

    /* Широкий анализатор располагается между информацией и кнопками. */
    crear_espectro(pantalla);

    /* Shared transport row: sleep, previous, play/pause, next, stop, browse. */
    cargar_lista_pais();
    lv_obj_t *ico_dormir, *ico_prev, *ico_main, *ico_next, *ico_stop, *ico_browse;
    lv_obj_t *dormir = crear_boton_redondo(pantalla, 36, 34, COLOR_LINEA, &radio_14, al_pulsar_dormir, &ico_dormir);
    icono_dormir = ico_dormir;
    lv_obj_set_pos(dormir, 16, 158);
    pintar_dormir();
    lv_obj_t *prev = crear_boton_redondo(pantalla, 36, 34, COLOR_LINEA, &radio_20, al_anterior, &ico_prev);
    lv_label_set_text(ico_prev, LV_SYMBOL_PREV);
    lv_obj_set_style_text_color(ico_prev, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_pos(prev, 66, 158);
    lv_obj_t *principal = crear_boton_redondo(pantalla, 36, 34, COLOR_ACENTO, &radio_20, al_pulsar_boton, &ico_main);
    lv_obj_set_pos(principal, 116, 158);
    icono_boton = ico_main;
    lv_obj_t *siguiente = crear_boton_redondo(pantalla, 36, 34, COLOR_LINEA, &radio_20, al_siguiente_btn, &ico_next);
    lv_label_set_text(ico_next, LV_SYMBOL_NEXT);
    lv_obj_set_style_text_color(ico_next, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_pos(siguiente, 166, 158);
    lv_obj_t *stop = crear_boton_redondo(pantalla, 36, 34, COLOR_LINEA, &radio_20, al_pulsar_stop, &ico_stop);
    lv_label_set_text(ico_stop, LV_SYMBOL_STOP);
    lv_obj_set_style_text_color(ico_stop, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_pos(stop, 216, 158);
    lv_obj_t *browse = crear_boton_redondo(pantalla, 36, 34, COLOR_LINEA, &radio_20, al_pulsar_obzor, &ico_browse);
    lv_label_set_text(ico_browse, LV_SYMBOL_DIRECTORY);
    lv_obj_set_style_text_color(ico_browse, lv_color_hex(COLOR_TEXTO), 0);
    lv_obj_set_pos(browse, 266, 158);
    /* Громкость и таймер — отдельная нижняя панель. */
    icono_volumen = lv_label_create(pantalla);
    if (ajustes.salida_externa) {
        lv_label_set_text(icono_volumen, "DAC");
        lv_obj_set_style_text_font(icono_volumen, &radio_14, 0);
        lv_obj_set_style_text_color(icono_volumen, lv_color_hex(COLOR_ACENTO), 0);
    } else {
        lv_label_set_text(icono_volumen, LV_SYMBOL_VOLUME_MID);
        lv_obj_set_style_text_font(icono_volumen, &radio_20, 0);
        lv_obj_set_style_text_color(icono_volumen, lv_color_hex(COLOR_TEXTO), 0);
    }

    barra_volumen = lv_slider_create(pantalla);
    lv_slider_set_range(barra_volumen, 0, 100);
    lv_slider_set_value(barra_volumen, ajustes.volumen, LV_ANIM_OFF);
    lv_obj_set_height(barra_volumen, 8);
    lv_obj_set_ext_click_area(barra_volumen, 10);
    lv_obj_add_event_cb(barra_volumen, al_mover_volumen, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(barra_volumen, al_mover_volumen, LV_EVENT_RELEASED, NULL);

    etiqueta_volumen = lv_label_create(pantalla);
    lv_label_set_text_fmt(etiqueta_volumen, "%d", ajustes.volumen);
    lv_obj_set_style_text_font(etiqueta_volumen, &radio_14, 0);
    lv_obj_set_style_text_color(etiqueta_volumen, lv_color_hex(COLOR_TEXTO), 0);

    /* El temporizador Zz está junto a los controles de reproducción. */

    volumen_reserva = -1;
    colocar_volumen();
    bateria_al_cambiar(colocar_volumen);

    bool hay_emisora = nav.emisora.url[0] != '\0';
    pintar_emisora();

    if (!hay_emisora) {
        lv_obj_add_flag(live, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_state(prev, LV_STATE_DISABLED);
        lv_obj_add_state(principal, LV_STATE_DISABLED);
        lv_obj_add_state(siguiente, LV_STATE_DISABLED);
        lv_obj_add_state(stop, LV_STATE_DISABLED);
        lv_label_set_text(icono_boton, LV_SYMBOL_PLAY);
        mostrar_estado(TR("Choose a country and station with Browse",
                          "Выберите страну и станцию через кнопку обзора"), COLOR_SECUNDARIO);
        nav.hay_sonando = false;
    } else {
        EstadoAudio estado = audio_estado();
        bool misma = nav.hay_sonando && !audio_modo_archivo() &&
                     strcmp(nav.sonando.url, nav.emisora.url) == 0;
        if (misma && (estado == AUDIO_SONANDO || estado == AUDIO_CONECTANDO)) {
            lv_label_set_text(icono_boton, LV_SYMBOL_STOP);
            llego_a_sonar = (estado == AUDIO_SONANDO);
            mostrar_estado(llego_a_sonar ? texto_sonando() : TR("Connecting...", "Соединение..."),
                           llego_a_sonar ? COLOR_ACENTO : COLOR_SECUNDARIO);
        } else {
            empezar();
        }
    }

    vigilante = lv_timer_create(vigilar, PERIODO_VIGILANTE, NULL);
    return pantalla;
}
