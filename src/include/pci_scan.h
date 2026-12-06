#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint8_t bus;
    uint8_t dev;
    uint8_t fun;
    volatile uint8_t *vmd_cfg; // NULL = legacy CF8/CFC; != NULL = VMD ECAM
} pci_dev_t;

typedef void (*pci_scan_cb)(const pci_dev_t *dev);

uint32_t pci_dev_rd32(const pci_dev_t *p, uint16_t off);
void pci_dev_wr32(const pci_dev_t *p, uint16_t off, uint32_t val);
void pci_scan_class(uint8_t cls, uint8_t sub, uint8_t pif, pci_scan_cb cb);
