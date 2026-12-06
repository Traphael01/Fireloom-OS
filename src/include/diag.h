// Fire Loom Boot Diagnostics - fari al buio per hardware reale
//
// Se il kernel muore prima di avere video, l'unico canale osservabile
// sono i LED della tastiera (8042, presente su quasi tutti i portatili
// per la tastiera interna) e il beep PC-speaker: diag_stage(n) lampeggia
// n volte. Contando i lampeggi prima del reset si sa dove si e' piantato.
// Tutto best-effort con timeout: se manca l'hardware non fa nulla.
#pragma once

// Segnala lo stadio n (1..9): codice su VGA, n blink CapsLock + n beep.
void diag_stage(int n);

// Allarme (video rifiutato o simile): 3 beep lunghi + tutti i LED.
// Il boot continua cieco: se dopo senti gli stadi, il video era il problema.
void diag_alert(void);
