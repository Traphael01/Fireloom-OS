// Splash boot FireLoom: logo + spinner + dissolvenza 3s.
#pragma once

#include <stdint.h>

// Mostra il logo (nero + immagine centrata). No-op senza framebuffer.
void splash_show(void);
// Un frame di spinner sotto il logo (avanza a ogni chiamata).
void splash_spin(void);
// Dissolvenza logo -> nero in 1 secondo, poi schermo nero pulito.
void splash_fade(void);
