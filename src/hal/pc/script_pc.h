/**
 * Script mode for the PC simulator (testing only).
 *
 * If RADIO_GUION points to a text file, the simulator executes its commands
 * one per line without using the physical mouse:
 *
 *   wait 1000                 wait for 1000 ms
 *   tap 160 120               tap at (160, 120) on the 320x240 screen
 *   hold 60 15 2500           hold at (60, 15) for 2500 ms
 *   drag 40 100 280 100 600   drag from (40,100) to (280,100) in 600 ms
 *   capture world.bmp         save the screen to a BMP file
 *   quit                      close the simulator
 *
 * Empty lines and lines beginning with # are ignored.
 */
#pragma once

#include <stdint.h>

/* Open the script if RADIO_GUION is set. */
void guion_iniciar(void);

/* Advance the script. Returns true while the script controls the pointer.
 * Sets *quit to true when the quit command is reached. */
bool guion_atender(uint32_t now, int *x, int *y, bool *pressed, bool *quit);

/* Request a full-screen capture (used by display_pc.cpp). */
const char *guion_captura_pendiente(void);
void guion_captura_hecha(void);
