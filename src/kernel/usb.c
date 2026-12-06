#include "usb.h"
#include "io.h"
#include "print.h"
#include "xhci.h"

#define PCI_CONFIG_ADDRESS 0x0CF8
#define PCI_CONFIG_DATA    0x0CFC
#define USB_CONTROLLER_MAX 16

typedef struct {
    uint8_t bus, device, function, interface;
    uint16_t vendor, product;
} usb_controller_t;

static usb_controller_t controllers[USB_CONTROLLER_MAX];
static unsigned int controller_count;

static uint32_t pci_read(uint8_t bus, uint8_t device, uint8_t function,
                         uint8_t offset)
{
    uint32_t address = 0x80000000u | ((uint32_t)bus << 16) |
        ((uint32_t)device << 11) | ((uint32_t)function << 8) | (offset & 0xFCu);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static void print_decimal(unsigned int value)
{
    char digits[10];
    unsigned int count = 0;
    if (value == 0) { print_char('0'); return; }
    while (value && count < sizeof(digits)) {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    }
    while (count) print_char(digits[--count]);
}

static void print_hex16(uint16_t value)
{
    static const char hex[] = "0123456789ABCDEF";
    print_str("0x");
    for (int shift = 12; shift >= 0; shift -= 4)
        print_char(hex[(value >> shift) & 0xF]);
}

static const char *controller_name(uint8_t interface)
{
    switch (interface) {
    case 0x00: return "UHCI";
    case 0x10: return "OHCI";
    case 0x20: return "EHCI";
    case 0x30: return "xHCI";
    case 0x80: return "USB host controller";
    case 0xFE: return "USB device controller";
    default: return "USB controller (interface sconosciuta)";
    }
}

void usb_init(void)
{
    controller_count = 0;
    // PCI class 0x0c / subclass 0x03 identifies USB controller functions.
    for (unsigned int bus = 0; bus < 256; ++bus) {
        for (unsigned int device = 0; device < 32; ++device) {
            for (unsigned int function = 0; function < 8; ++function) {
                uint32_t id = pci_read((uint8_t)bus, (uint8_t)device,
                                       (uint8_t)function, 0x00);
                uint16_t vendor = (uint16_t)id;
                if (vendor == 0xFFFF) {
                    if (function == 0) break;
                    continue;
                }
                uint32_t class_reg = pci_read((uint8_t)bus, (uint8_t)device,
                                               (uint8_t)function, 0x08);
                if ((uint8_t)(class_reg >> 24) != 0x0C ||
                    (uint8_t)(class_reg >> 16) != 0x03 ||
                    controller_count == USB_CONTROLLER_MAX)
                    continue;

                usb_controller_t *entry = &controllers[controller_count++];
                entry->bus = (uint8_t)bus;
                entry->device = (uint8_t)device;
                entry->function = (uint8_t)function;
                entry->interface = (uint8_t)(class_reg >> 8);
                entry->vendor = vendor;
                entry->product = (uint16_t)(id >> 16);
            }
        }
    }
    (void)xhci_init();
}

bool usb_has_controller(void)
{
    return controller_count != 0;
}

void usb_print_devices(void)
{
    if (!controller_count) {
        print_str("Nessun controller USB rilevato sul bus PCI.\n");
        xhci_print_devices();
        return;
    }
    print_str("Controller USB rilevati: ");
    print_decimal(controller_count);
    print_char('\n');
    for (unsigned int i = 0; i < controller_count; ++i) {
        const usb_controller_t *entry = &controllers[i];
        print_str("  "); print_str(controller_name(entry->interface));
        print_str(" PCI "); print_decimal(entry->bus); print_char(':');
        print_decimal(entry->device); print_char('.'); print_decimal(entry->function);
        print_str(" vendor="); print_hex16(entry->vendor);
        print_str(" device="); print_hex16(entry->product); print_char('\n');
    }
    xhci_print_devices();
}
