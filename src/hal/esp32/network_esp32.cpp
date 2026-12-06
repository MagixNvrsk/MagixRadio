/**
 * Red WiFi en la placa.
 *
 * 1. Si hay una WiFi guardada (en la NVS, la guarda el propio ESP32), se
 *    conecta a ella.
 * 2. Si no hay ninguna, o no conecta en TIEMPO_CONEXION, abre el portal
 *    cautivo con WiFiManager: la radio crea la red «RadioMundial-XXXX»;
 *    el móvil se conecta y se abre una página para elegir la WiFi de casa.
 * 3. Además escucha Improv por el puerto serie: así la página de
 *    instalación (ESP Web Tools) puede mandar la WiFi por USB justo después
 *    de instalar el firmware. Por el mismo puerto llegan las órdenes de
 *    «Mis emisoras» (ver mis_emisoras_usb.cpp).
 */
#include "hal.h"
#include "brand.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_wifi.h>
#include <improv.h>

/* ms con una WiFi guardada sin conseguir conectar antes de abrir el portal.
 * Generoso: algunos routers rechazan unos segundos a una placa que se acaba
 * de reiniciar («Association refused temporarily»). */
#define TIEMPO_CONEXION 45000
#define TIEMPO_IMPROV   15000   /* ms para conectar con la WiFi recibida por USB */

/* Hora peninsular española con cambio de horario automático */
#define ZONA_HORARIA "CET-1CEST,M3.5.0,M10.5.0/3"

static WiFiManager gestor;
static EstadoRed estado = RED_CONECTANDO;
static uint32_t inicio_conexion;
static uint16_t cortes;          /* veces que se perdió la WiFi */
static int ultima_senal;          /* dBm, para el registro cuando se pierde */
static char nombre_portal[24];

/* ---------- Portal ---------- */

static void abrir_portal(void)
{
    Serial.printf("Abriendo el portal WiFi «%s»\n", nombre_portal);
    gestor.setConfigPortalBlocking(false);
    gestor.setTitle(BRAND_NAME);
    std::vector<const char *> menu = {"wifi"};
    gestor.setMenu(menu);
    gestor.setConnectTimeout(15);
    gestor.startConfigPortal(nombre_portal);
    estado = RED_PORTAL;
}

static bool hay_wifi_guardada(void)
{
    wifi_config_t config;
    return esp_wifi_get_config(WIFI_IF_STA, &config) == ESP_OK && config.sta.ssid[0] != 0;
}

/* ---------- Improv por el puerto serie ---------- */

static uint8_t bufer_improv[256];
static size_t posicion_improv = 0;

static void enviar_improv(uint8_t tipo, const std::vector<uint8_t> &datos)
{
    std::vector<uint8_t> paquete = {'I', 'M', 'P', 'R', 'O', 'V', improv::IMPROV_SERIAL_VERSION, tipo,
                                    (uint8_t)datos.size()};
    paquete.insert(paquete.end(), datos.begin(), datos.end());
    uint8_t suma = 0;
    for (uint8_t b : paquete) {
        suma += b;
    }
    paquete.push_back(suma);
    Serial.write(paquete.data(), paquete.size());
    Serial.write('\n');
}

static void estado_improv(improv::State s)
{
    enviar_improv(improv::TYPE_CURRENT_STATE, {(uint8_t)s});
}

static void error_improv(improv::Error e)
{
    enviar_improv(improv::TYPE_ERROR_STATE, {(uint8_t)e});
}

static void respuesta_improv(improv::Command orden, const std::vector<String> &datos)
{
    enviar_improv(improv::TYPE_RPC_RESPONSE, improv::build_rpc_response(orden, datos, false));
}

static bool orden_improv(improv::ImprovCommand orden)
{
    switch (orden.command) {
    case improv::GET_CURRENT_STATE:
        estado_improv(WiFi.status() == WL_CONNECTED ? improv::STATE_PROVISIONED : improv::STATE_AUTHORIZED);
        if (WiFi.status() == WL_CONNECTED) {
            respuesta_improv(improv::GET_CURRENT_STATE, {});
        }
        return true;

    case improv::GET_DEVICE_INFO:
        respuesta_improv(improv::GET_DEVICE_INFO, {BRAND_NAME, BRAND_VERSION, "ESP32", BRAND_NAME});
        return true;

    case improv::GET_WIFI_NETWORKS: {
        int n = WiFi.scanNetworks();
        for (int i = 0; i < n; i++) {
            respuesta_improv(improv::GET_WIFI_NETWORKS,
                             {WiFi.SSID(i), String(WiFi.RSSI(i)),
                              WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"});
        }
        respuesta_improv(improv::GET_WIFI_NETWORKS, {});  // fin de la lista
        WiFi.scanDelete();
        return true;
    }

    case improv::WIFI_SETTINGS: {
        estado_improv(improv::STATE_PROVISIONING);
        if (estado == RED_PORTAL) {
            gestor.stopConfigPortal();
        }
        WiFi.mode(WIFI_STA);
        WiFi.begin(orden.ssid.c_str(), orden.password.c_str());  // queda guardada
        uint32_t inicio = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - inicio < TIEMPO_IMPROV) {
            delay(200);
        }
        if (WiFi.status() == WL_CONNECTED) {
            estado = RED_CONECTADA;
            estado_improv(improv::STATE_PROVISIONED);
            respuesta_improv(improv::WIFI_SETTINGS, {});
        } else {
            estado = RED_CONECTANDO;
            inicio_conexion = millis();
            estado_improv(improv::STATE_AUTHORIZED);
            error_improv(improv::ERROR_UNABLE_TO_CONNECT);
        }
        return true;
    }

    default:
        error_improv(improv::ERROR_UNKNOWN_RPC);
        return false;
    }
}

void mis_emisoras_usb_byte(uint8_t b);  /* mis_emisoras_usb.cpp */

static void atender_improv(void)
{
    while (Serial.available()) {
        uint8_t b = Serial.read();
        mis_emisoras_usb_byte(b);  /* órdenes «RM» de la página de instalación */
        if (posicion_improv >= sizeof(bufer_improv)) {
            posicion_improv = 0;
        }
        if (improv::parse_improv_serial_byte(posicion_improv, b, bufer_improv, orden_improv,
                                             [](improv::Error e) { error_improv(e); })) {
            bufer_improv[posicion_improv++] = b;
        } else {
            posicion_improv = 0;
        }
    }
}

/* ---------- Conexión a la WiFi guardada ----------
 * Primero sin PMF (Protected Management Frames). Con PMF, si la radio se
 * reinicia (p. ej. al desenchufarla), muchos routers creen que la conexión
 * anterior sigue viva y la rechazan durante minutos («Association refused
 * temporarily, comeback time ...»). Sin PMF aceptan al momento. Si así no
 * conecta (redes WPA3 puras, que exigen PMF), se reintenta con PMF. */

#define TIEMPO_SIN_PMF 15000   /* ms antes de reintentar con PMF */

static bool con_pmf = false;

/* Причина последнего разрыва связи: чтобы экран Wi-Fi мог показать,
 * что именно не сработало (пароль, нет сети 2,4 ГГц, слабый сигнал...) */
static int motivo_fallo = 0;
static uint32_t cuando_motivo = 0;

static void al_evento_red(WiFiEvent_t evento, WiFiEventInfo_t info)
{
    if (evento == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
        /* Start a fresh NTP sync only after the station has a working route.
         * Keep the POSIX zone here; the weather service may later refine it
         * to the actual location selected by the user. */
        configTzTime(ZONA_HORARIA, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        Serial.printf("NTP: WiFi connected, sync requested (IP %s)\n",
                      WiFi.localIP().toString().c_str());
    } else if (evento == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
        motivo_fallo = info.wifi_sta_disconnected.reason;
        cuando_motivo = millis();
        Serial.printf("WiFi: разрыв, motivo %d\n", motivo_fallo);
    }
}

static void conectar_guardada(bool pmf)
{
    wifi_config_t config;
    if (esp_wifi_get_config(WIFI_IF_STA, &config) == ESP_OK) {
        config.sta.pmf_cfg.capable = pmf;
        config.sta.pmf_cfg.required = false;
        esp_wifi_set_config(WIFI_IF_STA, &config);
    }
    con_pmf = pmf;
    motivo_fallo = 0;
    WiFi.disconnect(false, false);  /* sin borrar la WiFi guardada */
    esp_wifi_connect();
    Serial.printf("Conectando a la WiFi guardada (%s PMF)...\n", pmf ? "con" : "sin");
    estado = RED_CONECTANDO;
    inicio_conexion = millis();
}

/* ---------- Llamadas desde main_esp32.cpp ---------- */

void red_iniciar(void)
{
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(nombre_portal, sizeof(nombre_portal), "RadioMundial-%02X%02X", mac[4], mac[5]);

    WiFi.mode(WIFI_STA);
    /* Каналы 1-13: по умолчанию ядро разрешает только 1-11, а роутеры в России
     * часто стоят на 12 или 13 — с ними подключение не проходило бы никогда */
    esp_wifi_set_country_code("RU", false);
    WiFi.onEvent(al_evento_red);
    WiFi.setSleep(false);  // sin ahorro de energía: el audio no se corta
    WiFi.setAutoReconnect(true);  // связь восстанавливается сама без циклов
    WiFi.setHostname("radio-mundial");
    /* Configure SNTP before connecting; the GOT_IP event below also restarts
     * the request so a long Wi-Fi association cannot leave the clock stale. */
    configTzTime(ZONA_HORARIA, "pool.ntp.org", "time.google.com", "time.cloudflare.com");

    if (hay_wifi_guardada()) {
        conectar_guardada(false);
    } else {
        Serial.println("No hay WiFi guardada");
        abrir_portal();
    }
}

/* Скан идёт синхронно (как в Improv), но в своей фонов задаче: асинхронный
 * WiFi.scanNetworks(true) в этом ядре опирается на события Wi-Fi и часто
 * даёт FAILED, а синхронный вызов проверен на этой плате. Пока идёт скан,
 * редкие попытки подключения (см. red_atender) приостановлены: esp_wifi
 * не сканирует в середине попытки (busy), и наоборот. */

#define MAX_SCAN_REDES 32

static char ssids_scan[MAX_SCAN_REDES][33];
static int senales_scan[MAX_SCAN_REDES];
static bool abiertas_scan[MAX_SCAN_REDES];
static volatile int num_scan = 0;
static volatile bool scan_en_curso = false;
static portMUX_TYPE cerrojo_scan = portMUX_INITIALIZER_UNLOCKED;

void red_atender(void)
{
    atender_improv();

    if (estado == RED_PORTAL) {
        if (gestor.process()) {  // el usuario eligió red y ya está conectada
            Serial.printf("WiFi configurada desde el portal: %s\n", WiFi.SSID().c_str());
            /* Al conectar, WiFiManager ya cierra el portal por su cuenta y
             * libera su servidor web. Volver a cerrarlo usaba ese servidor
             * liberado y la radio se colgaba (y se reiniciaba) justo después
             * de configurar la WiFi desde el móvil. Solo si sigue abierto. */
            if (gestor.getConfigPortalActive()) {
                gestor.stopConfigPortal();
            }
            estado = RED_CONECTADA;
        }
        return;
    }

    bool conectada = WiFi.status() == WL_CONNECTED;
    static uint32_t senal_mirada = 0;
    if (conectada && millis() - senal_mirada > 5000) {
        senal_mirada = millis();
        ultima_senal = WiFi.RSSI();
    }
    if (conectada && estado != RED_CONECTADA) {
        Serial.printf("WiFi conectada a «%s»: IP %s, señal %d dBm\n", WiFi.SSID().c_str(),
                      WiFi.localIP().toString().c_str(), WiFi.RSSI());
        estado = RED_CONECTADA;
    } else if (!conectada && estado == RED_CONECTADA) {
        cortes++;
        Serial.printf("WiFi perdida (señal antes del corte: %d dBm, cortes: %u): se reintenta sola\n",
                      ultima_senal, (unsigned)cortes);
        estado = RED_CONECTANDO;
        inicio_conexion = millis();
    } else if (!conectada && estado == RED_CONECTANDO && !scan_en_curso && !con_pmf &&
               millis() - inicio_conexion > TIEMPO_SIN_PMF) {
        conectar_guardada(true);  // quizá la red exige PMF (WPA3)
    } else if (!conectada && estado == RED_CONECTANDO && !scan_en_curso &&
               millis() - inicio_conexion > TIEMPO_CONEXION) {
        abrir_portal();  // no hay manera: que el usuario revise la WiFi
    }
}

/* ---------- HAL ---------- */

EstadoRed hal_red_estado(void)
{
    return estado;
}

int hal_red_senal(void)
{
    return WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
}

uint16_t hal_red_cortes(void)
{
    return cortes;
}

void hal_red_cortes_borrar(void)
{
    cortes = 0;
}

/* Код последнего разрыва (0 — ничего свежего не было) */
int hal_red_motivo_fallo(void)
{
    return motivo_fallo;
}

const char *hal_red_portal(void)
{
    return nombre_portal;
}

void hal_red_configurar(void)
{
    if (estado != RED_PORTAL) {
        abrir_portal();
    }
}

void hal_red_cancelar(void)
{
    if (estado == RED_PORTAL) {
        gestor.stopConfigPortal();
        WiFi.mode(WIFI_STA);
        conectar_guardada(false);
    }
}

/* ---------- Скан сетей и прямое подключение ---------- */

static void scan_en_fondo(void)
{
    /* Если станция в середине попытки подключиться (после перезагрузки или
     * с неправильным паролем), скан вернёт busy: прерываем попытку, red_atender
     * начнёт её заново после скана. К подключённой радио не трогаем: скан
     * и так идёт без остановки музыки. */
    if (estado == RED_CONECTANDO) {
        WiFi.disconnect(false, false);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    int encontradas = WIFI_SCAN_FAILED;
    for (int intento = 0; intento < 2 && encontradas < 0; intento++) {
        if (intento > 0) {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        encontradas = WiFi.scanNetworks();
    }
    int n = 0;
    if (encontradas > 0) {
        for (int i = 0; i < encontradas && n < MAX_SCAN_REDES; i++) {
            strncpy(ssids_scan[n], WiFi.SSID(i).c_str(), sizeof(ssids_scan[0]) - 1);
            ssids_scan[n][sizeof(ssids_scan[0]) - 1] = '\0';
            senales_scan[n] = WiFi.RSSI(i);
            abiertas_scan[n] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
            n++;
        }
        Serial.printf("Скан WiFi: найдено %d сетей\n", encontradas);
    } else {
        Serial.println("Скан WiFi: не удался");
    }
    WiFi.scanDelete();
    taskENTER_CRITICAL(&cerrojo_scan);
    num_scan = n;
    scan_en_curso = false;
    taskEXIT_CRITICAL(&cerrojo_scan);
}

static void scan_tarea(void *)
{
    scan_en_fondo();
    vTaskDelete(NULL);
}

void hal_red_scan(void)
{
    if (estado == RED_PORTAL || scan_en_curso) {
        return;  /* в портале список сетей даёт сам портал */
    }
    WiFi.mode(WIFI_STA);
    taskENTER_CRITICAL(&cerrojo_scan);
    num_scan = 0;
    scan_en_curso = true;
    taskEXIT_CRITICAL(&cerrojo_scan);
    if (xTaskCreatePinnedToCore(scan_tarea, "scan_wifi", 6144, NULL, 1, NULL, 0) != pdPASS) {
        scan_en_curso = false;  /* не хватило памяти: не зависаем */
    }
}

int hal_red_scan_resultado(void)
{
    return scan_en_curso ? -1 : num_scan;
}

void hal_red_scan_red(int n, char *ssid, size_t n_ssid, int *senal, bool *abierta)
{
    strncpy(ssid, ssids_scan[n], n_ssid - 1);
    ssid[n_ssid - 1] = '\0';
    *senal = senales_scan[n];
    *abierta = abiertas_scan[n];
}

void hal_red_conectar(const char *ssid, const char *clave)
{
    Serial.printf("Conectando directamente a «%s»...\n", ssid);
    if (estado == RED_PORTAL) {
        gestor.stopConfigPortal();
    }
    WiFi.mode(WIFI_STA);
    /* Креды сохраняются в NVS сами (persistent включён по умолчанию):
     * эта сеть станет сохранённой и подхватится после перезагрузки */
    WiFi.disconnect(false, false);
    WiFi.begin(ssid, clave);
    motivo_fallo = 0;
    con_pmf = false;           /* тот же порядок, что у сохранённой WiFi */
    estado = RED_CONECTANDO;
    inicio_conexion = millis();
}

/* Descarga http (el tiempo y la ubicación). Se llama desde una tarea en
 * segundo plano, nunca desde la interfaz. */
char *hal_http_get(const char *url)
{
    if (WiFi.status() != WL_CONNECTED) {
        return NULL;
    }
    HTTPClient http;
    http.setTimeout(8000);
    http.setUserAgent("RadioMundial");
    if (!http.begin(url)) {
        return NULL;
    }
    char *cuerpo = NULL;
    int codigo = http.GET();
    if (codigo == 200) {
        String texto = http.getString();
        cuerpo = strdup(texto.c_str());
    } else {
        Serial.printf("[http] %s -> %d\n", url, codigo);
    }
    http.end();
    return cuerpo;
}
