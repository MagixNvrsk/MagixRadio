/**
 * System utilities for the simulator: time, random numbers, and settings.
 *
 * Settings are stored in ajustes.json in the directory from which the
 * simulator is launched (override with the RADIO_AJUSTES environment variable).
 * On the device, settings are stored in NVS (Non-Volatile Storage).
 */
#include "hal.h"

#include <cstring>
#include <random>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static const char *ruta_ajustes(void)
{
    const char *ruta = getenv("RADIO_AJUSTES");
    return ruta ? ruta : "ajustes.json";
}

bool hal_hora(int *hora, int *minuto)
{
    time_t ahora = time(NULL);
    struct tm *local = localtime(&ahora);
    if (local == NULL) {
        return false;
    }
    *hora = local->tm_hour;
    *minuto = local->tm_min;
    return true;
}

bool hal_fecha(int *anio, int *mes, int *dia, int *dia_semana)
{
    time_t ahora = time(NULL);
    struct tm *local = localtime(&ahora);
    if (local == NULL) {
        return false;
    }
    *anio = local->tm_year + 1900;
    *mes = local->tm_mon + 1;
    *dia = local->tm_mday;
    *dia_semana = local->tm_wday;
    return true;
}

void hal_zona_horaria_regla(const char *regla)
{
    (void)regla; /* The simulator uses the host's local timezone. */
}

void hal_zona_horaria_restaurar(void)
{
    /* The simulator uses the host's local timezone. */
}

void hal_zona_horaria(int segundos)
{
    (void)segundos;  /* The simulator uses the PC's local time. */
}

/* Approximation: uses the offset from UTC in the rule ("CET-1...", "JST-9"...)
 * and does not account for daylight saving time. */
bool hal_hora_en(const char *regla, int *hora, int *minuto)
{
    const char *p = regla;
    if (*p == '<') {
        p = strchr(p, '>');
        p = p != NULL ? p + 1 : regla;
    }
    while (*p && !(*p == '-' || *p == '+' || (*p >= '0' && *p <= '9'))) {
        p++;
    }
    int horas = 0, minutos = 0;
    sscanf(p, "%d:%d", &horas, &minutos);
    time_t ahora = time(NULL) - (horas * 3600 + (horas < 0 ? -minutos : minutos) * 60);
    struct tm *t = gmtime(&ahora);
    *hora = t->tm_hour;
    *minuto = t->tm_min;
    return true;
}

/* In the simulator, station data is regenerated with the PC tools. */
static EstadoActualizar estado_actualizar = ACT_NADA;

void hal_actualizar_comprobar(void)
{
    estado_actualizar = ACT_HAY_NUEVA;
}

void hal_actualizar_instalar(void)
{
    estado_actualizar = ACT_AL_DIA;
}

EstadoActualizar hal_actualizar_estado(uint8_t *progreso)
{
    *progreso = 0;
    return estado_actualizar;
}

const char *hal_actualizar_fecha(void)
{
    return "2026-11-07";
}

const char *hal_actualizar_error(void)
{
    return "Solo disponible en la radio";
}

void hal_reiniciar(void)
{
}

uint32_t hal_aleatorio(void)
{
    static std::mt19937 generador{std::random_device{}()};
    return generador();
}

char *hal_ajustes_leer(void)
{
    FILE *f = fopen(ruta_ajustes(), "rb");
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long largo = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *texto = (char *)malloc(largo + 1);
    if (texto != NULL) {
        size_t leidos = fread(texto, 1, largo, f);
        texto[leidos] = '\0';
    }
    fclose(f);
    return texto;
}

/* "My Stations": mis_emisoras.json next to ajustes.json. */
char *hal_mis_emisoras_leer(void)
{
    FILE *f = fopen("mis_emisoras.json", "rb");
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long tam = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *texto = (char *)malloc(tam + 1);
    if (texto != NULL) {
        texto[fread(texto, 1, tam, f)] = '\0';
    }
    fclose(f);
    return texto;
}

bool hal_mis_emisoras_guardar(const char *json)
{
    FILE *f = fopen("mis_emisoras.json", "wb");
    if (f == NULL) {
        return false;
    }
    bool ok = fputs(json, f) >= 0;
    fclose(f);
    return ok;
}

bool hal_ajustes_personalizados_leer(void)
{
    FILE *f = fopen("ajustes_modo.txt", "rb");
    if (f == NULL) return true;
    int c = fgetc(f);
    fclose(f);
    return c != '0';
}

void hal_ajustes_personalizados_guardar(bool usar)
{
    FILE *f = fopen("ajustes_modo.txt", "wb");
    if (f == NULL) return;
    fputc(usar ? '1' : '0', f);
    fclose(f);
}

bool hal_ajustes_guardar(const char *json)
{
    FILE *f = fopen(ruta_ajustes(), "wb");
    if (f == NULL) {
        return false;
    }
    fputs(json, f);
    fclose(f);
    return true;
}
