/**
 * Settings persisted between sessions: volume, last station, favourites,
 * and sleep timeout. Stored as JSON through the hardware abstraction layer.
 */
#pragma once

#include "data.h"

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
    uint8_t dias;             /* bit 0 Sunday .. bit 6 Saturday; 0 = once */
    bool activa;
    uint8_t volumen;          /* 0..100, al que llega al sonar */
    bool con_emisora;         /* false: play the last station listened to */
    bool amanecer;            /* LED brightness gradually increases before the alarm rings */
    EmisoraGuardada emisora;
} Alarma;

/* Station that failed to play: only a URL fingerprint is needed */
typedef struct {
    uint32_t resumen;
    uint8_t veces;
} FalloEmisora;

typedef struct {
    uint8_t volumen;          /* 0..100 */
    uint16_t reposo_s;        /* seconds without input before sleep (0 = never) */
    bool reanudar;            /* resume the last station on startup */
    bool sonaba;              /* whether playback was active at shutdown */
    uint8_t modo_ultimo;      /* 1 = internet radio, 2 = SD MP3 */
    char ultimo_mp3[256];     /* full path of the last selected SD track */
    char ultima_foto[160];    /* full path of the last selected SD photo */
    char ultimo_video[160];   /* full path of the last selected SD video */
    bool idioma_elegido;      /* false: ask for the language on first startup */
    bool ruso;                /* true: Russian; false: English */
    uint8_t luz;              /* ModoLuz (luz.h): apagada, estado o al ritmo */
    uint8_t luz_brillo;       /* LED brightness: 0 low, 1 medium, 2 high */
    bool salida_externa;      /* audio through an external DAC (I2S) instead of the speaker */
    bool bateria_vista;       /* a battery has been connected at least once; only then warn that
                                 its power switch is off */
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
    char codigo_pais[3];    /* IANA country code for the selected city/IP region */
    bool horario_verano;    /* apply the POSIX daylight-saving transition rules */
    bool zastavka_foto;    /* sleep screen cycles through JPEG photos on the SD card */
    float latitud, longitud;
} Ajustes;

extern Ajustes ajustes;

/* Load saved settings, or use factory defaults if none exist. */
void ajustes_cargar(void);

/* Mark settings dirty; the main loop persists them after a quiet period. */
void ajustes_guardar(void);
void ajustes_guardar_atender(void);

bool ajustes_usa_personalizados(void);
void ajustes_personalizados_poner(bool usar);

/* Change the interface language and save it. */
void ajustes_poner_idioma(bool ruso);

/* Remember the currently playing station and save settings. */
void ajustes_recordar_ultima(const Emisora *emisora, const Pais *pais);

/* The user stopped playback: do not resume automatically at startup. */
void ajustes_recordar_parada(void);
void ajustes_recordar_modo(uint8_t modo);
void ajustes_recordar_mp3(const char *ruta);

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
