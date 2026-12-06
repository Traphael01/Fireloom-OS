#pragma once

#include <stdbool.h>

// Detect USB host-controller functions on the PCI bus.
void usb_init(void);
void usb_print_devices(void);
bool usb_has_controller(void);
