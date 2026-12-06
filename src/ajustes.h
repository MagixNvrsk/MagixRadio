/**
 * Settings persisted between sessions: volume, last station, favourites,
 * and sleep timeout. Stored as JSON through the hardware abstraction layer.
 */
#pragma once

#include "datos.h"

#include <stdint.h>

#define MAX_FAVORITOS 20
#define MAX_RECIENTES 10
#define MAX_FALLOS 40
#define MAX_ALARMAS 5

/* Station and its country */
typedef struct {
    Emisora emisora;
    char pais[3];
    char nombre_pais[48];
} EmisoraGuardada;

typedef struct {
    uint8_t hora, minuto;
    uint8_t dias;             /* bit 0 domingo .. bit 6 sábado; 0 = una vez */
    bool activa;
    uint8_t volumen;          /* 0..100, al que llega al sonar */
    bool con_emisora;         /* false: suena la última emisora escuchada */
    bool amanecer;            /* el LED sube poco a poco antes de sonar */
    EmisoraGuardada emisora;
} Alarma;

/* Station that failed to play: only a URL fingerprint is needed */
typedef struct {
    uint32_t resumen;
    uint8_t veces;
} FalloEmisora;

typedef struct {
    uint8_t volumen;          /* 0..100 */
    uint16_t reposo_s;        /* segundos sin tocar hasta el reposo (0 = nunca) */
    bool reanudar;            /* al arrancar, volver a poner la última emisora */
    bool sonaba;              /* la última vez sonaba: si el usuario la paró, al
                                 arrancar (o tras un reinicio) no vuelve a sonar */
    bool idioma_elegido;      /* false: el primer arranque pregunta el idioma */
    bool ruso;                /* true: Russian; false: English */
    uint8_t luz;              /* ModoLuz (luz.h): apagada, estado o al ritmo */
    uint8_t luz_brillo;       /* intensidad del LED: 0 baja, 1 media, 2 alta */
    bool salida_externa;      /* audio por un DAC externo (I2S) en lugar del altavoz */
    bool bateria_vista;       /* alguna vez hubo batería conectada: solo entonces se
                                 avisa de que el interruptor está apagado */
    bool hay_ultima;
    EmisoraGuardada ultima;
    EmisoraGuardada favoritos[MAX_FAVORITOS];
    uint8_t num_favoritos;
    EmisoraGuardada recientes[MAX_RECIENTES];  /* la más reciente, primero */
    uint8_t num_recientes;
    FalloEmisora fallos[MAX_FALLOS];  /* el más antiguo, primero */
    uint8_t num_fallos;
    Alarma alarmas[MAX_ALARMAS];
    uint8_t num_alarmas;
    /* Location for weather and time. false: automatic, based on the connection IP
     * (some providers return a distant city); true: the city selected by the user. */
    bool ubicacion_fija;
    char ciudad[40];
    float latitud, longitud;
} Ajustes;

extern Ajustes ajustes;

/* Load saved settings, or use factory defaults if none exist. */
void ajustes_cargar(void);

/* Save settings. */
void ajustes_guardar(void);

/* Change the interface language and save it. */
void ajustes_poner_idioma(bool ruso);

/* Remember the currently playing station and save settings. */
void ajustes_recordar_ultima(const Emisora *emisora, const Pais *pais);

/* The user stopped playback: do not resume automatically at startup. */
void ajustes_recordar_parada(void);

/* A station failed despite a working Wi-Fi connection: record and save it. */
void ajustes_anotar_fallo(const char *url);

/* A station played successfully again: clear its failure history. */
void ajustes_olvidar_fallo(const char *url);

/* true if it failed repeatedly; move it to the bottom and dim it. */
bool ajustes_emisora_floja(const char *url);

/* true if the URL is in the favourites list. */
bool ajustes_es_favorito(const char *url);

/* Add or remove a station from favourites and save.
 * Return true if it is now a favourite. Do not add if the list is full. */
bool ajustes_alternar_favorito(const Emisora *emisora, const Pais *pais);
