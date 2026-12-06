// DOOM su FireLoom dentro flwm - backend doomgeneric + ciclo di gioco.
//
// DOOM gira come task cooperativo nel kernel e disegna SOLO dentro la sua
// finestra flwm (il launcher Python la crea e chiama doom_flwm_tick_at()
// a ogni frame con le coordinate del contenuto). Niente schermo intero,
// niente thread: un Tick per chiamata, la logica a 35Hz la cadenza Doom
// da solo via DG_GetTicksMs. Audio spento (FEATURE_SOUND off).
//
// Input: coda raw condivisa con keyboard.c/usb_hid.c (press+release,
// frecce, ctrl/alt/shift), tradotta in keycode Doom con antiripetizione.
// Nota: doomgeneric non ha shutdown pulito: stop() smette solo di
// ticchettare (restano ~7MB tra zone heap e screenbuffer fino al reboot).
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Avvia Doom col WAD indicato (path dalla root, es. "program/doom/doom1.wad").
// Ritorna false se WAD assente/illeggibile. Se gia' avviato ritorna true.
bool doom_flwm_start(const char *wadpath);
// Ferma i tick (la finestra la chiude il launcher).
void doom_flwm_stop(void);
// Chiesto dal motore (menu Quit Game -> I_Quit): ferma al tick dopo,
// senza percorrere la catena atexit upstream (vedi i_system.c).
void doom_flwm_request_stop(void);
// Azzera la catena atexit di Doom (nodi heap), a ogni avvio.
void I_ResetAtExit(void);
bool doom_flwm_running(void);
uint32_t doom_flwm_frame(void);
const char *doom_flwm_error(void);
// Un frame di gioco + blit del 640x400 scalato in (x,y,w,h).
bool doom_flwm_tick_at(int32_t x, int32_t y, uint32_t w, uint32_t h);
// Solo blit dell'ultimo frame in (x,y,w,h), senza avanzare il gioco
// (limitatore FPS: tick diradati + ri-presentazione, niente buchi).
bool doom_flwm_present_at(int32_t x, int32_t y, uint32_t w, uint32_t h);
