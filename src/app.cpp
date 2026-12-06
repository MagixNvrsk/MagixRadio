/**
 * Bucle principal común al PC y a la placa.
 */
#include "app.h"
#include "alarms.h"
#include "hal.h"
#include "light.h"
#include "radio_time.h"
#include "ui/nav.h"
#include "ui/ui.h"

#include <lvgl.h>
#include <stdio.h>

void app_inicio(void)
{
    printf("[boot] app: lv_init start\n");
    lv_init();
    printf("[boot] app: display init start\n");
    hal_pantalla_init();
    printf("[boot] app: display init complete; UI init start\n");
    ui_inicio();
    printf("[boot] app: UI init complete\n");
}

bool app_bucle(void)
{
    if (!hal_atender()) {
        return false;
    }
    /* LVGL redibuja, lee el táctil y ejecuta sus temporizadores */
    uint32_t espera = lv_timer_handler();
    luz_atender();
    tiempo_atender();
    alarmas_atender();
    nav_atender();
    hal_esperar(espera < 5 ? espera : 5);
    return true;
}
