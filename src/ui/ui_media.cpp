/**
 * SD media browsers for photographs and AVI clips.
 * Playback/decoding is implemented by the dedicated media engines.
 */
#include "nav.h"
#include "common.h"
#include "hal.h"
#include "language.h"

#include <lvgl.h>
#include <stdio.h>
#include <string.h>

#define MEDIA_MAX 60
#define MEDIA_NAME 72

static lv_obj_t *screen;
static lv_obj_t *list;
static lv_obj_t *title;
static lv_obj_t *hint;
static char directory[120];
static char names[MEDIA_MAX][MEDIA_NAME];
static uint8_t types[MEDIA_MAX];
static uint8_t display_map[MEDIA_MAX];
static int count;
static int display_count;
static bool video_mode;
static int extra_rows;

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

    if (hint != NULL) {
        lv_label_set_text(hint, video_mode
            ? TR("AVI playback engine is being added", "Модуль AVI-плеера ещё разрабатывается")
            : TR("JPEG slideshow engine is being added", "Модуль просмотра JPEG ещё разрабатывается"));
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
        : TR("JPEG photos", "Фотографии JPEG"));
}

static lv_obj_t *media_screen(bool videos)
{
    video_mode = videos;
    list = NULL;
    title = NULL;
    hint = NULL;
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
