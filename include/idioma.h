/**
 * Idioma de la interfaz: inglés (por defecto) o ruso.
 *
 * Uso: TR("Tap a region", "Выберите регион"). El inglés va siempre primero.
 * El idioma se elige en el primer arranque y se guarda en los ajustes.
 */
#pragma once

/* true: ruso; false: inglés */
extern bool idioma_es;

#define TR(en, ru) (idioma_es ? (ru) : (en))
