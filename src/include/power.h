// Fire Loom Power Management
#pragma once

// Reboot system
void power_init_from_multiboot(const void *multiboot_info);
void system_reboot(void);

// Shutdown system (ACPI or fallback)
void system_shutdown(void);

// Halt CPU
void system_halt(void);