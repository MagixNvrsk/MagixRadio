#include "script_pc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Touch duration: long enough for LVGL to register a press. */
#define TOUCH_DURATION 120

static FILE *script_file;
static uint32_t wait_until;
static uint32_t touch_until;
static int touch_x, touch_y;
/* Drag from (touch_x, touch_y) to (end_x, end_y) between
 * drag_started and touch_until. */
static uint32_t drag_started;
static int end_x, end_y;
static bool dragging;
static char screenshot_name[256];

void guion_iniciar(void)
{
    const char *path = getenv("RADIO_GUION");
    if (path == NULL) {
        return;
    }
    script_file = fopen(path, "r");
    if (script_file == NULL) {
        fprintf(stderr, "Cannot open script %s\\n", path);
    }
}

bool guion_atender(uint32_t now, int *x, int *y, bool *pressed, bool *quit)
{
    if (script_file == NULL) {
        return false;
    }

    /* Keep the touch active for its full duration. */
    if (now < touch_until) {
        *x = touch_x;
        *y = touch_y;
        if (dragging) {
            float progress = (float)(now - drag_started) / (float)(touch_until - drag_started);
            *x = touch_x + (int)((end_x - touch_x) * progress);
            *y = touch_y + (int)((end_y - touch_y) * progress);
        }
        *pressed = true;
        return true;
    }
    if (dragging) {
        dragging = false;
        touch_x = end_x;
        touch_y = end_y;
    }

    if (now >= wait_until && screenshot_name[0] == '\\0') {
        char line[300];
        if (fgets(line, sizeof(line), script_file) == NULL) {
            fclose(script_file);
            script_file = NULL;
            return false;
        }
        int a, b, c, d, duration;
        char name[256];
        if (sscanf(line, "drag %d %d %d %d %d", &a, &b, &c, &d, &duration) == 5 ||
            sscanf(line, "arrastra %d %d %d %d %d", &a, &b, &c, &d, &duration) == 5) {
            touch_x = a;
            touch_y = b;
            end_x = c;
            end_y = d;
            drag_started = now;
            touch_until = now + duration;
            dragging = true;
            wait_until = touch_until + 50;
            printf("[script] drag %d %d -> %d %d in %d ms\\n", a, b, c, d, duration);
        } else if (sscanf(line, "hold %d %d %d", &a, &b, &duration) == 3 ||
                   sscanf(line, "mantener %d %d %d", &a, &b, &duration) == 3) {
            touch_x = a;
            touch_y = b;
            touch_until = now + duration;
            wait_until = touch_until + 50;
            printf("[script] hold %d %d for %d ms\\n", a, b, duration);
        } else if (sscanf(line, "wait %d", &a) == 1 ||
                   sscanf(line, "espera %d", &a) == 1) {
            wait_until = now + a;
        } else if (sscanf(line, "tap %d %d", &a, &b) == 2 ||
                   sscanf(line, "toca %d %d", &a, &b) == 2) {
            touch_x = a;
            touch_y = b;
            touch_until = now + TOUCH_DURATION;
            wait_until = touch_until + 50;
            printf("[script] tap %d %d\\n", a, b);
        } else if (sscanf(line, "capture %255s", name) == 1 ||
                   sscanf(line, "captura %255s", name) == 1) {
            strcpy(screenshot_name, name);
        } else if (strncmp(line, "quit", 4) == 0 || strncmp(line, "salir", 5) == 0) {
            *quit = true;
        }
    }

    *x = touch_x;
    *y = touch_y;
    *pressed = false;
    return true;
}

const char *guion_captura_pendiente(void)
{
    return screenshot_name[0] ? screenshot_name : NULL;
}

void guion_captura_hecha(void)
{
    printf("[script] capture %s\\n", screenshot_name);
    screenshot_name[0] = '\\0';
}
