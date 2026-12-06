/**
 * Interface language: English (default) or Russian.
 * Use TR("Tap a region", "Выберите регион"); English always comes first.
 * The language is selected on first boot and stored in user settings.
 */
#pragma once

/* true: Russian; false: English */
extern bool language_ru;

#define TR(en, ru) (language_ru ? (ru) : (en))
