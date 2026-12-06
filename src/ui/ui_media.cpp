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
static lv_obj_t *photo_status;
static lv_obj_t *photo_play_button;
static char directory[120];
static char names[MEDIA_MAX][MEDIA_NAME];
static uint8_t types[MEDIA_MAX];
static uint8_t display_map[MEDIA_MAX];
static int count;
static int display_count;
static bool video_mode;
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

static void photo_screen_deleted(lv_event_t *e)
{
    (void)e;
    if (photo_timer != NULL) {
        lv_timer_del(photo_timer);
        photo_timer = NULL;
    }
    photo_free_pixels();
    photo_image = NULL;
    photo_status = NULL;
    photo_play_button = NULL;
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

static void photo_toggle_event(lv_event_t *e)
{
    (void)e;
    photo_slideshow = !photo_slideshow;
    if (photo_play_button != NULL) {
        lv_obj_t *label = lv_obj_get_child(photo_play_button, 0);
        if (label != NULL) lv_label_set_text(label, photo_slideshow ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    }
}

static void photo_back_event(lv_event_t *e);

static void photo_open(int file_index)
{
    photo_position = -1;
    for (int i = 0; i < display_count; ++i) {
        if (display_map[i] == file_index) {
            photo_position = i;
            break;
        }
    }
    if (photo_position < 0) return;

    /* The browser screen is replaced by the viewer; do not keep stale LVGL
     * child pointers that would be deleted with the old screen. */
    list = NULL;
    hint = NULL;
    lv_obj_t *viewer = comun_pantalla();
    screen = viewer;
    lv_obj_t *header = comun_cabecera(viewer, names[file_index], false, &title);
    lv_obj_t *back = comun_boton_cabecera(header, LV_SYMBOL_LEFT, photo_back_event);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);

    photo_image = lv_img_create(viewer);
    lv_obj_set_pos(photo_image, 0, ALTO_CABECERA + 2);
    photo_status = lv_label_create(viewer);
    lv_obj_set_width(photo_status, PHOTO_W - 16);
    lv_obj_set_style_text_color(photo_status, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_align(photo_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(photo_status);

    lv_obj_t *controls = lv_obj_create(viewer);
    lv_obj_remove_style_all(controls);
    lv_obj_set_size(controls, PHOTO_W, 36);
    lv_obj_align(controls, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(controls, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *prev = lv_btn_create(controls);
    lv_obj_set_size(prev, 56, 32);
    lv_obj_align(prev, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_add_event_cb(prev, photo_previous_event, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(prev), LV_SYMBOL_LEFT);

    photo_play_button = lv_btn_create(controls);
    lv_obj_set_size(photo_play_button, 56, 32);
    lv_obj_align(photo_play_button, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(photo_play_button, photo_toggle_event, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(photo_play_button), LV_SYMBOL_PAUSE);

    lv_obj_t *next = lv_btn_create(controls);
    lv_obj_set_size(next, 56, 32);
    lv_obj_align(next, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_add_event_cb(next, photo_next_event, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(next), LV_SYMBOL_RIGHT);

    photo_slideshow = true;
    photo_show_current();
    if (photo_timer != NULL) lv_timer_del(photo_timer);
    photo_timer = lv_timer_create(photo_timer_cb, PHOTO_SLIDE_MS, NULL);
    lv_obj_add_event_cb(viewer, photo_screen_deleted, LV_EVENT_DELETE, NULL);
    lv_scr_load_anim(viewer, LV_SCR_LOAD_ANIM_MOVE_LEFT, 120, 0, true);
}

static void media_load(void);

static void media_back(lv_event_t *e)
{
    (void)e;
    if (directory[0]) {
        char *slash = strrchr(directory, '/');
        if (slash) *slash = '\0';
        else directory[0] = '\0';
        media_load();
    } else {
        nav_atras();
    }
}

static void photo_back_event(lv_event_t *e)
{
    (void)e;
    lv_obj_t *browser = comun_pantalla();
    screen = browser;
    title = NULL;
    lv_obj_t *header = comun_cabecera(browser, TR("Photos", "Фото"), false, &title);
    lv_obj_t *back = comun_boton_cabecera(header, LV_SYMBOL_LEFT, media_back);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
    media_load();
    lv_scr_load_anim(browser, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 120, 0, true);
}

/* ---------- MJPEG video preview ---------- */
static lv_obj_t *video_image;
static lv_obj_t *video_status;
static lv_obj_t *video_controls;
static lv_obj_t *video_play_button;
static lv_obj_t *video_progress;
static lv_timer_t *video_frame_timer;
static lv_timer_t *video_hide_timer;
static bool video_playing;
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
    if (video_hide_timer != NULL) {
        lv_timer_reset(video_hide_timer);
        lv_timer_resume(video_hide_timer);
    }
}

static void video_hide_controls_cb(lv_timer_t *timer)
{
    (void)timer;
    if (video_controls != NULL) lv_obj_add_flag(video_controls, LV_OBJ_FLAG_HIDDEN);
    if (video_hide_timer != NULL) lv_timer_pause(video_hide_timer);
}

static void video_screen_deleted(lv_event_t *e)
{
    (void)e;
    if (video_frame_timer != NULL) {
        lv_timer_del(video_frame_timer);
        video_frame_timer = NULL;
    }
    if (video_hide_timer != NULL) {
        lv_timer_del(video_hide_timer);
        video_hide_timer = NULL;
    }
    avi_reader_close();
    if (video_image != NULL) lv_img_set_src(video_image, NULL);
    video_image = NULL;
    video_status = NULL;
    video_controls = NULL;
    video_play_button = NULL;
    video_progress = NULL;
    if (video_pixels != NULL) {
        free(video_pixels);
        video_pixels = NULL;
    }
    memset(&video_desc, 0, sizeof(video_desc));
    video_playing = false;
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

static void video_frame_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!video_playing) return;
    const uint8_t *jpeg = NULL;
    size_t jpeg_size = 0;
    if (!avi_reader_next(&jpeg, &jpeg_size)) {
        video_playing = false;
        video_set_play_icon();
        if (video_status != NULL) {
            lv_label_set_text(video_status, TR("End of video", "Видео завершено"));
            lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
        }
        if (video_frame_timer != NULL) lv_timer_pause(video_frame_timer);
        return;
    }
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
    if (video_progress != NULL && video_info.total_frames > 0) {
        uint32_t value = avi_reader_frames_read() * 1000U / video_info.total_frames;
        if (value > 1000) value = 1000;
        lv_bar_set_value(video_progress, (int)value, LV_ANIM_OFF);
    }
    if (video_status != NULL) lv_obj_add_flag(video_status, LV_OBJ_FLAG_HIDDEN);
}

static void video_open(int file_index);

static void video_move(int direction)
{
    if (display_count <= 0 || video_position < 0) return;
    int p = video_position + direction;
    while (p >= 0 && p < display_count) {
        int file_index = display_map[p];
        if (types[file_index] == HAL_SD_AVI) {
            video_open(file_index);
            return;
        }
        p += direction;
    }
}

static void video_previous_event(lv_event_t *e)
{
    (void)e;
    video_move(-1);
}

static void video_next_event(lv_event_t *e)
{
    (void)e;
    video_move(1);
}

static void video_toggle_event(lv_event_t *e)
{
    (void)e;
    video_playing = !video_playing;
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
    if (video_controls == NULL) return;
    if (lv_obj_has_flag(video_controls, LV_OBJ_FLAG_HIDDEN)) video_show_controls();
    else {
        lv_obj_add_flag(video_controls, LV_OBJ_FLAG_HIDDEN);
        if (video_hide_timer != NULL) lv_timer_pause(video_hide_timer);
    }
}

static void video_back_event(lv_event_t *e)
{
    (void)e;
    lv_obj_t *browser = comun_pantalla();
    screen = browser;
    list = NULL;
    hint = NULL;
    title = NULL;
    lv_obj_t *header = comun_cabecera(browser, TR("Video", "Видео"), false, &title);
    lv_obj_t *back = comun_boton_cabecera(header, LV_SYMBOL_LEFT, media_back);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
    media_load();
    lv_scr_load_anim(browser, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 120, 0, true);
}

static void video_open(int file_index)
{
    /* If another clip is already open, detach its delete handler before
     * replacing the shared decoder state with the next clip. */
    if (video_image != NULL) {
        if (screen != NULL) lv_obj_remove_event_cb(screen, video_screen_deleted);
        if (video_frame_timer != NULL) { lv_timer_del(video_frame_timer); video_frame_timer = NULL; }
        if (video_hide_timer != NULL) { lv_timer_del(video_hide_timer); video_hide_timer = NULL; }
        avi_reader_close();
        if (video_pixels != NULL) { free(video_pixels); video_pixels = NULL; }
        video_image = NULL;
    }
    video_position = -1;
    for (int i = 0; i < display_count; ++i) {
        if (display_map[i] == file_index) { video_position = i; break; }
    }
    list = NULL;
    hint = NULL;
    video_image = NULL;
    video_status = NULL;
    video_controls = NULL;
    video_play_button = NULL;
    video_progress = NULL;
    video_pixels = NULL;
    memset(&video_desc, 0, sizeof(video_desc));

    char path[160];
    hal_sd_ruta(directory, names[file_index], path, sizeof(path));
    bool opened = avi_reader_open(path, &video_info);

    lv_obj_t *viewer = comun_pantalla();
    screen = viewer;
    lv_obj_t *header = comun_cabecera(viewer, names[file_index], false, &title);
    lv_obj_t *back = comun_boton_cabecera(header, LV_SYMBOL_LEFT, video_back_event);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);

    video_image = lv_img_create(viewer);
    lv_obj_set_pos(video_image, 0, ALTO_CABECERA + 2);
    lv_obj_add_flag(video_image, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(video_image, video_image_tap, LV_EVENT_CLICKED, NULL);

    video_status = lv_label_create(viewer);
    lv_obj_set_width(video_status, PHOTO_W - 16);
    lv_obj_set_style_text_color(video_status, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_obj_set_style_text_align(video_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(video_status);

    video_progress = lv_bar_create(viewer);
    lv_obj_set_size(video_progress, PHOTO_W - 20, 4);
    lv_obj_align(video_progress, LV_ALIGN_BOTTOM_MID, 0, -36);
    lv_bar_set_range(video_progress, 0, 1000);
    lv_bar_set_value(video_progress, 0, LV_ANIM_OFF);

    video_controls = lv_obj_create(viewer);
    lv_obj_remove_style_all(video_controls);
    lv_obj_set_size(video_controls, PHOTO_W, 34);
    lv_obj_align(video_controls, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_clear_flag(video_controls, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *previous = lv_btn_create(video_controls);
    lv_obj_set_size(previous, 48, 30);
    lv_obj_align(previous, LV_ALIGN_LEFT_MID, 42, 0);
    lv_obj_add_event_cb(previous, video_previous_event, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(previous), LV_SYMBOL_LEFT);

    video_play_button = lv_btn_create(video_controls);
    lv_obj_set_size(video_play_button, 56, 30);
    lv_obj_center(video_play_button);
    lv_obj_add_event_cb(video_play_button, video_toggle_event, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(video_play_button), LV_SYMBOL_PAUSE);

    lv_obj_t *next = lv_btn_create(video_controls);
    lv_obj_set_size(next, 48, 30);
    lv_obj_align(next, LV_ALIGN_RIGHT_MID, -42, 0);
    lv_obj_add_event_cb(next, video_next_event, LV_EVENT_CLICKED, NULL);
    lv_label_set_text(lv_label_create(next), LV_SYMBOL_RIGHT);

    video_playing = opened;
    if (opened) {
        uint32_t period = video_info.frame_interval_us / 1000U;
        if (period < 15) period = 15;
        if (period > 250) period = 250;
        const uint8_t *jpeg = NULL;
        size_t jpeg_size = 0;
        if (avi_reader_next(&jpeg, &jpeg_size) && video_decode(jpeg, jpeg_size)) {
            if (video_status != NULL) {
                lv_label_set_text(video_status,
                    TR("MJPEG preview · audio not enabled yet", "Просмотр MJPEG · звук пока не подключён"));
                lv_obj_clear_flag(video_status, LV_OBJ_FLAG_HIDDEN);
            }
            video_frame_timer = lv_timer_create(video_frame_cb, period, NULL);
        } else {
            video_playing = false;
            lv_label_set_text(video_status,
                TR("No readable MJPEG frames in this AVI", "В AVI не найдены читаемые MJPEG-кадры"));
        }
    } else {
        lv_label_set_text(video_status,
            TR("Unsupported AVI: expected MJPEG video", "Неподдерживаемый AVI: нужен MJPEG"));
    }
    video_set_play_icon();
    video_hide_timer = lv_timer_create(video_hide_controls_cb, 2200, NULL);
    lv_obj_add_event_cb(viewer, video_screen_deleted, LV_EVENT_DELETE, NULL);
    lv_scr_load_anim(viewer, LV_SCR_LOAD_ANIM_MOVE_LEFT, 120, 0, true);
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
        return;
    }

    if (!video_mode && types[index] == HAL_SD_JPEG) {
        photo_open(index);
        return;
    }
    if (video_mode && types[index] == HAL_SD_AVI) {
        video_open(index);
        return;
    }
}

static void media_load(void)
{
    count = hal_sd_medias(directory, names, types, MEDIA_MAX);
    if (title != NULL) {
        const char *name = directory[0] ? strrchr(directory, '/') : NULL;
        lv_label_set_text(title, directory[0] ? (name ? name + 1 : directory)
                                               : (video_mode ? TR("Video", "Видео") : TR("Photos", "Фото")));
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
    lv_obj_set_height(list, PANTALLA_ALTO - ALTO_CABECERA - 22);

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
            comun_lista_agregar(list, icon, names[i], NULL, false);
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
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_set_style_text_font(hint, &radio_14, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(COLOR_SECUNDARIO), 0);
    lv_label_set_text(hint, video_mode
        ? TR("AVI / MJPEG", "AVI / MJPEG")
        : TR("JPEG photos · 4 s slideshow", "JPEG · слайд-шоу 4 с"));
}

static lv_obj_t *media_screen(bool videos)
{
    video_mode = videos;
    list = NULL;
    title = NULL;
    hint = NULL;
    photo_image = NULL;
    photo_status = NULL;
    photo_play_button = NULL;
    count = 0;
    display_count = 0;
    directory[0] = '\0';
    screen = comun_pantalla();
    lv_obj_t *header = comun_cabecera(screen,
        videos ? TR("Video", "Видео") : TR("Photos", "Фото"), false, &title);
    lv_obj_t *back = comun_boton_cabecera(header, LV_SYMBOL_LEFT, media_back);
    lv_obj_align(back, LV_ALIGN_LEFT_MID, 0, 0);
    media_load();
    return screen;
}

lv_obj_t *pantalla_fotos(void) { return media_screen(false); }
lv_obj_t *pantalla_videos(void) { return media_screen(true); }
