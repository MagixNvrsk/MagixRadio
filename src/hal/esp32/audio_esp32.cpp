/**
 * Audio en la placa con la librería ESP32-audioI2S (schreibfaul1).
 *
 * FNK0104, dos salidas (se elige en Ajustes):
 *  - Altavoz integrado: I2S hacia el códec ES8311 (24 bits), configurado por
 *    I2C, y de ahí al amplificador (AUDIO_EN = GPIO1, a nivel bajo). El
 *    volumen lo baja el códec, no la librería: así no se pierde calidad.
 *  - DAC externo (PCM5102A o UDA1334A) por el conector P3, hacia un
 *    amplificador más potente. Estos DAC no tienen volumen: se aplica en
 *    las muestras, y el amplificador integrado se queda apagado.
 *
 * La librería necesita que se llame a audio.loop() muy a menudo, así que
 * vive en una tarea propia en el núcleo 0 (el de la WiFi); la interfaz
 * corre en el núcleo 1. Las órdenes de la interfaz se pasan a la tarea con
 * un cerrojo (mutex).
 */
#include "hal.h"
#include "board.h"

#include <Arduino.h>
#include <Audio.h>
#include <driver/i2s.h>
#include <esp_timer.h>
#include <freertos/stream_buffer.h>
#include <LittleFS.h>
#ifdef TARJETA_SDMMC
#include <SD_MMC.h>
#define FS_TARJETA SD_MMC
#else
#include <SD.h>
#define FS_TARJETA SD
#endif
#include <WiFi.h>
#include <esp_heap_caps.h>

#include "es8311.h"

/* Si no empieza a sonar en este tiempo, se da por fallida */
#define TIEMPO_MAX_CONEXION 12000

/* Tiempo máximo esperando a que conecte la WiFi antes de dar error */
#define TIEMPO_ESPERA_WIFI 60000

static bool esperando_wifi = false;

/* Memoria interna mínima para crear el audio (búferes y decodificador) */
#define MEMORIA_MINIMA_AUDIO (60 * 1024)

static Audio *audio;
static SemaphoreHandle_t cerrojo;

/* Órdenes pendientes de la interfaz (protegidas por el cerrojo) */
static char url_pedida[256];
static bool hay_url_pedida = false;
static bool parar_pedido = false;
static bool tono_pedido = false;
static bool preparar_pedido = false;
static int volumen_pedido = -1;
static int salida_pedida = -1;  /* 0 integrado, 1 externo, -1 nada pedido */
static char ruta_pedida[256];   /* mp3 с карты памяти */
static bool hay_ruta_pedida = false;
static bool pausa_pedida = false;
static bool seek_pedido = false;
static uint16_t seek_segundo_pedido = 0;

/* PCM AVI is streamed through the I2S driver already owned by Audio; no MP3 sidecar. */
static StreamBufferHandle_t pcm_stream;
static bool pcm_start_pedido;
static bool pcm_stop_pedido;
static bool pcm_pause_pedido;
static bool pcm_pause_valor;
static uint32_t pcm_frecuencia_pedida = 22050;
static volatile bool pcm_activo;
static volatile bool pcm_pausado;
static volatile uint32_t pcm_muestras_pendientes;
static volatile uint32_t pcm_muestras_escritas;
static uint32_t pcm_frecuencia_salida = 44100;
static uint32_t pcm_fase_remuestreo;
static esp_timer_handle_t pcm_clock_timer;
static portMUX_TYPE pcm_clock_mux = portMUX_INITIALIZER_UNLOCKED;
static int64_t pcm_start_us;
static int64_t pcm_pause_us;
static bool pcm_clock_started;
static uint32_t pcm_source_rate = 22050;


/* Estado (lo escribe la tarea de audio y lo lee la interfaz) */
static volatile EstadoAudio estado = AUDIO_PARADO;
static volatile bool sonido_detectado = false;
static volatile bool fin_de_stream = false;
static bool en_tono = false;  /* suena el tono de emergencia (solo en la tarea) */
static volatile bool modo_archivo = false;      /* играет mp3 с карты, а не станция */
static volatile bool en_pausa = false; /* mp3 с карты на паузе */
static volatile uint32_t pos_seg;       /* позиция и длина текущего MP3, в секундах */
static volatile uint32_t len_seg;
static uint32_t inicio_conexion;
static uint32_t secuencia_solicitud_audio;
static char titulo[160];

/* El cerrojo se crea en la primera llamada: la interfaz puede pedir cosas
 * (p. ej. el volumen guardado) antes de que arranque la tarea de audio, y
 * esas órdenes quedan pendientes hasta entonces. */
static void preparar_cerrojo(void)
{
    if (cerrojo == NULL) {
        cerrojo = xSemaphoreCreateMutex();
    }
}

/* ---------- Salida de audio de cada placa ---------- */


static bool salida_externa = false;  /* la salida en uso (solo la tarea la cambia) */

/* Ganancia de las muestras con el DAC externo, en coma fija: 32768 = x1.
 * Llega hasta x2 porque la librería divide las muestras entre dos antes de
 * sus filtros (deja 6 dB de margen); con x2 se recupera la escala completa. */
static volatile int32_t ganancia = 32768;

static es8311_handle_t codec;
static uint32_t frecuencia_codec;  /* frecuencia de muestreo configurada */

/* El códec en esclavo: recibe del ESP32 el reloj maestro (MCLK, 256 veces la
 * frecuencia de muestreo) y los datos por I2S. El bus I2C ya lo ha abierto
 * el táctil (Wire, puerto 0). */
static void preparar_salida(void)
{
    if (salida_externa) {
        Serial.println("[audio] salida: DAC externo (conector P3)");
        return;  /* el DAC externo no necesita configuración */
    }
    if (codec == NULL) {
        codec = es8311_create(I2C_NUM_0, ES8311_ADDRESS_0);
    }
    const es8311_clock_config_t reloj = {
        .mclk_inverted = false,
        .sclk_inverted = false,
        .mclk_from_mclk_pin = true,
        .mclk_frequency = 44100 * 256,
        .sample_frequency = 44100,
    };
    esp_err_t resultado = codec == NULL ? ESP_ERR_NO_MEM :
        es8311_init(codec, &reloj, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16);
    if (resultado != ESP_OK) {
        Serial.printf("[audio] ES8311 init FALLÓ: 0x%x\n", (unsigned)resultado);
        return;
    }
    frecuencia_codec = 44100;
    Serial.println("[audio] códec ES8311 listo");
}

/* Cada emisora puede venir a otra frecuencia (22,05, 44,1, 48 kHz...): los
 * divisores del códec se ajustan a la que está usando la librería */
static void seguir_frecuencia(Audio *a)
{
    uint32_t fs = a->getSampleRate();
    if (!salida_externa && codec != NULL && fs >= 8000 && fs != frecuencia_codec) {
        if (es8311_sample_frequency_config(codec, fs * 256, fs) == ESP_OK) {
            Serial.printf("[audio] códec a %u Hz\n", (unsigned)fs);
        }
        frecuencia_codec = fs;
    }
}

/* Pines del I2S hacia la salida en uso. Se puede llamar también con la
 * librería ya creada: la librería admite cambiar los pines en caliente
 * (solo re-enruta las señales por la matriz de GPIO). */
static bool pines_salida(Audio *a)
{
    bool pines_ok;
    if (salida_externa) {
        Serial.println("[audio] salida: DAC externo (conector P3)");
        pines_ok = a->setPinout(PIN_EXT_BCK, PIN_EXT_WS, PIN_EXT_DOUT);  // sin MCLK
        Serial.printf("[audio] I2S pinout externo BCK=%d WS=%d DOUT=%d: %s\n",
                      PIN_EXT_BCK, PIN_EXT_WS, PIN_EXT_DOUT, pines_ok ? "OK" : "FALLO");
    } else {
        // Al cambiar de externa a salida, ambas interfaces emiten sonido. Esto lo evita.
        pinMode(PIN_EXT_BCK, INPUT);
        pinMode(PIN_EXT_WS, INPUT);
        pinMode(PIN_EXT_DOUT, INPUT);

        Serial.println("[audio] salida: códec ES8311 (altavoz integrado)");
        pines_ok = a->setPinout(PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT, I2S_PIN_NO_CHANGE, PIN_I2S_MCK);
        Serial.printf("[audio] I2S pinout ES8311 BCK=%d WS=%d DOUT=%d MCK=%d: %s\n",
                      PIN_I2S_BCK, PIN_I2S_WS, PIN_I2S_DOUT, PIN_I2S_MCK, pines_ok ? "OK" : "FALLO");
    }
    a->setVolume(21);  // la librería al máximo: el volumen lo ponemos nosotros
    return pines_ok;
}

static Audio *nueva_libreria(void)
{
    Audio *a = new Audio(false);  // I2S hacia un DAC (el códec o el externo)
    pines_salida(a);
    return a;
}

/* Volumen 0..100 de la interfaz al códec: de -44,5 dB a 0 dB en pasos de
 * medio decibelio (el oído percibe el volumen en decibelios); 0 = silencio.
 * En el controlador, 75 son 0 dB (por encima satura). */
static void poner_volumen(Audio *a, uint8_t v)
{
    (void)a;
    if (salida_externa) {
        /* Misma idea con el DAC externo: de -40 dB a +6 dB (escala
         * completa) en las muestras; 0 = silencio */
        ganancia = v == 0 ? 0 : (int32_t)(32768.0f * powf(10.0f, (-40.0f + 0.46f * v) / 20.0f));
        return;
    }
    if (codec != NULL) {
        int objetivo = v == 0 ? 0 : 40 + v * 35 / 100;
        int aplicado = -1;
        int leido = -1;
        esp_err_t escribir = es8311_voice_volume_set(codec, objetivo, &aplicado);
        esp_err_t leer = es8311_voice_volume_get(codec, &leido);
        Serial.printf("[audio][codec] ui_volume=%u target=%d write=%d applied=%d read=%d readback=%d\n",
                      (unsigned)v, objetivo, (int)escribir, aplicado, (int)leer, leido);
    }
}


static void amplificador(bool encendido)
{
    /* Con el DAC externo, el amplificador integrado se queda apagado */
    digitalWrite(PIN_AUDIO_EN, encendido && !salida_externa ? LOW : HIGH);  // activo a nivel bajo
}

/* ---------- Avisos de la librería ---------- */

static char ultimo_aviso[64] = "";

void audio_info(const char *info)
{
    Serial.printf("[audio] %s\n", info);
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    strncpy(ultimo_aviso, info, sizeof(ultimo_aviso) - 1);
    ultimo_aviso[sizeof(ultimo_aviso) - 1] = '\0';
    xSemaphoreGive(cerrojo);
    /* Al encontrar la primera trama MP3/AAC ya hay sonido */
    if (strstr(info, "syncword found") || strstr(info, "stream ready")) {
        sonido_detectado = true;
    }
}

/* Последнее техническое сообщение библиотеки (для диагностики на экране) */
const char *audio_ultimo_aviso(void)
{
    return ultimo_aviso;
}

void audio_showstreamtitle(const char *texto)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    strncpy(titulo, texto, sizeof(titulo) - 1);
    titulo[sizeof(titulo) - 1] = '\0';
    xSemaphoreGive(cerrojo);
}

void audio_eof_stream(const char *info)
{
    (void)info;
    fin_de_stream = true;
}

/* Cada muestra pasa por aquí justo antes de salir al DAC: se guarda el pico
 * para la luz «al ritmo». Dos canales de 16 bits en un uint32_t. */
static volatile uint16_t pico;
static volatile uint16_t pico_diagnostico;
static volatile uint16_t pico_etapa[3];
static volatile uint32_t muestras_i2s;

/* Called by the pinned ESP32-audioI2S patch at three points in playSample(). */
void audio_diag_stage(uint8_t etapa, int16_t izquierda, int16_t derecha)
{
    if (etapa >= 3) return;
    int32_t izq = izquierda;
    int32_t der = derecha;
    uint16_t nivel = (uint16_t)max(abs(izq), abs(der));
    if (nivel > pico_etapa[etapa]) pico_etapa[etapa] = nivel;
}

void audio_process_i2s(uint32_t *muestra, bool *seguir)
{
    muestras_i2s++;
    *seguir = true;
    int16_t izq = (int16_t)(*muestra & 0xFFFF);
    int16_t der = (int16_t)(*muestra >> 16);
    if (salida_externa) {
        /* volumen del DAC externo, recortando si se pasa de la escala */
        int32_t g = ganancia;
        izq = (int16_t)constrain(((int32_t)izq * g) >> 15, -32768, 32767);
        der = (int16_t)constrain(((int32_t)der * g) >> 15, -32768, 32767);
        *muestra = ((uint32_t)(uint16_t)der << 16) | (uint16_t)izq;
    }
    uint16_t m = (uint16_t)max(abs(izq), abs(der));
    if (m > pico) pico = m;
    if (m > pico_diagnostico) pico_diagnostico = m;
}

static uint32_t diagnostico_ultimo_ms;
static uint32_t diagnostico_muestras_previas;
static void diagnostico_audio(Audio *a)
{
    uint32_t ahora = millis();
    if (ahora - diagnostico_ultimo_ms < 5000) return;
    diagnostico_ultimo_ms = ahora;
    uint32_t total = muestras_i2s;
    uint32_t delta = total - diagnostico_muestras_previas;
    diagnostico_muestras_previas = total;
    uint16_t pico_muestra = pico_diagnostico;
    uint16_t pico_pre_iir = pico_etapa[0];
    uint16_t pico_post_iir = pico_etapa[1];
    uint16_t pico_post_gain = pico_etapa[2];
    pico_diagnostico = 0;
    pico_etapa[0] = pico_etapa[1] = pico_etapa[2] = 0;
    UBaseType_t stack_words = uxTaskGetStackHighWaterMark(NULL);
    Serial.printf("[audio][diag] PCM callbacks/5s=%u total=%u peak=%u pre_iir=%u post_iir=%u post_gain=%u rate=%u bits=%u ch=%u bitrate=%u inbuf=%u estado=%u heap=%u heap_min=%u psram=%u stack_min_bytes=%u\n",
                  (unsigned)delta, (unsigned)total, (unsigned)pico_muestra,
                  (unsigned)pico_pre_iir, (unsigned)pico_post_iir, (unsigned)pico_post_gain,
                  (unsigned)(a != NULL ? a->getSampleRate() : 0),
                  (unsigned)(a != NULL ? a->getBitsPerSample() : 0),
                  (unsigned)(a != NULL ? a->getChannels() : 0),
                  (unsigned)(a != NULL ? a->getBitRate() : 0),
                  (unsigned)(a != NULL ? a->inBufferFilled() : 0),
                  (unsigned)estado,
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
                  (unsigned)ESP.getFreePsram(),
                  (unsigned)(stack_words * sizeof(StackType_t)));
}

uint8_t audio_nivel(void)
{
    uint16_t p = pico;
    pico = 0;
    return estado == AUDIO_SONANDO ? (uint8_t)(p >> 7) : 0;
}

/* ---------- Tarea de audio (núcleo 0) ---------- */

static uint8_t volumen_actual = 70;

/* La librería se crea al terminar el logo o al pedir la primera emisora, no
 * al arrancar: durante el arranque la pantalla de bienvenida ocupa memoria
 * que luego se libera. Tampoco debe esperar más: si se creaba minutos
 * después, al saltar una alarma, la emisora conectaba pero no se oía.
 * Reserva 32 KB de búferes DMA para el I2S y, al conectar, unos
 * 30 KB más para el decodificador; si no hay memoria, se avisa en vez de
 * colgarse. */
static void informe_memoria_audio(const char *paso)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    Serial.printf("[memoria][audio] %s internal_free=%u internal_largest=%u dma_free=%u dma_largest=%u psram_free=%u heap_free=%u heap_min=%u\n",
                  paso,
                  (unsigned)heap_caps_get_free_size(caps),
                  (unsigned)heap_caps_get_largest_free_block(caps),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMinFreeHeap());
}

static bool crear_libreria(void)
{
    if (audio != NULL) {
        return true;
    }
    informe_memoria_audio("antes de crear Audio");
    size_t dma_libre = heap_caps_get_free_size(MALLOC_CAP_DMA);
    if (dma_libre < MEMORIA_MINIMA_AUDIO) {
        Serial.printf("[audio] NO HAY MEMORIA: quedan %u bytes de memoria DMA (hacen falta %u)\n",
                      (unsigned)dma_libre, (unsigned)MEMORIA_MINIMA_AUDIO);
        return false;
    }
    audio = nueva_libreria();
    informe_memoria_audio("despues de crear Audio");
    /* El códec se configura con el reloj (MCLK) ya en marcha, como en el
     * ejemplo de Freenove. Configurado sin reloj sonaba solo si la música
     * empezaba enseguida: tras esperar a oscuras una alarma, no sonaba. */
    preparar_salida();
    poner_volumen(audio, volumen_actual);
    audio->setConnectionTimeout(5000, 8000);
    Serial.printf("[audio] librería creada; memoria DMA libre %u\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
    return true;
}

static void pcm_clock_timer_cb(void *arg)
{
    TaskHandle_t task = (TaskHandle_t)arg;
    if (task != NULL) xTaskNotifyGive(task);
}

static bool pcm_clock_timer_create(void)
{
    if (pcm_clock_timer != NULL) return true;
    esp_timer_create_args_t args = {};
    args.callback = pcm_clock_timer_cb;
    args.arg = xTaskGetCurrentTaskHandle();
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "pcm-clock";
    return esp_timer_create(&args, &pcm_clock_timer) == ESP_OK;
}

static void pcm_wait_duration(uint32_t samples, uint32_t rate)
{
    if (rate == 0 || samples == 0) return;
    uint64_t duration_us = (uint64_t)samples * 1000000ULL / rate;
    if (duration_us == 0) return;
    if (pcm_clock_timer_create()) {
        (void)esp_timer_stop(pcm_clock_timer);
        (void)ulTaskNotifyTake(pdTRUE, 0);
        if (esp_timer_start_once(pcm_clock_timer, duration_us) == ESP_OK) {
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            return;
        }
    }
    vTaskDelay(pdMS_TO_TICKS((duration_us + 999ULL) / 1000ULL));
}

static void tarea_audio(void *parametro)
{
    (void)parametro;
    char url[256] = "";
    for (;;) {
        bool conectar = false, parar = false, tono = false;
        bool conectar_archivo = false, pausa = false, buscar_posicion = false;
        bool iniciar_pcm = false, detener_pcm = false, cambiar_pausa_pcm = false;
        bool pausar_pcm = false;
        bool conectar_por_cambio_salida = false;
        uint32_t solicitud_audio = 0;
        uint32_t frecuencia_pcm = 22050;
        uint16_t segundo_busqueda = 0;
        char ruta[256];
        ruta[0] = '\0';
        int volumen = -1;
        xSemaphoreTake(cerrojo, portMAX_DELAY);
        if (hay_url_pedida) {
            strcpy(url, url_pedida);
            hay_url_pedida = false;
            conectar = true;
            solicitud_audio = secuencia_solicitud_audio;
        }
        parar = parar_pedido;
        parar_pedido = false;
        tono = tono_pedido;
        tono_pedido = false;
        volumen = volumen_pedido;
        volumen_pedido = -1;
        bool preparar = preparar_pedido;
        preparar_pedido = false;
        int salida = salida_pedida;
        salida_pedida = -1;
        if (hay_ruta_pedida) {
            strcpy(ruta, ruta_pedida);
            hay_ruta_pedida = false;
            conectar_archivo = true;
        }
        pausa = pausa_pedida;
        pausa_pedida = false;
        buscar_posicion = seek_pedido;
        segundo_busqueda = seek_segundo_pedido;
        seek_pedido = false;
        iniciar_pcm = pcm_start_pedido;
        pcm_start_pedido = false;
        detener_pcm = pcm_stop_pedido;
        pcm_stop_pedido = false;
        cambiar_pausa_pcm = pcm_pause_pedido;
        pausar_pcm = pcm_pause_valor;
        pcm_pause_pedido = false;
        frecuencia_pcm = pcm_frecuencia_pedida;
        xSemaphoreGive(cerrojo);

        if (salida >= 0 && (salida == 1) != salida_externa) {
            /* Cambio de salida: la librería NO se destruye (recrearla falla
             * en la placa: el driver I2S no vuelve a instalar bien y hasta el
             * reinicio no suena por ninguna salida). Solo se cambian los
             * pines del I2S hacia la otra salida y, si sonaba algo, vuelve a
             * sonar por la nueva. */
            bool sonaba = !en_tono && (estado == AUDIO_SONANDO || estado == AUDIO_CONECTANDO);
            bool sonaba_tono = en_tono && estado == AUDIO_SONANDO;
            amplificador(false);
            salida_externa = salida == 1;
            if (audio != NULL) {
                audio->stopSong();
                pines_salida(audio);
                preparar_salida();  /* el códec, si la salida es la integrada */
                poner_volumen(audio, volumen_actual);
            }
            estado = AUDIO_PARADO;
            en_tono = false;
            if (sonaba && !conectar && !parar) {
                conectar = true;  // la misma emisora (url guarda la última)
                conectar_por_cambio_salida = true;
            }
            if (sonaba_tono && !parar) {
                tono = true;
            }
        }

        if (preparar) {
            crear_libreria();
        }
        if (volumen >= 0) {
            volumen_actual = volumen;
            if (audio != NULL) {
                poner_volumen(audio, volumen);
            }
        }
        if (parar && audio != NULL) {
            audio->stopSong();
            amplificador(false);
            estado = AUDIO_PARADO;
            en_tono = false;
            modo_archivo = false;
            en_pausa = false;
        }

        if (detener_pcm) {
            pcm_activo = false;
            pcm_pausado = false;
            pcm_muestras_pendientes = 0;
            if (pcm_stream != NULL) xStreamBufferReset(pcm_stream);
            if (audio != NULL) {
                audio->stopSong();
                i2s_zero_dma_buffer(I2S_NUM_0);
            }
            amplificador(false);
            estado = AUDIO_PARADO;
        }

        if (iniciar_pcm) {
            if (!crear_libreria()) {
                pcm_activo = false;
                estado = AUDIO_ERROR;
                Serial.println("[audio][PCM] no hay memoria para iniciar PCM");
            } else {
                audio->stopSong();
                esperando_wifi = false;
                en_tono = false;
                modo_archivo = false;
                en_pausa = false;
                i2s_port_t puerto_pcm = (i2s_port_t)audio->getI2sPort();
                i2s_zero_dma_buffer(puerto_pcm);
                /* Keep Audio's current I2S clock and its private sample-rate
                 * state in agreement. Resample 22050-Hz AVI PCM to that rate. */
                pcm_frecuencia_salida = audio->getSampleRate();
                if (pcm_frecuencia_salida == 0) {
                    pcm_frecuencia_salida = 44100;
                    esp_err_t reloj_pcm = i2s_set_clk(puerto_pcm, pcm_frecuencia_salida,
                        I2S_BITS_PER_SAMPLE_16BIT, I2S_CHANNEL_STEREO);
                    if (reloj_pcm != ESP_OK) {
                        pcm_activo = false;
                        estado = AUDIO_ERROR;
                        amplificador(false);
                        Serial.printf("[audio][PCM] no se pudo ajustar I2S: %d\\n", (int)reloj_pcm);
                        continue;
                    }
                }
                if (!salida_externa && codec != NULL &&
                    frecuencia_codec != pcm_frecuencia_salida &&
                    es8311_sample_frequency_config(codec, pcm_frecuencia_salida * 256U,
                                                   pcm_frecuencia_salida) == ESP_OK) {
                    frecuencia_codec = pcm_frecuencia_salida;
                }
                poner_volumen(audio, volumen_actual);
                pcm_muestras_pendientes = 0;
                pcm_muestras_escritas = 0;
                pcm_source_rate = frecuencia_pcm;
                pcm_fase_remuestreo = 0;
                portENTER_CRITICAL(&pcm_clock_mux);
                pcm_start_us = 0;
                pcm_pause_us = 0;
                pcm_clock_started = false;
                pcm_pausado = false;
                pcm_activo = true;
                portEXIT_CRITICAL(&pcm_clock_mux);
                estado = AUDIO_SONANDO;
                amplificador(true);
                Serial.printf("[audio][PCM] I2S listo: %u Hz, mono 16-bit\n",
                              (unsigned)frecuencia_pcm);
            }
        }

        if (cambiar_pausa_pcm && pcm_activo) {
            portENTER_CRITICAL(&pcm_clock_mux);
            if (pausar_pcm && !pcm_pausado) {
                pcm_pause_us = esp_timer_get_time();
                pcm_pausado = true;
            } else if (!pausar_pcm && pcm_pausado) {
                if (pcm_clock_started && pcm_pause_us > 0) {
                    pcm_start_us += esp_timer_get_time() - pcm_pause_us;
                }
                pcm_pause_us = 0;
                pcm_pausado = false;
            }
            portEXIT_CRITICAL(&pcm_clock_mux);
            /* The current DMA block has already been paced to completion;
             * leave it intact so pause does not truncate the PCM clock. */
        }
        if (tono && !crear_libreria()) {
            estado = AUDIO_ERROR;
            tono = false;
        }
        if (tono) {
            en_tono = true;
            esperando_wifi = false;
            fin_de_stream = false;
            sonido_detectado = false;
            amplificador(true);
            estado = audio->connecttoFS(LittleFS, "/alarma.mp3") ? AUDIO_SONANDO : AUDIO_ERROR;
        }
        if (conectar_archivo && !tono) {
            if (!crear_libreria()) {
                estado = AUDIO_ERROR;
                modo_archivo = false;
            } else {
                en_tono = false;
                audio->stopSong();
                modo_archivo = true;
                en_pausa = false;
                pos_seg = 0;
                len_seg = 0;
                pos_seg = 0;
                len_seg = 0;
                sonido_detectado = false;
                fin_de_stream = false;
                const char *nombre = ruta;
                for (const char *q = ruta; *q != '\0'; q++) {
                    if (*q == '/') nombre = q + 1;
                }
                strncpy(titulo, nombre, sizeof(titulo) - 1);
                titulo[sizeof(titulo) - 1] = '\0';
                if (!hal_sd_presente()) {
                    estado = AUDIO_ERROR;
                    modo_archivo = false;
                } else {
                    /* CONECTANDO, а не SONANDO: «Играет» появится только
                     * когда декодер дойдёт до первой аудиокадры, иначе экран
                     * показывает «Играет» над файлом, который не читается */
                    bool abierta = audio->connecttoFS(FS_TARJETA, ruta);
                    inicio_conexion = millis();
                    estado = abierta ? AUDIO_CONECTANDO : AUDIO_ERROR;
                    if (abierta) {
                        amplificador(true);
                    } else {
                        modo_archivo = false;
                    }
                }
            }
        }
        if (pausa && audio != NULL && modo_archivo) {
            if (estado == AUDIO_SONANDO) {
                audio->pauseResume();
                en_pausa = !en_pausa;
            } else if (estado == AUDIO_CONECTANDO) {
                /* Preserve a pause tap made while the decoder is opening the file. */
                xSemaphoreTake(cerrojo, portMAX_DELAY);
                pausa_pedida = true;
                xSemaphoreGive(cerrojo);
            }
        }
        if (buscar_posicion && audio != NULL && modo_archivo &&
            estado == AUDIO_SONANDO && !en_pausa) {
            if (audio->setAudioPlayPosition(segundo_busqueda)) {
                pos_seg = segundo_busqueda;
            }
        }
        if (conectar && !crear_libreria()) {
            estado = AUDIO_ERROR;  /* no hay memoria para el audio */
            conectar = false;
        }
        if (conectar) {
            Serial.printf("[audio][connect] seq=%u reason=%s state_before=%u url=%s\n",
                          (unsigned)solicitud_audio,
                          conectar_por_cambio_salida ? "output_change" : "url_request",
                          (unsigned)estado, url);
            en_tono = false;
            modo_archivo = false;
            en_pausa = false;
            audio->stopSong();
            sonido_detectado = false;
            fin_de_stream = false;
            titulo[0] = '\0';
            inicio_conexion = millis();
            estado = AUDIO_CONECTANDO;
            if (WiFi.status() != WL_CONNECTED) {
                /* Aún no hay WiFi (p. ej. al reanudar justo tras encender):
                 * se espera a que conecte en lugar de dar error */
                Serial.println("[audio] esperando a la WiFi...");
                esperando_wifi = true;
            } else {
                informe_memoria_audio("antes de connecttohost");
                if (audio->connecttohost(url)) {
                    amplificador(true);
                } else {
                    estado = AUDIO_ERROR;
                }
            }
        }

        if (esperando_wifi) {
            if (estado != AUDIO_CONECTANDO) {
                esperando_wifi = false;  /* se paró o se pidió otra cosa */
            } else if (WiFi.status() == WL_CONNECTED) {
                esperando_wifi = false;
                inicio_conexion = millis();
                informe_memoria_audio("antes de connecttohost tras WiFi");
                if (audio->connecttohost(url)) {
                    amplificador(true);
                } else {
                    estado = AUDIO_ERROR;
                }
            } else if (millis() - inicio_conexion > TIEMPO_ESPERA_WIFI) {
                esperando_wifi = false;
                estado = AUDIO_ERROR;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        if (pcm_activo) {
            if (!pcm_pausado && pcm_stream != NULL) {
                int16_t mono[256];
                int16_t stereo[2304]; /* up to 96 kHz from 22.05 kHz */
                size_t bytes = xStreamBufferReceive(pcm_stream, mono, sizeof(mono), 0);
                size_t muestras = bytes / sizeof(int16_t);
                if (muestras > 0) {
                    pcm_muestras_pendientes += (uint32_t)muestras;
                    size_t frames_salida = 0;
                    for (size_t i = 0; i < muestras; ++i) {
                        pcm_fase_remuestreo += pcm_frecuencia_salida;
                        while (pcm_fase_remuestreo >= frecuencia_pcm &&
                               frames_salida < (sizeof(stereo) / (2U * sizeof(int16_t)))) {
                            pcm_fase_remuestreo -= frecuencia_pcm;
                            uint32_t packed = (uint16_t)mono[i] |
                                ((uint32_t)(uint16_t)mono[i] << 16);
                            bool continuar = true;
                            audio_process_i2s(&packed, &continuar);
                            stereo[frames_salida * 2U] = (int16_t)(packed & 0xFFFFU);
                            stereo[frames_salida * 2U + 1U] = (int16_t)(packed >> 16);
                            frames_salida++;
                        }
                    }
                    size_t escritos = 0;
                    i2s_port_t puerto_pcm = (i2s_port_t)audio->getI2sPort();
                    size_t bytes_salida = frames_salida * 2U * sizeof(int16_t);
                    esp_err_t salida_pcm = frames_salida > 0
                        ? i2s_write(puerto_pcm, stereo, bytes_salida, &escritos, portMAX_DELAY)
                        : ESP_OK;
                    if (salida_pcm == ESP_OK && escritos == bytes_salida) {
                        portENTER_CRITICAL(&pcm_clock_mux);
                        if (!pcm_clock_started) {
                            pcm_start_us = esp_timer_get_time();
                            pcm_clock_started = true;
                        }
                        portEXIT_CRITICAL(&pcm_clock_mux);
                        pcm_muestras_escritas += (uint32_t)muestras;
                        pcm_muestras_pendientes -= (uint32_t)muestras;
                        /* i2s_write() is blocking and already paces this PCM block
                         * against the DMA clock. An additional timed wait here
                         * halves the effective sample rate and starves video audio. */
                    } else {
                        pcm_muestras_pendientes = 0;
                        pcm_activo = false;
                        estado = AUDIO_ERROR;
                        amplificador(false);
                        Serial.printf("[audio][PCM] error de escritura I2S: %d\\n", (int)salida_pcm);
                    }
                } else {
                    vTaskDelay(1);
                }
            } else {
                vTaskDelay(1);
            }
            continue;
        }

        if (en_tono && estado == AUDIO_SONANDO) {
            /* cuando acaba el archivo, otra vez desde el principio */
            audio->loop();
            seguir_frecuencia(audio);
            diagnostico_audio(audio);
            if (!audio->isRunning()) {
                audio->connecttoFS(LittleFS, "/alarma.mp3");
            }
            vTaskDelay(1);
        } else if (estado == AUDIO_CONECTANDO || estado == AUDIO_SONANDO) {
            audio->loop();
            seguir_frecuencia(audio);
            diagnostico_audio(audio);
            if (modo_archivo && estado == AUDIO_SONANDO) {
                if (!en_pausa) {
                    /* La biblioteca devuelve segundos, no milisegundos. */
                    pos_seg = audio->getAudioCurrentTime();
                    len_seg = audio->getAudioFileDuration();
                }
                if (!audio->isRunning() && !en_pausa) {
                    /* файл доиграл до конца: не ошибка, интерфейс возьмёт следующий */
                    estado = AUDIO_PARADO;
                    modo_archivo = false;
                    amplificador(false);
                    continue;
                }
            }
            /* A paused SD decoder may report !isRunning(); that is not a stream failure. */
            const bool pausa_archivo = modo_archivo && en_pausa;
            if (!pausa_archivo && (fin_de_stream ||
                (!audio->isRunning() && millis() - inicio_conexion > 2000))) {
                estado = AUDIO_ERROR;  // se cortó o no llegó a arrancar
                amplificador(false);
            } else if (estado == AUDIO_CONECTANDO &&
                       (sonido_detectado || (modo_archivo && audio->getAudioCurrentTime() > 0))) {
                estado = AUDIO_SONANDO;
            } else if (estado == AUDIO_CONECTANDO && millis() - inicio_conexion > TIEMPO_MAX_CONEXION) {
                audio->stopSong();
                estado = AUDIO_ERROR;
                amplificador(false);
            }
            vTaskDelay(1);
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
}

/* La tarea de audio se crea de forma diferida: no debe competir con LVGL
 * durante el arranque. Se inicia al pedir la primera reproducción/tono. */
static bool tarea_audio_iniciada = false;

void audio_iniciar(void)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    if (tarea_audio_iniciada) {
        xSemaphoreGive(cerrojo);
        return;
    }
    tarea_audio_iniciada = true;
    xSemaphoreGive(cerrojo);

    pinMode(PIN_AUDIO_EN, OUTPUT);
    amplificador(false);
    /* MP3 decoding and Audio::loop() need more stack than the former 8 KB. */
    BaseType_t resultado = xTaskCreatePinnedToCore(tarea_audio, "audio", 16384, NULL, 2, NULL, 0);
    if (resultado != pdPASS) {
        xSemaphoreTake(cerrojo, portMAX_DELAY);
        tarea_audio_iniciada = false;
        xSemaphoreGive(cerrojo);
        Serial.println("[audio] no se pudo crear la tarea de audio");
    } else {
        Serial.println("[audio] tarea iniciada bajo demanda");
    }
}

/* ---------- HAL (llamadas desde la interfaz, núcleo 1) ---------- */

void audio_reproducir(const char *url)
{
    audio_iniciar();
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    strncpy(url_pedida, url, sizeof(url_pedida) - 1);
    url_pedida[sizeof(url_pedida) - 1] = '\0';
    secuencia_solicitud_audio++;
    uint32_t secuencia = secuencia_solicitud_audio;
    hay_url_pedida = true;
    hay_ruta_pedida = false;
    pcm_stop_pedido = true;
    pcm_start_pedido = false;
    parar_pedido = false;
    xSemaphoreGive(cerrojo);
    Serial.printf("[audio][request] seq=%u url=%s\n", (unsigned)secuencia, url);
    estado = AUDIO_CONECTANDO;  // la interfaz lo ve al instante
    inicio_conexion = millis();
}

void audio_preparar(void)
{
    audio_iniciar();
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    preparar_pedido = true;
    xSemaphoreGive(cerrojo);
}

void audio_tono(void)
{
    audio_iniciar();
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    tono_pedido = true;
    pcm_stop_pedido = true;
    pcm_start_pedido = false;
    hay_url_pedida = false;
    hay_ruta_pedida = false;
    parar_pedido = false;
    xSemaphoreGive(cerrojo);
}

void audio_parar(void)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    parar_pedido = true;
    pcm_stop_pedido = true;
    pcm_start_pedido = false;
    pcm_pause_pedido = false;
    hay_url_pedida = false;
    tono_pedido = false;
    xSemaphoreGive(cerrojo);
    estado = AUDIO_PARADO;
}

EstadoAudio audio_estado(void)
{
    return estado;
}

void audio_volumen(uint8_t volumen)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    volumen_pedido = volumen;
    xSemaphoreGive(cerrojo);
}

void audio_salida(bool externa)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    salida_pedida = externa ? 1 : 0;
    xSemaphoreGive(cerrojo);
}

const char *audio_titulo(void)
{
    static char copia[160];
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    /* Keep the SD filename available to the screensaver while paused. */
    strcpy(copia, (modo_archivo || estado == AUDIO_SONANDO) ? titulo : "");
    xSemaphoreGive(cerrojo);
    return copia;
}


/* ---------- MP3 с карты памяти ---------- */

/* ---------- PCM AVI: entrada directa al mismo motor I2S ---------- */

bool audio_pcm_iniciar(uint32_t sample_rate)
{
    if (sample_rate != 22050 && sample_rate != 44100) return false;
    audio_iniciar();
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    if (pcm_stream == NULL) {
        pcm_stream = xStreamBufferCreate(16384, 1);
    }
    bool disponible = pcm_stream != NULL;
    if (disponible) {
        xStreamBufferReset(pcm_stream);
        pcm_muestras_pendientes = 0;
        pcm_muestras_escritas = 0;
        pcm_frecuencia_pedida = sample_rate;
        pcm_stop_pedido = false;
        pcm_start_pedido = true;
        pcm_pause_pedido = false;
    }
    xSemaphoreGive(cerrojo);
    return disponible;
}

bool audio_pcm_escribir(const int16_t *samples, size_t count)
{
    if (samples == NULL || count == 0 || pcm_stream == NULL) return false;
    size_t bytes = count * sizeof(int16_t);
    return xStreamBufferSend(pcm_stream, samples, bytes, pdMS_TO_TICKS(100)) == bytes;
}

void audio_pcm_pausar(bool pausa)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    pcm_pause_valor = pausa;
    pcm_pause_pedido = true;
    xSemaphoreGive(cerrojo);
}

void audio_pcm_detener(void)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    pcm_stop_pedido = true;
    pcm_start_pedido = false;
    pcm_pause_pedido = false;
    xSemaphoreGive(cerrojo);
}

uint32_t audio_pcm_muestras_reproducidas(void)
{
    if (!pcm_activo) return 0;
    int64_t start = 0;
    int64_t pause = 0;
    bool started = false;
    bool paused = false;
    portENTER_CRITICAL(&pcm_clock_mux);
    start = pcm_start_us;
    pause = pcm_pause_us;
    started = pcm_clock_started;
    paused = pcm_pausado;
    portEXIT_CRITICAL(&pcm_clock_mux);
    if (!started || start <= 0) return 0;
    int64_t now = paused && pause > 0 ? pause : esp_timer_get_time();
    if (now <= start) return 0;
    uint64_t elapsed = (uint64_t)(now - start);
    uint64_t played = elapsed * pcm_source_rate / 1000000ULL;
    uint32_t sent = pcm_muestras_escritas;
    if (played > sent) played = sent;
    return (uint32_t)played;
}

bool audio_pcm_activo(void)
{
    return pcm_activo;
}

bool audio_pcm_drenado(void)
{
    if (pcm_stream != NULL && xStreamBufferBytesAvailable(pcm_stream) > 0) return false;
    if (pcm_muestras_pendientes > 0) return false;
    return audio_pcm_muestras_reproducidas() >= pcm_muestras_escritas;
}

void audio_reproducir_archivo(const char *ruta)
{
    audio_iniciar();
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    strncpy(ruta_pedida, ruta, sizeof(ruta_pedida) - 1);
    ruta_pedida[sizeof(ruta_pedida) - 1] = '\0';
    hay_ruta_pedida = true;
    pcm_stop_pedido = true;
    pcm_start_pedido = false;
    parar_pedido = false;
    xSemaphoreGive(cerrojo);
    estado = AUDIO_CONECTANDO;
}

bool audio_pausa(void)
{
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    /* Pause must not cancel a pending station or SD-file connection.
     * In particular, a quick tap while an MP3 is opening used to clear
     * hay_ruta_pedida, so the decoder never started and the UI returned
     * to the file list after the connection timed out. */
    pausa_pedida = true;
    xSemaphoreGive(cerrojo);
    return en_pausa;  /* что станется после переключения */
}

bool audio_en_pausa(void)
{
    return en_pausa && modo_archivo;
}

bool audio_archivo_sonando(void)
{
    return modo_archivo && estado == AUDIO_SONANDO;
}

bool audio_modo_archivo(void)
{
    return modo_archivo;
}

void audio_progreso(int *segundos, int *largo)
{
    /* Los métodos de la biblioteca ya devuelven segundos. */
    *segundos = (int)pos_seg;
    *largo = (int)len_seg;
}

void audio_seek(int segundos)
{
    if (segundos < 0) segundos = 0;
    if (segundos > 65535) segundos = 65535;
    preparar_cerrojo();
    xSemaphoreTake(cerrojo, portMAX_DELAY);
    seek_segundo_pedido = (uint16_t)segundos;
    seek_pedido = true;
    xSemaphoreGive(cerrojo);
}
