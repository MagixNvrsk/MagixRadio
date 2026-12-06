/**
 * Red en el simulador: el PC ya está conectado. El portal solo se simula
 * para poder ver y probar su pantalla.
 */
#include "hal.h"

#include <stdlib.h>
#include <string.h>

static EstadoRed estado = RED_CONECTADA;

EstadoRed hal_red_estado(void)
{
    return estado;
}

/* Para probar el icono de WiFi: RADIO_WIFI=-80 (débil), RADIO_WIFI=0 (sin conexión) */
int hal_red_senal(void)
{
    const char *valor = getenv("RADIO_WIFI");
    if (valor == NULL || valor[0] == '\0') {
        return -50;
    }
    return atoi(valor);
}

static bool cortes_borrados = false;

uint16_t hal_red_cortes(void)
{
    const char *valor = getenv("RADIO_WIFI");
    return (!cortes_borrados && valor != NULL && atoi(valor) == 0 && valor[0] == '0') ? 1 : 0;
}

void hal_red_cortes_borrar(void)
{
    cortes_borrados = true;
}

const char *hal_red_portal(void)
{
    return "RadioMundial-PC00";
}

/* The PC simulator does not model Wi-Fi disconnect reasons. */
int hal_red_motivo_fallo(void)
{
    return 0;
}

void hal_red_configurar(void)
{
    estado = RED_PORTAL;
}

void hal_red_cancelar(void)
{
    estado = RED_CONECTADA;
}

/* ---------- Скан сетей и прямое подключение (имитация) ---------- */

static const char *REDES_PC[] = {"MiCasa", "Vecino-2.4G", "CafeBar"};

static int paso_scan;

void hal_red_scan(void)
{
    paso_scan = 0;
}

int hal_red_scan_resultado(void)
{
    if (paso_scan == 0) {
        paso_scan = 1;
        return -1;  /* «ещё ищем», как на плате */
    }
    return 3;
}

void hal_red_scan_red(int n, char *ssid, size_t n_ssid, int *senal, bool *abierta)
{
    strncpy(ssid, REDES_PC[n], n_ssid - 1);
    ssid[n_ssid - 1] = '\0';
    *senal = -50 - n * 12;
    *abierta = n == 2;
}

void hal_red_conectar(const char *ssid, const char *clave)
{
    (void)ssid;
    (void)clave;
    estado = RED_CONECTADA;  /* в симуляторе подключаемся сразу */
}
