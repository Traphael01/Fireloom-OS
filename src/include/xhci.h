#pragma once

#include <stdbool.h>
#include <stdint.h>

bool xhci_init(void);
void xhci_poll(void);
bool xhci_ready(void);
void xhci_print_devices(void);
// Diagnostica: fino a max dispositivi HID (vid,pid,protocol,report_size).
// Ritorna il numero scritto. Per capire cosa vede il driver (es. tablet
// assoluto di VirtualBox vs mouse relativo).
unsigned int xhci_hid_info(uint16_t *vid, uint16_t *pid, uint8_t *proto,
                           uint8_t *rsize, unsigned int max);
// Come sopra + flag puntatore assoluto (tablet).
unsigned int xhci_hid_info_abs(uint16_t *vid, uint16_t *pid, uint8_t *proto,
                               uint8_t *rsize, uint8_t *is_abs,
                               unsigned int max);
// Enum HID: (vid,pid,subclass,proto,rep_len,outcome) per ogni interfaccia
// vista, anche rifiutata. outcome: 0=kbd 1=mouse 2=abs 3=no 4=no-iface
// 5=no-desc 6=non-assoluto.
unsigned int xhci_hid_seen(uint16_t *vid, uint16_t *pid, uint8_t *sub,
                           uint8_t *proto, uint16_t *replen, uint8_t *out,
                           unsigned int max);
// Debug ultimo puntatore assoluto visto: (rep_len, eps0, comp, fail).
void xhci_hid_dbg(uint16_t *replen, uint8_t *epsz, uint32_t *comp,
                  uint8_t *fail);
