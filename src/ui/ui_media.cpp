/**
 * SD photo browser and JPEG slideshow, plus the AVI browser.
 * JPEG decoding is performed by JPEGDEC on FNK0104. The AVI playback engine
 * is deliberately kept separate so a malformed clip cannot destabilise the
 * photo viewer or the radio UI.
 */
#include "nav.h"
#include "common.h"
#include "hal.h"
#include "language.h"
#include "avi_reader.h"
#include "battery.h"
#include "alarms.h"
#include "settings.h"
#include "ui.h"

#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef RADIO_ESP32
#include <JPEGDEC.h>
#include <esp_heap_caps.h>
#endif

#define MEDIA_MAX 60
#define MEDIA_NAME 72
#define PHOTO_W 320
#define PHOTO_H 170
#define PHOTO_SLIDE_MS 4000

static lv_obj_t *screen;
static lv_obj_t *list;
static lv_obj_t *title;
static lv_obj_t *hint;
static lv_obj_t *photo_image;
static lv_obj_t *photo_viewer;
static lv_obj_t *photo_status;
static lv_obj_t *photo_play_button;
static lv_obj_t *photo_controls;
static lv_obj_t *photo_header;
static bool photo_fullscreen;
static char directory[120];
static char names[MEDIA_MAX][MEDIA_NAME];
static uint8_t types[MEDIA_MAX];
static uint8_t display_map[MEDIA_MAX];
static int count;
static int display_count;
static bool video_mode;
static bool media_browsing;
static bool construir_desde_menu;
static int pending_photo_index = -1;
static int pending_video_index = -1;
static char ultima_foto[160];
static char ultimo_video[160];
static char ultima_foto_dir[120];
static char ultima_foto_nombre[MEDIA_NAME];
static char ultimo_video_dir[120];
static char ultimo_video_nombre[MEDIA_NAME];
static lv_obj_t *media_prompt;
static lv_obj_t *media_browse_button;
static lv_obj_t *media_volume_icon;
static lv_obj_t *media_volume_slider;
static lv_obj_t *media_volume_label;
static lv_obj_t *media_empty_controls;
static lv_obj_t *media_up_button;
static void media_browse_event(lv_event_t *e);
static int extra_rows;
static int photo_position = -1;
static bool photo_slideshow = true;
static lv_timer_t *photo_timer;
static uint16_t *photo_pixels;
static lv_img_dsc_t photo_desc;

#ifdef RADIO_ESP32
static int photo_source_w, photo_source_h;
static int photo_fit_w, photo_fit_h, photo_offset_x, photo_offset_y;

static int draw_photo_block(JPEGDRAW *block)
{
    uint16_t *dst = (uint16_t *)block->pUser;
    if (dst == NULL || block->iBpp != 16 || photo_source_w <= 0 || photo_source_h <= 0) return 0;
    const uint16_t *src = (const uint16_t *)block->pPixels;
    for (int y = 0; y < block->iHeight; ++y) {
        int sy = block->y + y;
        int dy = photo_offset_y + (sy * photo_fit_h) / photo_source_h;
        if (dy < 0 || dy >= PHOTO_H) continue;
        for (int x = 0; x < block->iWidth; ++x) {
            int sx = block->x + x;
            int dx = photo_offset_x + (sx * photo_fit_w) / photo_source_w;
            if (dx >= 0 && dx < PHOTO_W) dst[dy * PHOTO_W + dx] = src[y * block->iWidth + x];
        }
    }
    return 1;
}
#endif

static void photo_free_pixels(void)
{
    if (photo_image != NULL) lv_img_set_src(photo_image, NULL);
    if (photo_pixels != NULL) {
        free(photo_pixels);
        photo_pixels = NULL;
    }
    memset(&photo_desc, 0, sizeof(photo_desc));
}

static void media_volume_event(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    ajustes.volumen = (uint8_t)lv_slider_get_value(slider);
    if (media_volume_label != NULL) lv_label_set_text_fmt(media_volume_label, "%d", ajustes.volumen);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        audio_volumen(ajustes.volumen);
        ajustes_guardar();
    }
}

static void media_volume_controls(lv_obj_t *parent)
{
    media_volume_icon = lv_label_create(parent);
    lv_label_set_text(media_volume_icon, LV_SYMBOL_VOLUME_MID);
    lv_obj_set_style_text_font(media_volume_icon, &radio_20, 0);
    lv_obj_set_style_text_color(media_volume_icon, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_pos(media_volume_icon, 36, 212);
    media_volume_slider = lv_slider_create(parent);
    lv_slider_set_range(media_volume_slider, 0, 100);
    lv_slider_set_value(media_volume_slider, ajustes.volumen, LV_ANIM_OFF);
    lv_obj_set_pos(media_volume_slider, 64, 220);
    lv_obj_set_size(media_volume_slider, PANTALLA_ANCHO - 142, 8);
    lv_obj_set_ext_click_area(media_volume_slider, 10);
    lv_obj_add_event_cb(media_volume_slider, media_volume_event, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(media_volume_slider, media_volume_event, LV_EVENT_RELEASED, NULL);
    media_volume_label = lv_label_create(parent);
    lv_label_set_text_fmt(media_volume_label, "%d", ajustes.volumen);
    lv_obj_set_style_text_font(media_volume_label, &radio_14, 0);
    lv_obj_set_style_text_color(media_volume_label, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_pos(media_volume_label, PANTALLA_ANCHO - 70, 212);
}
/* Shared transport button styling: matches Radio and Music players. */
static lv_obj_t *media_transport_button(lv_obj_t *parent, lv_coord_t x,
                                        const char *symbol, lv_event_cb_t action,
                                        bool primary)
{
    lv_obj_t *button = lv_btn_create(parent);
    lv_obj_set_size(button, 36, 34);
    lv_obj_set_pos(button, x, 0);
    lv_obj_set_style_radius(button, 17, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(primary ? COLOR_ACENTO : COLOR_LINEA), 0);
    lv_obj_set_style_border_width(button, primary ? 0 : 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(COLOR_ACENTO), 0);
    lv_obj_set_style_border_opa(button, LV_OPA_30, 0);
    lv_obj_set_style_transform_width(button, -3, LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(button, -3, LV_STATE_PRESSED);
    if (action != NULL) lv_obj_add_event_cb(button, action, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, symbol);
    lv_obj_set_style_text_font(label, strcmp(symbol, "Zz") == 0 ? &radio_14 : &radio_20, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(primary ? COLOR_FONDO : COLOR_TEXTO), 0);
    lv_obj_center(label);
    return button;
}

static void photo_screen_deleted(lv_event_t *e)
{
    if (e != NULL && lv_event_get_target(e) != photo_viewer) return;
    if (ajustes.ultima_foto[0] != '\0') ajustes_guardar();
    if (photo_timer != NULL) {
        lv_timer_del(photo_timer);
        photo_timer = NULL;
    }
    photo_free_pixels();
    reposo_bloquear(false);
    photo_image = NULL;
    photo_status = NULL;
    photo_play_button = NULL;
    photo_viewer = NULL;
    photo_controls = NULL;
    photo_header = NULL;
    media_volume_icon = NULL;
    media_volume_slider = NULL;
    media_volume_label = NULL;
    photo_fullscreen = false;
}

static bool photo_decode(const char *path)
{
#ifdef RADIO_ESP32
    size_t jpg_size = 0;
    const char *relative = path[0] == '/' ? path + 1 : path;
    uint8_t *jpg = hal_sd_leer(relative, &jpg_size);
    if (jpg == NULL || jpg_size < 4 || jpg_size > 8U * 1024U * 1024U ||
        jpg[0] != 0xFF || jpg[1] != 0xD8) {
        if (jpg != NULL) free(jpg);
        return false;
    }

    photo_pixels = (uint16_t *)heap_caps_malloc(
        PHOTO_W * PHOTO_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (photo_pixels == NULL) photo_pixels = (uint16_t *)malloc(PHOTO_W * PHOTO_H * sizeof(uint16_t));
    if (photo_pixels == NULL) {
        free(jpg);
        return false;
    }
    for (int i = 0; i < PHOTO_W * PHOTO_H; ++i) photo_pixels[i] = 0x0000;

    static JPEGDEC decoder;
    if (!decoder.openRAM(jpg, (int)jpg_size, draw_photo_block)) {
        free(jpg);
        photo_free_pixels();
        return false;
    }

    int divisor = 1;
    int max_side = decoder.getWidth() > decoder.getHeight() ? decoder.getWidth() : decoder.getHeight();
    if (max_side > 1792) divisor = 8;
    else if (max_side > 896) divisor = 4;
    else if (max_side > 448) divisor = 2;

    photo_source_w = (decoder.getWidth() + divisor - 1) / divisor;
    photo_source_h = (decoder.getHeight() + divisor - 1) / divisor;
    if (photo_source_w <= 0 || photo_source_h <= 0) {
        decoder.close();
        free(jpg);
        photo_free_pixels();
        return false;
    }
    float scale_x = (float)PHOTO_W / (float)photo_source_w;
    float scale_y = (float)PHOTO_H / (float)photo_source_h;
    float scale = scale_x < scale_y ? scale_x : scale_y;
    photo_fit_w = (int)(photo_source_w * scale + 0.5f);
    photo_fit_h = (int)(photo_source_h * scale + 0.5f);
    if (photo_fit_w < 1) photo_fit_w = 1;
    if (photo_fit_h < 1) photo_fit_h = 1;
    photo_offset_x = (PHOTO_W - photo_fit_w) / 2;
    photo_offset_y = (PHOTO_H - photo_fit_h) / 2;

    decoder.setPixelType(RGB565_LITTLE_ENDIAN);
    decoder.setUserPointer(photo_pixels);
    int options = divisor == 8 ? JPEG_SCALE_EIGHTH
                : divisor == 4 ? JPEG_SCALE_QUARTER
                : divisor == 2 ? JPEG_SCALE_HALF : 0;
    bool ok = decoder.decode(0, 0, options) == 1;
    decoder.close();
    free(jpg);
    if (!ok) {
        photo_free_pixels();
        return false;
    }

    memset(&photo_desc, 0, sizeof(photo_desc));
    photo_desc.header.cf = LV_IMG_CF_TRUE_COLOR;
    photo_desc.header.w = PHOTO_W;
    photo_desc.header.h = PHOTO_H;
    photo_desc.data_size = PHOTO_W * PHOTO_H * sizeof(uint16_t);
    photo_desc.data = (const uint8_t *)photo_pixels;
    if (photo_image != NULL) lv_img_set_src(photo_image, &photo_desc);
    return true;
#else
    (void)path;
    return false;
#endif
}

static void photo_show_current(void)
{
    if (photo_position < 0 || photo_position >= display_count) return;
    int file_index = display_map[photo_position];
    char path[160];
    hal_sd_ruta(directory, names[file_index], path, sizeof(path));
    /* Запоминаем не только файл, открытый первым, но и каждый следующий
     * кадр слайд-шоу: при повторном входе начнём с последнего просмотренного. */
    strncpy(ajustes.ultima_foto, path, sizeof(ajustes.ultima_foto) - 1);
    ajustes.ultima_foto[sizeof(ajustes.ultima_foto) - 1] = '\0';
    photo_free_pixels();

    if (title != NULL) lv_label_set_text(title, names[file_index]);
    bool ok = photo_decode(path);
    if (photo_status != NULL) {
#ifdef RADIO_ESP32
        lv_label_set_text(photo_status, ok ? "" :
            TR("Cannot decode this JPEG image", "Не удалось открыть JPEG"));
#else
        lv_label_set_text(photo_status,
            TR("JPEG preview is available on the FNK0104 device", "Просмотр JPEG доступен на устройстве FNK0104"));
#endif
        if (ok) lv_obj_add_flag(photo_status, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(photo_status, LV_OBJ_FLAG_HIDDEN);
    }
}

static void photo_move(int direction)
{
    if (display_count <= 0 || photo_position < 0) return;
    for (int step = 1; step <= display_count; ++step) {
        int p = (photo_position + direction * step) % display_count;
        if (p < 0) p += display_count;
        int index = display_map[p];
        if (types[index] == HAL_SD_JPEG) {
            photo_position = p;
            photo_show_current();
            return;
        }
    }
}

static void photo_next(void) { photo_move(1); }
static void photo_previous(void) { photo_move(-1); }

static void photo_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    if (photo_slideshow) photo_next();
}

static void photo_previous_event(lv_event_t *e)
{
    (void)e;
    photo_previous();
}

static void photo_next_event(lv_event_t *e)
{
    (void)e;
    photo_next();
}

static void photo_sync_resume_state(void)
{
    if (photo_slideshow) {
        ajustes_recordar_parada();
        return;
    }
    EstadoAudio estado = audio_estado();
    if (estado == AUDIO_SONANDO || estado == AUDIO_CONECTANDO || audio_en_pausa()) {
        ajustes_recordar_modo(audio_modo_archivo() ? 2 : 1);
    }
}

static void photo_toggle_event(lv_event_t *e)
{
    (void)e;
    photo_slideshow = !photo_slideshow;
    photo_sync_resume_state();
    if (photo_play_button != NULL) {
        lv_obj_t *label = lv_obj_get_child(photo_play_button, 0);
        if (label != NULL) lv_label_set_text(label, photo_slideshow ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    }
}

static void photo_back_event(lv_event_t *e);

static void photo_sleep_event(lv_event_t *e)
{
    (void)e;
    alarmas_dormir_cambiar();
}

static void photo_stop_event(lv_event_t *e)
{
    (void)e;
    photo_slideshow = false;
    photo_sync_resume_state();
    if (photo_play_button != NULL) {
        lv_obj_t *label = lv_obj_get_child(photo_play_button, 0);
        if (label != NULL) lv_label_set_text(label, LV_SYMBOL_PLAY);
    }
}

static void photo_fullscreen_toggle(void)
{
    if (photo_image == NULL) return;
    photo_fullscreen = !photo_fullscreen;
    if (photo_fullscreen) {
        if (photo_header != NULL) lv_obj_add_flag(photo_header, LV_OBJ_FLAG_HIDDEN);
        if (photo_controls != NULL) lv_obj_add_flag(photo_controls, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_icon != NULL) lv_obj_add_flag(media_volume_icon, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_slider != NULL) lv_obj_add_flag(media_volume_slider, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_label != NULL) lv_obj_add_flag(media_volume_label, LV_OBJ_FLAG_HIDDEN);
        /* Увеличиваем изображение до высоты экрана; центр остаётся по центру,
         * лишние края кадра аккуратно уходят за границы дисплея. */
        lv_img_set_pivot(photo_image, PHOTO_W / 2, PHOTO_H / 2);
        /* Масштабируем фото целиком, без обрезки: максимально возможный
         * размер в пределах 320×240 с сохранением пропорций. */
        if (photo_fit_w > 0 && photo_fit_h > 0) {
            float sx = (float)PANTALLA_ANCHO / (float)photo_fit_w;
            float sy = (float)PANTALLA_ALTO / (float)photo_fit_h;
            float scale = sx < sy ? sx : sy;
            lv_img_set_zoom(photo_image, (uint16_t)(scale * 256.0f + 0.5f));
        }
        lv_obj_set_pos(photo_image, 0, ALTO_CABECERA + 2);
    } else {
        if (photo_header != NULL) lv_obj_clear_flag(photo_header, LV_OBJ_FLAG_HIDDEN);
        if (photo_controls != NULL) lv_obj_clear_flag(photo_controls, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_icon != NULL) lv_obj_clear_flag(media_volume_icon, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_slider != NULL) lv_obj_clear_flag(media_volume_slider, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_label != NULL) lv_obj_clear_flag(media_volume_label, LV_OBJ_FLAG_HIDDEN);
        lv_img_set_zoom(photo_image, 256);
        lv_obj_set_pos(photo_image, 0, ALTO_CABECERA + 2);
    }
}

static void photo_image_tap(lv_event_t *e)
{
    (void)e;
    photo_fullscreen_toggle();
}

static void photo_open(int file_index)
{
    if (photo_timer != NULL) { lv_timer_del(photo_timer); photo_timer = NULL; }
    photo_free_pixels();
    photo_position = -1;
    for (int i = 0; i < display_count; ++i) {
        if (display_map[i] == file_index) {
            photo_position = i;
            break;
        }
    }
    if (photo_position < 0) return;
    hal_sd_ruta(directory, names[file_index], ultima_foto, sizeof(ultima_foto));
    strncpy(ultima_foto_dir, directory, sizeof(ultima_foto_dir) - 1);
    ultima_foto_dir[sizeof(ultima_foto_dir) - 1] = 0;
    strncpy(ultima_foto_nombre, names[file_index], sizeof(ultima_foto_nombre) - 1);
    ultima_foto_nombre[sizeof(ultima_foto_nombre) - 1] = 0;
    strncpy(ajustes.ultima_foto, ultima_foto, sizeof(ajustes.ultima_foto) - 1);
    ajustes.ultima_foto[sizeof(ajustes.ultima_foto) - 1] = 0;
    ajustes_guardar();

    media_browsing = false;
    /* A slideshow is not resumed after a reboot; keep the previous audio choice but clear its resume flag. */
    ajustes_recordar_parada();
    /* Keep the automatic screensaver disabled while the slideshow is active. */
    reposo_bloquear(true);
    /* The browser screen is replaced by the viewer; do not keep stale LVGL
     * child pointers that would be deleted with the old screen. */
    list = NULL;
    hint = NULL;
    lv_obj_t *viewer = comun_pantalla();
    screen = viewer;
    photo_viewer = viewer;
    photo_header = comun_cabecera(viewer, TR("Photo", "Фото"), false, &title);
    photo_fullscreen = false;

    photo_image = lv_img_create(viewer);
    lv_obj_set_pos(photo_image, 0, ALTO_CABECERA + 2);
    lv_obj_add_flag(photo_image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(photo_image, photo_image_tap, LV_EVENT_CLICKED, NULL);
    photo_status = lv_label_create(viewer);    lv_obj_set_width(photo_status, PHOTO_W - 16);
    lv_obj_set_style_text_color(photo_status, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_align(photo_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(photo_status);

    photo_controls = lv_obj_create(viewer);
    lv_obj_remove_style_all(photo_controls);
    lv_obj_set_size(photo_controls, PHOTO_W, 34);
    lv_obj_align(photo_controls, LV_ALIGN_BOTTOM_MID, 0, -bateria_reserva() - 24);
    lv_obj_clear_flag(photo_controls, LV_OBJ_FLAG_SCROLLABLE);

    const lv_coord_t photo_x[6] = {16, 66, 116, 166, 216, 266};
    const char *photo_icons[6] = {"Zz", LV_SYMBOL_PREV, LV_SYMBOL_PAUSE, LV_SYMBOL_NEXT, LV_SYMBOL_STOP, "\xEF\x81\xBB"};
    lv_event_cb_t photo_actions[6] = {photo_sleep_event, photo_previous_event, photo_toggle_event,
                                      photo_next_event, photo_stop_event, photo_back_event};
    for (int i = 0; i < 6; ++i) {
        lv_obj_t *button = media_transport_button(photo_controls, photo_x[i], photo_icons[i],
                                                   photo_actions[i], i == 2);
        if (i == 2) photo_play_button = button;
    }

    media_volume_controls(viewer);
    photo_slideshow = true;
    photo_show_current();
    if (photo_timer != NULL) lv_timer_del(photo_timer);
    photo_timer = lv_timer_create(photo_timer_cb, PHOTO_SLIDE_MS, NULL);
    lv_obj_add_event_cb(viewer, photo_screen_deleted, LV_EVENT_DELETE, NULL);
    if (!construir_desde_menu) lv_scr_load_anim(viewer, LV_SCR_LOAD_ANIM_MOVE_LEFT, 120, 0, true);
}

static void media_load(void);

static void media_back(lv_event_t *e);

static void media_show_browser(lv_obj_t *parent)
{
    if (list != NULL) {
        lv_obj_set_pos(list, 0, ALTO_CABECERA + 28);
        lv_obj_set_height(list, PANTALLA_ALTO - ALTO_CABECERA - 28 - bateria_reserva() - 18);
        lv_obj_clear_flag(list, LV_OBJ_FLAG_HIDDEN);
    }
    if (hint != NULL) {
        lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -bateria_reserva() - 2);
        lv_obj_clear_flag(hint, LV_OBJ_FLAG_HIDDEN);
    }
    if (media_up_button != NULL) {
        lv_obj_del(media_up_button);
        media_up_button = NULL;
    }
    if (directory[0] != 0) {
        media_up_button = lv_btn_create(parent);
        lv_obj_set_size(media_up_button, 36, 26);
        lv_obj_set_pos(media_up_button, PANTALLA_ANCHO - 44, ALTO_CABECERA + 2);
        lv_obj_set_style_radius(media_up_button, 7, 0);
        lv_obj_set_style_bg_color(media_up_button, lv_color_hex(COLOR_CABECERA), 0);
        lv_obj_add_event_cb(media_up_button, media_back, LV_EVENT_CLICKED, NULL);
        lv_label_set_text(lv_label_create(media_up_button), LV_SYMBOL_UP);
    }
}

static void media_back(lv_event_t *e)
{
    (void)e;
    if (directory[0]) {
        char *slash = strrchr(directory, '/');
        if (slash) *slash = '\0';
        else directory[0] = '\0';
        media_load();
        media_show_browser(screen);
    } else {
        nav_atras();
    }
}

static void photo_back_event(lv_event_t *e)
{
    (void)e;
    nav_atras();
}

/* ---------- MJPEG video preview ---------- */
static lv_obj_t *video_image;
static lv_obj_t *video_viewer;
static lv_obj_t *video_header;
static lv_obj_t *video_status;
static lv_obj_t *video_controls;
static lv_obj_t *video_play_button;
static lv_obj_t *video_progress;
static lv_timer_t *video_frame_timer;
static lv_timer_t *video_seek_timer;
static bool video_seeking;
static bool video_seek_was_playing;
static bool video_playing;
static bool video_fullscreen;
static bool video_audio_log_started;
static bool video_audio_available;
static bool video_audio_stopped;
static bool video_end_pending;
static bool video_frame_pending;
static const uint8_t *video_pending_jpeg;
static size_t video_pending_jpeg_size;
static uint32_t video_audio_target_samples;
static bool video_pending_has_pcm;
static uint32_t video_pending_deadline_ms;
static uint32_t video_pcm_start_ms;
static int video_position = -1;
static AviReaderInfo video_info;
static uint16_t *video_pixels;
static lv_img_dsc_t video_desc;
static int video_source_w, video_source_h;
static int video_fit_w, video_fit_h, video_offset_x, video_offset_y;

#ifdef RADIO_ESP32
static int draw_video_block(JPEGDRAW *block)
{
    uint16_t *dst = (uint16_t *)block->pUser;
    if (dst == NULL || block->iBpp != 16 || video_source_w <= 0 || video_source_h <= 0) return 0;
    const uint16_t *src = (const uint16_t *)block->pPixels;
    for (int y = 0; y < block->iHeight; ++y) {
        int sy = block->y + y;
        int dy = video_offset_y + (sy * video_fit_h) / video_source_h;
        if (dy < 0 || dy >= PHOTO_H) continue;
        for (int x = 0; x < block->iWidth; ++x) {
            int sx = block->x + x;
            int dx = video_offset_x + (sx * video_fit_w) / video_source_w;
            if (dx >= 0 && dx < PHOTO_W) dst[dy * PHOTO_W + dx] = src[y * block->iWidth + x];
        }
    }
    return 1;
}
#endif

static void video_set_play_icon(void)
{
    if (video_play_button == NULL) return;
    lv_obj_t *label = lv_obj_get_child(video_play_button, 0);
    if (label != NULL) lv_label_set_text(label, video_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
}

static void video_show_controls(void)
{
    if (video_controls != NULL) lv_obj_clear_flag(video_controls, LV_OBJ_FLAG_HIDDEN);
    if (video_progress != NULL) lv_obj_clear_flag(video_progress, LV_OBJ_FLAG_HIDDEN);
    if (media_volume_icon != NULL) lv_obj_clear_flag(media_volume_icon, LV_OBJ_FLAG_HIDDEN);
    if (media_volume_slider != NULL) lv_obj_clear_flag(media_volume_slider, LV_OBJ_FLAG_HIDDEN);
    if (media_volume_label != NULL) lv_obj_clear_flag(media_volume_label, LV_OBJ_FLAG_HIDDEN);
}

static void video_fullscreen_toggle(void)
{
    if (video_image == NULL) return;
    /* Hide only the UI chrome. Keep the decoded 320x170 frame at native size:
     * no zoom/cropping, so the whole video remains visible. */
    video_fullscreen = !video_fullscreen;
    if (video_fullscreen) {
        if (video_header != NULL) lv_obj_add_flag(video_header, LV_OBJ_FLAG_HIDDEN);
        if (video_controls != NULL) lv_obj_add_flag(video_controls, LV_OBJ_FLAG_HIDDEN);
        if (video_progress != NULL) lv_obj_add_flag(video_progress, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_icon != NULL) lv_obj_add_flag(media_volume_icon, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_slider != NULL) lv_obj_add_flag(media_volume_slider, LV_OBJ_FLAG_HIDDEN);
        if (media_volume_label != NULL) lv_obj_add_flag(media_volume_label, LV_OBJ_FLAG_HIDDEN);
        if (video_status != NULL) lv_obj_add_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(video_image, 0, (PANTALLA_ALTO - PHOTO_H) / 2);
    } else {
        if (video_header != NULL) lv_obj_clear_flag(video_header, LV_OBJ_FLAG_HIDDEN);
        video_show_controls();
        lv_obj_set_pos(video_image, 0, ALTO_CABECERA + 2);
    }
}

static void video_release_resources(void)
{
    if (video_seek_timer != NULL) {
        lv_timer_del(video_seek_timer);
        video_seek_timer = NULL;
    }
    video_seeking = false;
    if (video_frame_timer != NULL) {
        lv_timer_del(video_frame_timer);
        video_frame_timer = NULL;
    }
    avi_reader_close();
    audio_parar();
    video_audio_available = false;
    video_audio_stopped = true;
    reposo_bloquear(false);
    if (video_image != NULL) lv_img_set_src(video_image, NULL);
    if (video_pixels != NULL) {
        free(video_pixels);
        video_pixels = NULL;
    }
    video_image = NULL;
    video_status = NULL;
    video_header = NULL;
    video_controls = NULL;
    video_play_button = NULL;
    video_progress = NULL;
    memset(&video_desc, 0, sizeof(video_desc));
    video_playing = false;
    video_fullscreen = false;
}

static void video_screen_deleted(lv_event_t *e)
{
    if (e != NULL && lv_event_get_target(e) != video_viewer) return;
    video_release_resources();
    video_viewer = NULL;
}

static bool video_decode(const uint8_t *jpeg, size_t jpeg_size)
{
#ifdef RADIO_ESP32
    if (jpeg == NULL || jpeg_size < 4 || jpeg_size > 2U * 1024U * 1024U) return false;
    if (video_pixels == NULL) {
        video_pixels = (uint16_t *)heap_caps_malloc(
            PHOTO_W * PHOTO_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (video_pixels == NULL)
            video_pixels = (uint16_t *)malloc(PHOTO_W * PHOTO_H * sizeof(uint16_t));
        if (video_pixels == NULL) return false;
    }
    static JPEGDEC decoder;
    if (!decoder.openRAM((uint8_t *)jpeg, (int)jpeg_size, draw_video_block)) return false;

    int divisor = 1;
    int max_side = decoder.getWidth() > decoder.getHeight() ? decoder.getWidth() : decoder.getHeight();
    if (max_side > 1792) divisor = 8;
    else if (max_side > 896) divisor = 4;
    else if (max_side > 448) divisor = 2;
    video_source_w = (decoder.getWidth() + divisor - 1) / divisor;
    video_source_h = (decoder.getHeight() + divisor - 1) / divisor;
    if (video_source_w <= 0 || video_source_h <= 0) {
        decoder.close();
        return false;
    }
    float sx = (float)PHOTO_W / (float)video_source_w;
    float sy = (float)PHOTO_H / (float)video_source_h;
    float scale = sx < sy ? sx : sy;
    video_fit_w = (int)(video_source_w * scale + 0.5f);
    video_fit_h = (int)(video_source_h * scale + 0.5f);
    if (video_fit_w < 1) video_fit_w = 1;
    if (video_fit_h < 1) video_fit_h = 1;
    video_offset_x = (PHOTO_W - video_fit_w) / 2;
    video_offset_y = (PHOTO_H - video_fit_h) / 2;
    memset(video_pixels, 0, PHOTO_W * PHOTO_H * sizeof(uint16_t));
    decoder.setPixelType(RGB565_LITTLE_ENDIAN);
    decoder.setUserPointer(video_pixels);
    int options = divisor == 8 ? JPEG_SCALE_EIGHTH
                : divisor == 4 ? JPEG_SCALE_QUARTER
                : divisor == 2 ? JPEG_SCALE_HALF : 0;
    bool ok = decoder.decode(0, 0, options) == 1;
    decoder.close();
    if (!ok) return false;

    memset(&video_desc, 0, sizeof(video_desc));
    video_desc.header.cf = LV_IMG_CF_TRUE_COLOR;
    video_desc.header.w = PHOTO_W;
    video_desc.header.h = PHOTO_H;
    video_desc.data_size = PHOTO_W * PHOTO_H * sizeof(uint16_t);
    video_desc.data = (const uint8_t *)video_pixels;
    if (video_image != NULL) {
        lv_img_set_src(video_image, &video_desc);
        /* The same RGB565 buffer is reused for every frame. Force LVGL to
         * redraw it even though the image descriptor address is unchanged. */
        lv_obj_invalidate(video_image);
    }
    return true;
#else
    (void)jpeg;
    (void)jpeg_size;
    return false;
#endif
}

static void video_update_timer_period(void)
{
    if (video_frame_timer == NULL) return;
    uint32_t period = video_audio_available ? 10U : video_info.frame_interval_us / 1000U;
    if (period < 10) period = 10;
    if (period > 250) period = 250;
    lv_timer_set_period(video_frame_timer, period);
}

static bool video_queue_pcm(uint32_t *samples_queued)
{
    if (samples_queued != NULL) *samples_queued = 0;
    if (!video_audio_available) return true;
    const uint8_t *pcm = NULL;
    size_t pcm_size = 0;
    if (!avi_reader_take_audio(&pcm, &pcm_size) || pcm_size == 0) return true;
    pcm_size &= ~(size_t)1;
    if (pcm_size == 0) return true;

    /* Split larger AVI chunks into small writes to avoid overflowing the
     * I2S stream buffer when the AVI muxer emits a larger audio chunk. */
    size_t samples = pcm_size / sizeof(int16_t);
    const int16_t *input = (const int16_t *)pcm;
    size_t sent = 0;
    while (sent < samples) {
        size_t block = samples - sent;
        if (block > 256) block = 256;
        if (!audio_pcm_escribir(input + sent, block)) {
            printf("[video] PCM write failed: %u/%u samples\n",
                   (unsigned)sent, (unsigned)samples);
            return false;
        }
        sent += block;
    }
    if (!video_audio_log_started) {
        printf("[video] PCM data queued: %u Hz mono 16-bit, %u bytes\n",
               (unsigned)video_info.audio_sample_rate, (unsigned)pcm_size);
        video_audio_log_started = true;
    }
    if (samples_queued != NULL) *samples_queued = (uint32_t)samples;
    return true;
}

static bool video_prepare_next_frame(void)
{
    if (!video_audio_available || video_frame_pending || video_end_pending) return true;
    const uint8_t *jpeg = NULL;
    size_t jpeg_size = 0;
    if (!avi_reader_next(&jpeg, &jpeg_size)) {
        uint32_t samples = 0;
        if (!video_queue_pcm(&samples)) return false;
        video_audio_target_samples += samples;
        video_end_pending = true;
        return true;
    }
    video_pending_jpeg = jpeg;
    video_pending_jpeg_size = jpeg_size;
    uint32_t samples = 0;
    if (!video_queue_pcm(&samples)) return false;
    video_audio_target_samples += samples;
    video_pending_has_pcm = samples > 0;
    video_pending_deadline_ms = samples > 0 ? 0 :
        hal_millis() + (video_info.frame_interval_us / 1000U);
    video_frame_pending = true;
    return true;
}

static void video_open(int file_index);

static int video_adjacent_index(int direction)
{
    if (video_position < 0 || direction == 0) return -1;
    for (int position = video_position + direction;
         position >= 0 && position < display_count;
         position += direction) {
        int index = display_map[position];
        if (types[index] == HAL_SD_AVI) return index;
    }
    return -1;
}

static void video_finish(void)
{
    /* Advance only through AVI entries; folders in the browser are not playlist items. */
    int next_index = video_adjacent_index(1);
    if (next_index >= 0) {
        printf("[video] end of clip; opening next AVI: %s\\n", names[next_index]);
        video_open(next_index);
        return;
    }
    video_playing = false;
    video_end_pending = false;
    video_frame_pending = false;
    video_pending_has_pcm = false;
    video_pending_deadline_ms = 0;
    video_set_play_icon();
    if (video_status != NULL) {
        lv_label_set_text(video_status, TR("End of video", "Видео завершено"));
        lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
    }
    if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
    if (video_audio_available) audio_pcm_detener();
    video_audio_stopped = true;
}

static void video_frame_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!video_playing) return;

    if (video_audio_available && !audio_pcm_activo()) {
        if (hal_millis() - video_pcm_start_ms < 3000U) return;
        video_audio_available = false;
        audio_pcm_detener();
        video_audio_stopped = true;
        video_frame_pending = false;
        video_pending_has_pcm = false;
        video_pending_deadline_ms = 0;
        video_end_pending = false;
        video_audio_target_samples = 0;
        video_update_timer_period();
        if (video_status != NULL) {
            lv_label_set_text(video_status, TR("PCM output unavailable · silent video", "PCM недоступен · видео без звука"));
            lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Silent MJPEG clips retain the normal frame-rate timer. */
    if (!video_audio_available) {
        const uint8_t *jpeg = NULL;
        size_t jpeg_size = 0;
        if (!avi_reader_next(&jpeg, &jpeg_size)) {
            video_finish();
            return;
        }
        const uint8_t *discard_pcm = NULL;
        size_t discard_pcm_size = 0;
        (void)avi_reader_take_audio(&discard_pcm, &discard_pcm_size);
        if (!video_decode(jpeg, jpeg_size)) {
            video_playing = false;
            video_set_play_icon();
            if (video_status != NULL) {
                lv_label_set_text(video_status, TR("Cannot decode MJPEG frame", "Не удалось декодировать MJPEG-кадр"));
                lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
            }
            if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
            return;
        }
        if (video_progress != NULL && video_info.total_frames > 0 &&
            !lv_obj_has_state(video_progress, LV_STATE_PRESSED)) {
            uint32_t value = avi_reader_frames_read() * 1000U / video_info.total_frames;
            if (value > 1000) value = 1000;
            lv_slider_set_value(video_progress, (int)value, LV_ANIM_OFF);
        }
        if (video_status != NULL) lv_obj_add_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if (video_end_pending) {
        if (audio_pcm_drenado()) video_finish();
        return;
    }
    if (!video_frame_pending && !video_prepare_next_frame()) {
        video_playing = false;
        audio_pcm_detener();
        video_audio_stopped = true;
        if (video_status != NULL) {
            lv_label_set_text(video_status, TR("PCM audio buffer error", "Ошибка буфера PCM"));
            lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        }
        if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
        video_set_play_icon();
        return;
    }
    if (video_end_pending) {
        if (audio_pcm_drenado()) video_finish();
        return;
    }

    /* PCM samples are the master clock while audio is present. If an AVI
     * interval has no audio chunk (including an audio track that ends early),
     * retain the original frame cadence instead of accelerating the video. */
    if (audio_pcm_muestras_reproducidas() < video_audio_target_samples) return;
    if (!video_pending_has_pcm &&
        (int32_t)(hal_millis() - video_pending_deadline_ms) < 0) return;

    if (!video_decode(video_pending_jpeg, video_pending_jpeg_size)) {
        video_playing = false;
        audio_pcm_detener();
        video_audio_stopped = true;
        video_frame_pending = false;
        video_pending_has_pcm = false;
        video_pending_deadline_ms = 0;
        if (video_status != NULL) {
            lv_label_set_text(video_status, TR("Cannot decode MJPEG frame", "Не удалось декодировать MJPEG-кадр"));
            lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        }
        if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
        video_set_play_icon();
        return;
    }
    video_frame_pending = false;
    video_pending_has_pcm = false;
    video_pending_deadline_ms = 0;
    if (video_progress != NULL && video_info.total_frames > 0 &&
        !lv_obj_has_state(video_progress, LV_STATE_PRESSED)) {        uint32_t value = avi_reader_frames_read() * 1000U / video_info.total_frames;
        if (value > 1000) value = 1000;
        lv_slider_set_value(video_progress, (int)value, LV_ANIM_OFF);
    }
    if (video_status != NULL) lv_obj_add_flag(video_status, LV_OBJ_FLAG_HIDDEN);

    /* Read and queue the next interleaved PCM block immediately after presenting
     * this frame, so the following frame is paced by the audio already in I2S. */
    if (!video_prepare_next_frame()) {
        video_playing = false;
        audio_pcm_detener();
        video_audio_stopped = true;
        if (video_status != NULL) {
            lv_label_set_text(video_status, TR("PCM audio buffer error", "Ошибка буфера PCM"));
            lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        }
        if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
        video_set_play_icon();
    }
}
static void video_sleep_event(lv_event_t *e)
{
    (void)e;
    alarmas_dormir_cambiar();
}

static void video_stop_event(lv_event_t *e)
{
    (void)e;
    video_playing = false;
    if (video_audio_available) audio_pcm_detener();
    video_audio_stopped = true;
    video_end_pending = false;
    video_frame_pending = false;
    video_pending_has_pcm = false;
    video_pending_deadline_ms = 0;
    video_audio_target_samples = 0;
    video_set_play_icon();
    if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
    video_show_controls();
}

static void video_previous_event(lv_event_t *e)
{
    (void)e;
    int previous_index = video_adjacent_index(-1);
    if (previous_index >= 0) video_open(previous_index);
}

static void video_next_event(lv_event_t *e)
{
    (void)e;
    int next_index = video_adjacent_index(1);
    if (next_index >= 0) video_open(next_index);
}

static void video_seek_timer_cb(lv_timer_t *timer)
{
    (void)timer;
    int result = avi_reader_seek_step(48);
    if (result == 0) return;

    if (video_seek_timer != NULL) {
        lv_timer_del(video_seek_timer);
        video_seek_timer = NULL;
    }
    video_seeking = false;
    video_end_pending = false;
    video_frame_pending = false;
    video_pending_has_pcm = false;
    video_pending_deadline_ms = 0;
    video_audio_target_samples = 0;

    if (result < 0) {
        video_playing = false;
        if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
        if (video_audio_available) audio_pcm_detener();
        video_audio_stopped = true;
        if (video_status != NULL) {
            lv_label_set_text(video_status, TR("Seek failed", "Не удалось выполнить перемотку"));
            lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        }
        video_set_play_icon();
        return;
    }

    /* Decode the selected frame only after the bounded background scan completes. */
    const uint8_t *jpeg = NULL;
    size_t jpeg_size = 0;
    if (avi_reader_next(&jpeg, &jpeg_size)) {
        const uint8_t *discard = NULL;
        size_t discard_size = 0;
        (void)avi_reader_take_audio(&discard, &discard_size);
        (void)video_decode(jpeg, jpeg_size);
    }

    video_playing = video_seek_was_playing;
    if (video_audio_available) {
        audio_pcm_detener();
        if (audio_pcm_iniciar(video_info.audio_sample_rate)) {
            video_pcm_start_ms = hal_millis();
            video_audio_stopped = false;
            if (!video_seek_was_playing) audio_pcm_pausar(true);
        } else {
            video_audio_available = false;
            video_audio_stopped = true;
            video_update_timer_period();
        }
    }
    if (video_seek_was_playing && video_audio_available && !video_prepare_next_frame()) {
        audio_pcm_detener();
        video_audio_available = false;
        video_audio_stopped = true;
        video_update_timer_period();
    }
    if (video_status != NULL) lv_obj_add_flag(video_status, LV_OBJ_FLAG_HIDDEN);
    if (video_frame_timer != NULL) {
        if (video_playing) lv_timer_resume(video_frame_timer);
        else lv_timer_pause(video_frame_timer);
    }
    video_show_controls();
}

static void video_seek_event(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_RELEASED || video_info.total_frames < 2 ||
        video_seeking) return;
    int value = lv_slider_get_value(video_progress);
    if (value < 0) value = 0;
    if (value > 1000) value = 1000;
    uint32_t frame = (uint32_t)value * (video_info.total_frames - 1U) / 1000U;
    if (!avi_reader_seek_begin(frame)) return;

    video_seek_was_playing = video_playing;
    video_seeking = true;
    video_playing = false;
    if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
    if (video_audio_available) audio_pcm_detener();
    video_audio_stopped = video_audio_available;
    video_end_pending = false;
    video_frame_pending = false;
    video_pending_has_pcm = false;
    video_pending_deadline_ms = 0;
    video_audio_target_samples = 0;
    if (video_status != NULL) {
        lv_label_set_text(video_status, TR("Seeking…", "Перемотка…"));
        lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
    }
    video_seek_timer = lv_timer_create(video_seek_timer_cb, 1, NULL);
    video_show_controls();
}

static void video_toggle_event(lv_event_t *e)
{
    (void)e;
    video_playing = !video_playing;
    if (video_audio_available) {
        if (!video_playing) {
            audio_pcm_pausar(true);
        } else if (video_audio_stopped) {
            int value = video_progress != NULL ? lv_slider_get_value(video_progress) : 0;
            uint32_t frame = video_info.total_frames > 0
                ? (uint32_t)value * (video_info.total_frames - 1U) / 1000U : 0;
            video_frame_pending = false;
            video_pending_has_pcm = false;
            video_pending_deadline_ms = 0;
            video_audio_target_samples = 0;
            if (avi_reader_seek_frame(frame)) {
                const uint8_t *jpeg = NULL;
                size_t jpeg_size = 0;
                if (avi_reader_next(&jpeg, &jpeg_size)) {
                    const uint8_t *discard = NULL;
                    size_t discard_size = 0;
                    (void)avi_reader_take_audio(&discard, &discard_size);
                    video_decode(jpeg, jpeg_size);
                }
            }
            if (audio_pcm_iniciar(video_info.audio_sample_rate)) {
                video_pcm_start_ms = hal_millis();
                video_audio_stopped = false;
                if (!video_prepare_next_frame()) {
                    audio_pcm_detener();
                    video_audio_available = false;
                    video_audio_stopped = true;
                    video_update_timer_period();
                }
            } else {
                video_audio_available = false;
                video_audio_stopped = true;
                video_update_timer_period();
            }
        } else {
            audio_pcm_pausar(false);
        }
    }
    video_end_pending = false;
    video_set_play_icon();
    if (video_frame_timer != NULL) {
        if (video_playing) lv_timer_resume(video_frame_timer);
        else lv_timer_pause(video_frame_timer);
    }
    video_show_controls();
}

static void video_image_tap(lv_event_t *e)
{
    (void)e;
    video_fullscreen_toggle();
}

static void video_back_event(lv_event_t *e)
{
    (void)e;
    /* The folder button must always open the video browser, even when the
     * player was entered directly from the Video menu rather than the browser. */
    nav_ir(PANT_VIDEOS_BROWSER);
}

static void video_open(int file_index)
{
    if (video_viewer != NULL) video_release_resources();
    media_browsing = false;
    reposo_bloquear(true);
    ui_archivos_cancelar_reproduccion(); /* stop audio and disarm the MP3 end-of-track watcher */
    list = NULL;
    hint = NULL;
    video_image = NULL;
    video_status = NULL;
    video_controls = NULL;
    video_play_button = NULL;
    video_progress = NULL;
    video_header = NULL;
    video_pixels = NULL;
    video_fullscreen = false;
    video_audio_available = false;
    video_audio_stopped = true;
    video_seeking = false;
    video_seek_was_playing = false;
    if (video_seek_timer != NULL) { lv_timer_del(video_seek_timer); video_seek_timer = NULL; }
    video_end_pending = false;
    video_frame_pending = false;
    video_pending_has_pcm = false;
    video_pending_deadline_ms = 0;
    video_pending_jpeg = NULL;
    video_pending_jpeg_size = 0;
    video_audio_target_samples = 0;
    video_pcm_start_ms = hal_millis();
    media_volume_icon = NULL;
    media_volume_slider = NULL;
    media_volume_label = NULL;
    memset(&video_desc, 0, sizeof(video_desc));

    video_position = -1;
    for (int i = 0; i < display_count; ++i)
        if (display_map[i] == file_index) { video_position = i; break; }
    char path[160];
    hal_sd_ruta(directory, names[file_index], path, sizeof(path));
    strncpy(ultimo_video, path, sizeof(ultimo_video) - 1);
    ultimo_video[sizeof(ultimo_video) - 1] = 0;
    strncpy(ultimo_video_dir, directory, sizeof(ultimo_video_dir) - 1);
    ultimo_video_dir[sizeof(ultimo_video_dir) - 1] = 0;
    strncpy(ultimo_video_nombre, names[file_index], sizeof(ultimo_video_nombre) - 1);
    ultimo_video_nombre[sizeof(ultimo_video_nombre) - 1] = 0;
    strncpy(ajustes.ultimo_video, ultimo_video, sizeof(ajustes.ultimo_video) - 1);
    ajustes.ultimo_video[sizeof(ajustes.ultimo_video) - 1] = 0;
    ajustes_guardar();
    memset(&video_info, 0, sizeof(video_info));
    bool opened = avi_reader_open(path, &video_info);
    printf("[video] AVI open=%d MJPEG=%d PCM=%d rate=%u channels=%u bits=%u align=%u\n",
           opened, video_info.mjpeg, video_info.pcm_audio,
           (unsigned)video_info.audio_sample_rate, (unsigned)video_info.audio_channels,
           (unsigned)video_info.audio_bits_per_sample, (unsigned)video_info.audio_block_align);
    video_audio_log_started = false;
    if (opened && video_info.pcm_audio) {
        video_audio_available = audio_pcm_iniciar(video_info.audio_sample_rate);
        video_audio_stopped = !video_audio_available;
        printf("[video] PCM output %s\n", video_audio_available ? "initialized" : "unavailable");
    }

    lv_obj_t *viewer = comun_pantalla();
    screen = viewer;
    video_viewer = viewer;
    video_header = comun_cabecera(viewer, TR("Video", "Видео"), false, &title);

    video_image = lv_img_create(viewer);
    lv_obj_set_pos(video_image, 0, ALTO_CABECERA + 2);
    lv_obj_add_flag(video_image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(video_image, video_image_tap, LV_EVENT_CLICKED, NULL);

    video_status = lv_label_create(viewer);
    lv_obj_clear_flag(video_status, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_width(video_status, PHOTO_W - 16);
    lv_obj_set_style_text_color(video_status, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_align(video_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(video_status);

    video_progress = lv_slider_create(viewer);
    lv_obj_set_size(video_progress, PHOTO_W - 24, 8);
    lv_obj_align(video_progress, LV_ALIGN_BOTTOM_MID, 0, -bateria_reserva() - 66);
    lv_slider_set_range(video_progress, 0, 1000);
    lv_slider_set_value(video_progress, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(video_progress, lv_color_hex(COLOR_LINEA), LV_PART_MAIN);
    lv_obj_set_style_bg_color(video_progress, lv_color_hex(COLOR_ACENTO), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(video_progress, lv_color_hex(COLOR_ACENTO), LV_PART_KNOB);
    lv_obj_set_style_radius(video_progress, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(video_progress, 5, LV_PART_INDICATOR);
    lv_obj_set_style_radius(video_progress, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_set_ext_click_area(video_progress, 12);
    lv_obj_add_event_cb(video_progress, video_seek_event, LV_EVENT_RELEASED, NULL);

    video_controls = lv_obj_create(viewer);
    lv_obj_remove_style_all(video_controls);
    lv_obj_set_size(video_controls, PHOTO_W, 34);
    lv_obj_align(video_controls, LV_ALIGN_BOTTOM_MID, 0, -bateria_reserva() - 24);
    lv_obj_clear_flag(video_controls, LV_OBJ_FLAG_SCROLLABLE);

    const lv_coord_t vx[6] = {16, 66, 116, 166, 216, 266};
    const char *vi[6] = {"Zz", LV_SYMBOL_PREV, LV_SYMBOL_PAUSE, LV_SYMBOL_NEXT, LV_SYMBOL_STOP, "\xEF\x81\xBB"};
    lv_event_cb_t va[6] = {video_sleep_event, video_previous_event, video_toggle_event,
                           video_next_event, video_stop_event, video_back_event};
    for (int i = 0; i < 6; ++i) {
        lv_obj_t *button = media_transport_button(video_controls, vx[i], vi[i], va[i], i == 2);
        if (i == 2) video_play_button = button;
    }

    media_volume_controls(viewer);
    video_playing = opened;
    if (opened) {
        uint32_t period = video_info.frame_interval_us / 1000U;
        if (period < 15) period = 15;
        if (period > 250) period = 250;
        const uint8_t *jpeg = NULL;
        size_t jpeg_size = 0;
        if (avi_reader_next(&jpeg, &jpeg_size) && video_decode(jpeg, jpeg_size)) {
            uint32_t initial_samples = 0;
            if (video_queue_pcm(&initial_samples)) {
                video_audio_target_samples += initial_samples;
            } else if (video_audio_available) {
                audio_pcm_detener();
                video_audio_available = false;
                video_audio_stopped = true;
            }
            if (video_audio_available && !video_prepare_next_frame()) {
                audio_pcm_detener();
                video_audio_available = false;
                video_audio_stopped = true;
            }
            if (video_status != NULL) {
                const char *audio_text = !video_info.pcm_audio
                    ? TR("No PCM audio track in AVI", "В AVI нет дорожки PCM")
                    : (!video_audio_available
                        ? TR("PCM output could not be initialized", "Не удалось запустить вывод PCM")
                        : TR("Playing video · PCM audio", "Видео · звук PCM"));
                lv_label_set_text(video_status, audio_text);
                lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
            }
            video_frame_timer = lv_timer_create(video_frame_cb,
                video_audio_available ? 10 : period, NULL);
        } else {
            video_playing = false;
            lv_label_set_text(video_status,
                TR("No readable MJPEG frames in this AVI", "В AVI не найдены читаемые MJPEG-кадры"));
        }
    } else {
        lv_obj_add_state(video_progress, LV_STATE_DISABLED);
        lv_label_set_text(video_status,
            TR("Unsupported AVI: expected MJPEG video", "Неподдерживаемый AVI: нужен MJPEG"));
    }
    video_set_play_icon();
    lv_obj_add_event_cb(viewer, video_screen_deleted, LV_EVENT_DELETE, NULL);
    if (!construir_desde_menu) lv_scr_load_anim(viewer, LV_SCR_LOAD_ANIM_MOVE_LEFT, 120, 0, true);
}

static void media_selected(uint16_t row)
{
    int visible = (int)row - extra_rows;
    if (visible < 0 || visible >= display_count) return;
    int index = display_map[visible];

    if (types[index] == HAL_SD_CARPETA) {
        char path[160];
        hal_sd_ruta(directory, names[index], path, sizeof(path));
        strncpy(directory, path, sizeof(directory) - 1);
        directory[sizeof(directory) - 1] = '\0';
        media_load();
        media_show_browser(screen);
        return;
    }

    if (!video_mode && types[index] == HAL_SD_JPEG) {
        pending_photo_index = index;
        nav_ir(PANT_FOTO_VIEWER);
        return;
    }
    if (video_mode && types[index] == HAL_SD_AVI) {
        pending_video_index = index;
        nav_ir(PANT_VIDEO_VIEWER);
        return;
    }
}

static void media_load(void)
{
    count = hal_sd_medias(directory, names, types, MEDIA_MAX);
    if (title != NULL) {
        const char *name = directory[0] ? strrchr(directory, '/') : NULL;
        lv_label_set_text(title, directory[0] ? (name ? name + 1 : directory)
                                               : (video_mode ? TR("Video", "Видео") : TR("Photo", "Фото")));
    }
    if (list != NULL) {
        lv_obj_del(list);
        list = NULL;
    }
    if (hint != NULL) {
        lv_obj_del(hint);
        hint = NULL;
    }

    list = comun_lista(screen, media_selected);
    lv_obj_set_height(list, PANTALLA_ALTO - ALTO_CABECERA - bateria_reserva() - 18);

    extra_rows = 0;
    display_count = 0;
    if (count < 0) {
        comun_lista_agregar(list, LV_SYMBOL_WARNING,
            TR("Insert a FAT32 SD card", "Вставьте карту памяти FAT32"), NULL, true);
        extra_rows = 1;
    } else {
        int shown = 0;
        for (int i = 0; i < count; i++) {
            bool include = types[i] == HAL_SD_CARPETA ||
                (video_mode ? types[i] == HAL_SD_AVI : types[i] == HAL_SD_JPEG);
            if (!include) continue;
            const char *icon = types[i] == HAL_SD_CARPETA ? LV_SYMBOL_DIRECTORY
                : (video_mode ? LV_SYMBOL_VIDEO : LV_SYMBOL_IMAGE);
            const char *last_name = video_mode ? ultimo_video_nombre : ultima_foto_nombre;
            const char *last_dir = video_mode ? ultimo_video_dir : ultima_foto_dir;
            const char *note = (last_name[0] != '\0' && strcmp(directory, last_dir) == 0 &&
                                strcmp(names[i], last_name) == 0)
                ? TR("Last selected", "Последний выбор") : NULL;
            comun_lista_agregar(list, icon, names[i], note, false);
            display_map[display_count++] = (uint8_t)i;
            shown++;
        }
        if (shown == 0) {
            comun_lista_agregar(list, LV_SYMBOL_WARNING,
                video_mode ? TR("No AVI files in this folder", "В этой папке нет AVI")
                           : TR("No JPG/JPEG files in this folder", "В этой папке нет JPG/JPEG"),
                NULL, true);
            extra_rows = 1;
        }
    }

    hint = lv_label_create(screen);
    lv_obj_set_width(hint, PANTALLA_ANCHO - 20);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -bateria_reserva() - 2);
    lv_obj_set_style_text_font(hint, &radio_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_label_set_text(hint, video_mode
        ? TR("AVI / MJPEG", "AVI / MJPEG")
        : TR("JPEG photos · 4 s slideshow", "JPEG · слайд-шоу 4 с"));
}

static void media_sleep_event(lv_event_t *e)
{
    (void)e;
    alarmas_dormir_cambiar();
}

static void media_browse_event(lv_event_t *e)
{
    (void)e;
    nav_ir(video_mode ? PANT_VIDEOS_BROWSER : PANT_FOTOS_BROWSER);
}

/* Restore the last selected media path after a reboot. The browser opens
 * in the same folder and marks the previously selected file. */
static void media_restore_last_path(bool videos)
{
    const char *saved = videos ? ajustes.ultimo_video : ajustes.ultima_foto;
    char path[160];
    strncpy(path, saved, sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';
    char *slash = strrchr(path, '/');
    const char *name = path;
    if (slash != NULL) {
        *slash = '\0';
        name = slash + 1;
        if (path[0] != '\0') {
            strncpy(directory, path, sizeof(directory) - 1);
            directory[sizeof(directory) - 1] = '\0';
        } else {
            directory[0] = '\0';
        }
    } else {
        directory[0] = '\0';
    }

    if (videos) {
        strncpy(ultimo_video, saved, sizeof(ultimo_video) - 1);
        ultimo_video[sizeof(ultimo_video) - 1] = '\0';
        strncpy(ultimo_video_dir, directory, sizeof(ultimo_video_dir) - 1);
        ultimo_video_dir[sizeof(ultimo_video_dir) - 1] = '\0';
        strncpy(ultimo_video_nombre, name, sizeof(ultimo_video_nombre) - 1);
        ultimo_video_nombre[sizeof(ultimo_video_nombre) - 1] = '\0';
    } else {
        strncpy(ultima_foto, saved, sizeof(ultima_foto) - 1);
        ultima_foto[sizeof(ultima_foto) - 1] = '\0';
        strncpy(ultima_foto_dir, directory, sizeof(ultima_foto_dir) - 1);
        ultima_foto_dir[sizeof(ultima_foto_dir) - 1] = '\0';
        strncpy(ultima_foto_nombre, name, sizeof(ultima_foto_nombre) - 1);
        ultima_foto_nombre[sizeof(ultima_foto_nombre) - 1] = '\0';
    }
}

/* Resolve the saved media file in the restored folder without building a
 * browser first. Direct player entry can then open the exact file immediately. */
static int media_find_saved_index(bool videos)
{
    const char *saved_name = videos ? ultimo_video_nombre : ultima_foto_nombre;
    if (saved_name[0] == '\0') return -1;

    count = hal_sd_medias(directory, names, types, MEDIA_MAX);
    if (count <= 0) return -1;

    display_count = 0;
    const uint8_t wanted = videos ? HAL_SD_AVI : HAL_SD_JPEG;
    int found = -1;
    for (int i = 0; i < count; ++i) {
        if (types[i] == HAL_SD_CARPETA || types[i] == wanted) {
            display_map[display_count++] = (uint8_t)i;
        }
        if (types[i] == wanted && strcmp(names[i], saved_name) == 0) {
            found = i;
        }
    }
    return found;
}

static lv_obj_t *media_screen(bool videos)
{
    video_mode = videos;
    media_browsing = false;
    if (videos) {
        ui_archivos_cancelar_reproduccion();
    }
    list = NULL;
    title = NULL;
    hint = NULL;
    count = 0;
    display_count = 0;
    media_up_button = NULL;
    media_restore_last_path(videos);

    screen = comun_pantalla();
    comun_cabecera(screen, videos ? TR("Video", "Видео") : TR("Photo", "Фото"), false, &title);
    media_prompt = lv_label_create(screen);    lv_label_set_text(media_prompt, TR("Choose a file using Browse", "Выберите файл кнопкой обзора"));
    lv_obj_set_width(media_prompt, PANTALLA_ANCHO - 24);
    lv_obj_set_style_text_font(media_prompt, &radio_20, 0);
    lv_obj_set_style_text_color(media_prompt, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_align(media_prompt, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(media_prompt, LV_ALIGN_CENTER, 0, -24);

    media_empty_controls = lv_obj_create(screen);
    lv_obj_remove_style_all(media_empty_controls);
    lv_obj_set_size(media_empty_controls, PANTALLA_ANCHO, 34);
    lv_obj_align(media_empty_controls, LV_ALIGN_BOTTOM_MID, 0, -bateria_reserva() - 24);
    lv_obj_clear_flag(media_empty_controls, LV_OBJ_FLAG_SCROLLABLE);
    const lv_coord_t xs[6] = {16, 66, 116, 166, 216, 266};
    const char *icons[6] = {"Zz", LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT, LV_SYMBOL_STOP, "\xEF\x81\xBB"};
    for (int i = 0; i < 6; ++i) {
        lv_event_cb_t action = i == 5 ? media_browse_event : (i == 0 ? media_sleep_event : NULL);
        lv_obj_t *button = media_transport_button(media_empty_controls, xs[i], icons[i], action, i == 2);
        if (i == 5) media_browse_button = button;
        else if (i != 0) lv_obj_add_state(button, LV_STATE_DISABLED);
    }
    media_volume_controls(screen);

    /* Restore and immediately show the last selected file on direct entry.
     * If it was removed from the SD card, keep the normal empty player screen. */
    const char *saved = videos ? ajustes.ultimo_video : ajustes.ultima_foto;
    int last_index = saved[0] != '\0' ? media_find_saved_index(videos) : -1;
    if (last_index < 0) {
        char primero[160];
        uint8_t tipo = videos ? HAL_SD_AVI : HAL_SD_JPEG;
        if (hal_sd_buscar_primero(tipo, primero, sizeof(primero))) {
            if (videos) {
                strncpy(ajustes.ultimo_video, primero, sizeof(ajustes.ultimo_video) - 1);
                ajustes.ultimo_video[sizeof(ajustes.ultimo_video) - 1] = '\0';
            } else {
                strncpy(ajustes.ultima_foto, primero, sizeof(ajustes.ultima_foto) - 1);
                ajustes.ultima_foto[sizeof(ajustes.ultima_foto) - 1] = '\0';
            }
            media_restore_last_path(videos);
            last_index = media_find_saved_index(videos);
            printf("[media] saved file missing; first supported file: %s\n", primero);
        }
    }
    if (last_index >= 0) {
        construir_desde_menu = true;
        if (videos) video_open(last_index);
        else photo_open(last_index);
        construir_desde_menu = false;
        return screen;
    }
    return screen;
}

static lv_obj_t *media_browser_screen(bool videos)
{
    video_mode = videos;
    media_browsing = true;
    list = NULL;
    title = NULL;
    hint = NULL;
    count = 0;
    display_count = 0;
    media_up_button = NULL;
    media_restore_last_path(videos);
    screen = comun_pantalla();
    comun_cabecera(screen, videos ? TR("Video", "Видео") : TR("Photo", "Фото"), false, &title);
    media_load();
    media_show_browser(screen);
    return screen;
}

lv_obj_t *pantalla_fotos(void) { return media_screen(false); }
lv_obj_t *pantalla_videos(void) { return media_screen(true); }
lv_obj_t *pantalla_fotos_browser(void) { return media_browser_screen(false); }
lv_obj_t *pantalla_videos_browser(void) { return media_browser_screen(true); }

lv_obj_t *pantalla_foto_viewer(void)
{
    int index = pending_photo_index;
    pending_photo_index = -1;
    if (index < 0 || index >= count) return media_browser_screen(false);
    construir_desde_menu = true;
    photo_open(index);
    construir_desde_menu = false;
    return screen;
}

lv_obj_t *pantalla_video_viewer(void)
{
    int index = pending_video_index;
    pending_video_index = -1;
    if (index < 0 || index >= count) return media_browser_screen(true);
    construir_desde_menu = true;
    video_open(index);
    construir_desde_menu = false;
    return screen;
}

bool ui_media_home(void)
{
    if (nav_actual_es(PANT_FOTOS) || nav_actual_es(PANT_VIDEOS) ||
        nav_actual_es(PANT_FOTOS_BROWSER) || nav_actual_es(PANT_VIDEOS_BROWSER) ||
        nav_actual_es(PANT_FOTO_VIEWER) || nav_actual_es(PANT_VIDEO_VIEWER)) {
        /* Home from any media sub-screen exits the whole media workflow. */
        nav_reiniciar();
        return true;
    }
    return false;
}