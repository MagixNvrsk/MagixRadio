/**
 * Постоянные индикаторы батареи и Wi-Fi в нижних углах экрана.
 */
#pragma once

#include <lvgl.h>
#include <stdbool.h>

/* Crea el icono y empieza a vigilar la batería (llamar una vez, al arrancar,
 * antes de construir la primera pantalla) */
void bateria_iniciar(void);

/* Muestra u oculta los indicadores de batería y WiFi. */
void bateria_mostrar(bool mostrar);

/* Pone los iconos por delante de las capas que tapan toda la pantalla (la
 * del reposo) para que se sigan viendo en la esquina, o los devuelve a su
 * sitio, debajo de ellas. No cambia su posición: siguen anclados a la
 * esquina inferior izquierda de la capa superior */
void bateria_al_frente(bool frente);

/* true si hay batería conectada (interruptor encendido), según la última
 * lectura */
bool bateria_conectada(void);

/* true si se ve algún icono (batería o WiFi) */
bool bateria_hay(void);

/* Alto en píxeles que las pantallas deben dejar libre abajo, en la esquina
 * izquierda, para que nada quede debajo de los iconos (0 si no se ve ninguno) */
lv_coord_t bateria_reserva(void);

/* Ancho en píxeles que ocupan los iconos desde el borde izquierdo, para lo
 * que va a su derecha en la misma línea (0 si no se ve ninguno) */
lv_coord_t bateria_reserva_ancho(void);

/* Función a la que se avisa en cuanto los iconos cambian de tamaño (aparece
 * o desaparece alguno), para recolocar lo que va a su lado. NULL: ninguna */
void bateria_al_cambiar(void (*aviso)(void));

/* Deja de avisar a «aviso», pero solo si sigue siendo el registrado. Al
 * cambiar de pantalla, la nueva se construye ANTES de que la vieja se
 * borre: el borrado de esta no debe arrastrar el aviso de la que ya la
 * sustituyó (llamarlo desde el borrado de cada pantalla, con su aviso) */
void bateria_al_cambiar_quitar(void (*aviso)(void));
