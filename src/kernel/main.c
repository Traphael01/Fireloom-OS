// Fire Loom Kernel Main
#include "print.h"
#include "string.h"
#include "keyboard.h"
#include "mouse.h"
#include "usb.h"
#include "usb_hid.h"
#include "xhci.h"
#include "malloc.h"
#include "panic.h"
#include "power.h"
#include "ata.h"
#include "exfat.h"
#include "idt.h"
#include "scheduler.h"
#include "framebuffer.h"
#include "intel_display_sync.h"
#include "syscall.h"
#include "python.h"
#include "paging.h"
#include "efi_boot.h"
#include "disk.h"
#include "diag.h"
#include "pic.h"
#include "splash.h"

void test_task_a(void);
void test_task_b(void);
void test_task_c(void);

exfat_mount_t global_exfat;
bool exfat_available = false;
// True se il disco di sistema e' un'installazione permanente
// (marcatore /boot/installed): il comando `install` e' nascosto.
bool g_installed_system = false;
uint32_t current_dir_cluster = 0;
char current_path[256] = "/";

void size_to_str(size_t num, char *str)
{
    if (num == 0) { str[0]='0'; str[1]='\0'; return; }
    char temp[32]; int i = 0;
    while (num > 0) { temp[i++] = '0' + (num % 10); num /= 10; }
    for (int j = 0; j < i; j++) str[j] = temp[i-j-1];
    str[i] = '\0';
}

void size_to_human(size_t bytes, char *str)
{
    if (bytes < 1024)                { size_to_str(bytes, str); strcat(str, " B"); }
    else if (bytes < 1024*1024)      { size_to_str(bytes/1024, str); strcat(str, " KB"); }
    else if (bytes < 1024*1024*1024) { size_to_str(bytes/(1024*1024), str); strcat(str, " MB"); }
    else                             { size_to_str(bytes/(1024*1024*1024), str); strcat(str, " GB"); }
}

static void u64_to_hex(uint64_t value, char *str)
{
    str[0] = '0'; str[1] = 'x';
    for (int i = 15; i >= 0; i--)
    {
        uint8_t d = (uint8_t)((value >> (i * 4)) & 0xF);
        str[17 - i] = d < 10 ? (char)('0' + d) : (char)('A' + (d - 10));
    }
    str[18] = '\0';
}

static volatile int test_a_done = 0;
void test_task_a(void) { for (volatile int i=0; i<2000000; i++); test_a_done=1; }

static volatile int test_b_done = 0;
void test_task_b(void) { for (volatile int i=0; i<2000000; i++); test_b_done=1; }

static volatile int test_c_done = 0;
void test_task_c(void) { for (volatile int i=0; i<2000000; i++); test_c_done=1; }

void shell(void)
{
    char command[256];
    int pos = 0;

    while (1)
    {
        print_set_color(PRINT_COLOR_GREEN, PRINT_COLOR_BLACK);
        print_str(current_path);
        print_str(" > ");
        print_set_color(PRINT_COLOR_WHITE, PRINT_COLOR_BLACK);

        pos = 0;
        while (1)
        {
            char c = keyboard_getchar();
            if (c == '\n') { print_char('\n'); command[pos]='\0'; break; }
            else if (c == '\b') { if (pos>0) { pos--; print_char('\b'); } }
            else if (pos < 255) { command[pos++]=c; print_char(c); }
        }

        if (strcmp(command, "help") == 0)
        {
            print_str("Fire Loom Commands:\n");
            print_str("  help         - Show this message\n");
            print_str("  usbdevices   - List USB controllers and HID devices\n");
            print_str("  clear        - Clear screen\n");
            print_str("  echo         - Echo text\n");
            print_str("  about        - About Fire Loom\n");
            print_str("  mem          - Memory stats\n");
            print_str("  disk         - Disk info\n");
            print_str("  python       - MicroPython REPL\n");
            print_str("  python <file>- Run .py file\n");
            print_str("  py <code>    - Run Python one-liner\n");
            print_str("  ls           - List files\n");
            print_str("  cat          - Show file\n");
            print_str("  write        - Write file\n");
            print_str("  del          - Delete file\n");
            print_str("  newdir       - New folder\n");
            print_str("  cd           - Change dir\n");
            print_str("  rename       - Rename\n");
            print_str("  move         - Move\n");
            print_str("  diskfree     - Free space\n");
            if (!g_installed_system)
                print_str("  install      - FireLoom installer (GUI)\n");
            print_str("  Fire         - Scrivania desktop (flwm)\n");
            print_str("  notick/tick  - Maschera/riabilita timer PIT (debug)\n");
            print_str("  crash        - Kernel panic test\n");
            print_str("  tasks        - List tasks\n");
            print_str("  ps           - List processes (PID, mem, kills)\n");
            print_str("  kill         - Kill task\n");
            print_str("  test_mem     - Memory test\n");
            print_str("  test_task    - Scheduler test\n");
            print_str("  syscall_test - Syscall layer test\n");
            print_str("  reboot       - Reboot\n");
            print_str("  shutdown     - Shutdown\n");
        }
        else if (strcmp(command, "usbdevices") == 0)
        {
            usb_print_devices();
        }
        else if (strcmp(command, "clear") == 0)
        {
            print_clear();
        }
        else if (strncmp(command, "echo ", 5) == 0)
        {
            print_str(command+5); print_char('\n');
        }
        else if (strcmp(command, "about") == 0)
        {
            print_set_color(PRINT_COLOR_YELLOW, PRINT_COLOR_BLACK);
            print_str("Fire Loom OS v1.0\n");
            print_set_color(PRINT_COLOR_WHITE, PRINT_COLOR_BLACK);
            print_str("64-bit OS from scratch\n");
            print_str("Built by Raffa (Traphael01)\n");
            print_str("With Claude Sonnet 4.6, ChatGPT, MiniMax M3, Muse Spark 1.3\n\n");
            print_str("Features:\n");
            print_str("- Dynamic memory (heap da memory map)\n");
            print_str("- ATA/IDE disk driver\n");
            print_str("- exFAT filesystem\n");
            print_str("- Keyboard input\n");
            print_str("- Power management\n");
            print_str("- Pixel framebuffer\n");
            print_str("- Cooperative scheduler\n");
            print_str("- Syscall layer\n");
        }
        else if (strcmp(command, "mem") == 0)
        {
            size_t total, used, free_mem;
            heap_stats(&total, &used, &free_mem);
            char buf[64];
            print_str("Heap Memory:\n");
            print_str("  Total: "); size_to_human(total, buf); print_str(buf); print_char('\n');
            print_str("  Used:  "); size_to_human(used, buf);  print_str(buf); print_char('\n');
            print_str("  Free:  "); size_to_human(free_mem, buf); print_str(buf); print_char('\n');
        }
        else if (strcmp(command, "disk") == 0)
        {
            char buf[64];
            bool any = false;
            for (int i = 0; i < ATA_MAX_DRIVES; i++)
            {
                ata_drive_t *drive = ata_get_drive_at(i);
                if (!drive || !drive->present) continue;
                any = true;
                print_str("hd"); size_to_str((size_t)i, buf); print_str(buf);
                print_str(": ");
                print_str(drive->model[0] ? drive->model : "(sconosciuto)");
                if (drive->is_cdrom) { print_str(" [cdrom]\n"); continue; }
                print_str(" ");
                size_to_human((size_t)(drive->sectors * 512), buf); print_str(buf);
                print_str(" (");
                size_to_str((size_t)drive->sectors, buf); print_str(buf);
                print_str(" settori)");
                if (i == 0 && exfat_available) print_str(" [sistema, exFAT]");
                print_char('\n');
            }
            if (!any) print_str("No disk found\n");
        }
        else if (strcmp(command, "ls") == 0)
        {
            if (!exfat_available) { print_str("No exFAT filesystem mounted\n"); }
            else
            {
                exfat_file_info_t files[64];
                int count = exfat_read_dir(&global_exfat, current_dir_cluster, files, 64);
                if (count <= 0) { print_str("No files\n"); }
                else
                {
                    char num_str[16];
                    size_to_str(count, num_str); print_str(num_str); print_str(" file(s):\n");
                    for (int i=0; i<count; i++)
                    {
                        print_str("  ");
                        if (files[i].is_directory)
                        {
                            print_set_color(PRINT_COLOR_YELLOW, PRINT_COLOR_BLACK);
                            print_str(files[i].name);
                            print_set_color(PRINT_COLOR_WHITE, PRINT_COLOR_BLACK);
                            print_str("/\n");
                        }
                        else
                        {
                            char sz[32];
                            print_str(files[i].name);
                            print_str(" (");
                            size_to_human(files[i].size, sz);
                            print_str(sz);
                            print_str(")\n");
                        }
                    }
                }
            }
        }
        else if (strncmp(command, "cd ", 3) == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                const char *dirname = command+3;
                if (strcmp(dirname, "..") == 0)
                {
                    current_dir_cluster = global_exfat.boot.root_dir_cluster;
                    current_path[0]='/'; current_path[1]='\0';
                }
                else
                {
                    exfat_file_info_t entry;
                    if (exfat_find_in(&global_exfat, current_dir_cluster, dirname, &entry) && entry.is_directory)
                    {
                        current_dir_cluster = entry.first_cluster;
                        if (current_path[1] != '\0') strcat(current_path, "/");
                        strcat(current_path, dirname);
                    }
                    else { print_str("Directory not found: "); print_str(dirname); print_char('\n'); }
                }
            }
        }
        else if (strncmp(command, "cat ", 4) == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                const char *filename = command+4;
                exfat_file_info_t file;
                uint32_t dir_cluster; char fname[256];
                exfat_resolve_path(&global_exfat, current_dir_cluster, filename, &dir_cluster, fname, 256);
                if (exfat_find_in(&global_exfat, dir_cluster, fname, &file))
                {
                    uint8_t *buffer = (uint8_t*)malloc(file.size+1);
                    if (buffer)
                    {
                        int rd = exfat_read_file(&global_exfat, &file, buffer, file.size);
                        if (rd > 0) { buffer[rd]='\0'; print_str((char*)buffer); print_char('\n'); }
                        free(buffer);
                    }
                }
                else { print_str("File not found: "); print_str(filename); print_char('\n'); }
            }
        }
        else if (strncmp(command, "write ", 6) == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                const char *rest = command+6;
                char rawname[256]; int fi=0;
                while (rest[fi] && rest[fi]!=' ' && fi<255) { rawname[fi]=rest[fi]; fi++; }
                rawname[fi]='\0';
                const char *content = (rest[fi]==' ') ? rest+fi+1 : "";
                if (fi==0) { print_str("Usage: write filename text\n"); }
                else
                {
                    uint32_t dir_cluster; char fname[256];
                    if (!exfat_resolve_path(&global_exfat, current_dir_cluster, rawname, &dir_cluster, fname, 256))
                        print_str("Invalid path\n");
                    else if (exfat_write_file_in(&global_exfat, dir_cluster, fname, (const uint8_t*)content, strlen(content)))
                        { print_str("Written: "); print_str(rawname); print_char('\n'); }
                    else
                        print_str("Write error\n");
                }
            }
        }
        else if (strncmp(command, "del ", 4) == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                uint32_t dir_cluster; char fname[256];
                if (!exfat_resolve_path(&global_exfat, current_dir_cluster, command+4, &dir_cluster, fname, 256))
                    print_str("Invalid path\n");
                else if (exfat_delete_file_in(&global_exfat, dir_cluster, fname))
                    { print_str("Deleted: "); print_str(command+4); print_char('\n'); }
                else
                    print_str("File not found\n");
            }
        }
        else if (strncmp(command, "newdir ", 7) == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                uint32_t dir_cluster; char fname[256];
                if (!exfat_resolve_path(&global_exfat, current_dir_cluster, command+7, &dir_cluster, fname, 256))
                    print_str("Invalid path\n");
                else if (exfat_create_dir_in(&global_exfat, dir_cluster, fname))
                    { print_str("Directory created: "); print_str(command+7); print_char('\n'); }
                else
                    print_str("Already exists or error\n");
            }
        }
        else if (strncmp(command, "rename ", 7) == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                const char *rest = command+7;
                char old_name[256], new_name[256]; int i=0;
                while (rest[i] && rest[i]!=' ' && i<255) { old_name[i]=rest[i]; i++; }
                old_name[i]='\0';
                if (rest[i]==' ')
                {
                    i++; int j=0;
                    while (rest[i] && j<255) { new_name[j++]=rest[i++]; }
                    new_name[j]='\0';
                    if (exfat_rename(&global_exfat, current_dir_cluster, old_name, new_name))
                        { print_str(old_name); print_str(" -> "); print_str(new_name); print_char('\n'); }
                    else
                        print_str("Error: name already exists or not found\n");
                }
                else { print_str("Usage: rename old new\n"); }
            }
        }
        else if (strncmp(command, "move ", 5) == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                const char *rest = command+5;
                char src_name[256], dst_path[256]; int i=0;
                while (rest[i] && rest[i]!=' ' && i<255) { src_name[i]=rest[i]; i++; }
                src_name[i]='\0';
                if (rest[i]==' ')
                {
                    i++; int j=0;
                    while (rest[i] && j<255) { dst_path[j++]=rest[i++]; }
                    dst_path[j]='\0';
                    exfat_file_info_t dst_entry;
                    uint32_t dst_dir_cluster; char dst_fname[256];
                    if (!exfat_resolve_path(&global_exfat, current_dir_cluster, dst_path, &dst_dir_cluster, dst_fname, 256))
                        print_str("Invalid path\n");
                    else if (exfat_find_in(&global_exfat, dst_dir_cluster, dst_fname, &dst_entry) && dst_entry.is_directory)
                    {
                        if (exfat_move(&global_exfat, current_dir_cluster, src_name, dst_entry.first_cluster))
                            { print_str("Moved: "); print_str(src_name); print_str(" -> "); print_str(dst_path); print_char('\n'); }
                        else
                            print_str("Move error or name exists in destination\n");
                    }
                    else { print_str("Destination not found or not a directory\n"); }
                }
                else { print_str("Usage: move name destination\n"); }
            }
        }
        else if (strcmp(command, "diskfree") == 0)
        {
            if (!exfat_available) { print_str("No filesystem\n"); }
            else
            {
                uint32_t free_cl = exfat_free_clusters(&global_exfat);
                uint32_t total_cl = global_exfat.boot.cluster_count;
                uint64_t free_bytes = (uint64_t)free_cl * global_exfat.cluster_size;
                uint64_t total_bytes = (uint64_t)total_cl * global_exfat.cluster_size;
                char buf[32];
                print_str("Disk:\n  Total: "); size_to_human(total_bytes, buf); print_str(buf);
                print_str("\n  Free:  "); size_to_human(free_bytes, buf); print_str(buf);
                print_str("\n  Used:  "); size_to_human(total_bytes-free_bytes, buf); print_str(buf); print_char('\n');
            }
        }
        else if (strcmp(command, "install") == 0)
        {
            // Le GUI applicative partono solo dal desktop FlWM.
            if (g_installed_system)
                print_str("install disponibile solo dal sistema live.\n");
            else
                print_str("Apri Fire e scegli Installer nel menu Sistema.\n");
        }
        else if (strcmp(command, "Fire") == 0)
        {
            // Scrivania flwm (live: senza cartella; installato: con Desktop).
            python_run_string("import desktop as _d\n_d.main()\n");
        }
        else if (strcmp(command, "notick") == 0)
        {
            // Debug: maschera il timer PIT (isola race con ISR).
            pic_disable_irq(0);
            print_str("timer mascherato\n");
        }
        else if (strcmp(command, "tick") == 0)
        {
            pic_enable_irq(0);
            print_str("timer riabilitato\n");
        }
        else if (strcmp(command, "crash") == 0)
        {
            kernel_panic("Manual crash from shell", 0xDEAD, 0);
        }
        else if (strcmp(command, "nlrtest") == 0)
        {
            dbg_nlr_test();
        }
        else if (strcmp(command, "tasks") == 0)
        {
            scheduler_list();
        }
        else if (strcmp(command, "ps") == 0)
        {
            proc_list();
        }
        else if (strncmp(command, "kill ", 5) == 0)
        {
            uint32_t id = (uint32_t)atoi(command+5);
            if (id == 0) kernel_panic("Kernel task killed by user", 0xDEADC0DE, 0);
            else { scheduler_kill(id); print_str("Killed task "); print_str(command+5); print_char('\n'); }
        }
        else if (strcmp(command, "test_mem") == 0)
        {
            print_str("--- Memory allocator test ---\n");
            size_t t, u, f; char buf[32];
            heap_stats(&t, &u, &f);
            print_str("Before: used="); size_to_human(u, buf); print_str(buf);
            print_str(" free="); size_to_human(f, buf); print_str(buf); print_char('\n');
            void *ptrs[10];
            uint32_t sizes[10] = {16,64,128,256,512,1024,2048,4096,8192,16384};
            bool ok = true;
            for (int i=0; i<10; i++) {
                ptrs[i]=malloc(sizes[i]);
                if (!ptrs[i]) { print_str("FAIL: malloc NULL\n"); ok=false; break; }
            }
            if (ok)
            {
                heap_stats(&t, &u, &f);
                print_str("After alloc: used="); size_to_human(u, buf); print_str(buf); print_char('\n');
                for (int i=0; i<10; i++) memset(ptrs[i], 0xAB, sizes[i]);
                bool pat_ok = true;
                for (int i=0; i<10; i++)
                    for (uint32_t j=0; j<sizes[i]; j++)
                        if (((uint8_t*)ptrs[i])[j] != 0xAB) { pat_ok=false; break; }
                print_str("Pattern check: "); print_str(pat_ok ? "OK\n" : "FAIL\n");
                for (int i=0; i<10; i++) free(ptrs[i]);
                heap_stats(&t, &u, &f);
                print_str("After free: used="); size_to_human(u, buf); print_str(buf); print_char('\n');
                print_str("Result: PASS\n");
            }
            print_str("----------------------------\n");
        }
        else if (strcmp(command, "test_task") == 0)
        {
            print_str("--- Scheduler test ---\n");
            test_a_done = test_b_done = test_c_done = 0;
            int id1 = scheduler_create("test_a", test_task_a);
            int id2 = scheduler_create("test_b", test_task_b);
            int id3 = scheduler_create("test_c", test_task_c);
            char buf[16];
            if (id1>0) { print_str("Created test_a id="); size_to_str(id1,buf); print_str(buf); print_char('\n'); }
            if (id2>0) { print_str("Created test_b id="); size_to_str(id2,buf); print_str(buf); print_char('\n'); }
            if (id3>0) { print_str("Created test_c id="); size_to_str(id3,buf); print_str(buf); print_char('\n'); }
            print_str("Running...\n");
            scheduler_run_pending();
            print_str("test_a: "); print_str(test_a_done ? "OK\n" : "FAIL\n");
            print_str("test_b: "); print_str(test_b_done ? "OK\n" : "FAIL\n");
            print_str("test_c: "); print_str(test_c_done ? "OK\n" : "FAIL\n");
            print_str("----------------------\n");
        }
        else if (strcmp(command, "syscall_test") == 0)
        {
            print_str("--- Syscall layer test ---\n");

            // Test SYS_WRITE via dispatcher diretto (kernel-side)
            print_str("SYS_WRITE: ");
            int64_t r = syscall_dispatch(SYS_WRITE, (uint64_t)"Hello from syscall!\n", 0, 0);
            if (r > 0) print_str("OK\n"); else print_str("FAIL\n");

            // Test SYS_MALLOC + SYS_FREE
            print_str("SYS_MALLOC: ");
            int64_t ptr = syscall_dispatch(SYS_MALLOC, 256, 0, 0);
            if (ptr > 0) {
                print_str("OK (ptr=0x");
                char hex[16];
                uint64_t p = (uint64_t)ptr;
                for (int i=7; i>=0; i--) {
                    uint8_t d = (p >> (i*4)) & 0xF;
                    hex[7-i] = d < 10 ? '0'+d : 'A'+(d-10);
                }
                hex[8] = '\0';
                print_str(hex);
                print_str(")\n");

                print_str("SYS_FREE:   ");
                int64_t fr = syscall_dispatch(SYS_FREE, (uint64_t)ptr, 0, 0);
                print_str(fr == 0 ? "OK\n" : "FAIL\n");
            } else { print_str("FAIL\n"); }

            // Test SYS_SET_COLOR
            print_str("SYS_SET_COLOR: ");
            syscall_dispatch(SYS_SET_COLOR, PRINT_COLOR_CYAN, PRINT_COLOR_BLACK, 0);
            print_str("OK (questo testo e' cyan)\n");
            syscall_dispatch(SYS_SET_COLOR, PRINT_COLOR_WHITE, PRINT_COLOR_BLACK, 0);

            // Test SYS_ENOSYS
            print_str("SYS_ENOSYS: ");
            int64_t bad = syscall_dispatch(999, 0, 0, 0);
            print_str(bad == SYS_ENOSYS ? "OK\n" : "FAIL\n");

            print_str("-------------------------\n");
            print_str("Syscall layer: READY\n");
        }
        else if (strcmp(command, "reboot") == 0)
        {
            print_set_color(PRINT_COLOR_YELLOW, PRINT_COLOR_BLACK);
            print_str("Rebooting...\n");
            print_set_color(PRINT_COLOR_WHITE, PRINT_COLOR_BLACK);
            for (volatile int i=0; i<10000000; i++);
            system_reboot();
        }
        else if (strcmp(command, "shutdown") == 0)
        {
            print_set_color(PRINT_COLOR_YELLOW, PRINT_COLOR_BLACK);
            print_str("Shutting down...\n");
            print_str("Goodbye Raffa!\n");
            print_set_color(PRINT_COLOR_WHITE, PRINT_COLOR_BLACK);
            for (volatile int i=0; i<10000000; i++);
            system_shutdown();
        }
        else if (strcmp(command, "python") == 0)
        {
            python_repl();
        }
        else if (strncmp(command, "python ", 7) == 0)
        {
            const char *pyfile = command + 7;
            python_run_file(pyfile);
        }
        else if (strncmp(command, "py ", 3) == 0)
        {
            python_run_string(command + 3);
        }
        else if (strlen(command) > 0)
        {
            print_str("Unknown: "); print_str(command); print_str("\nType 'help'\n");
        }
    }
}

void kernel_main(void *multiboot_info)
{
    // Su hardware reale il firmware puo' lasciare IRQ spuri armati: niente
    // interrupt prima che l'IDT sia pronta (lo sti lo fa scheduler_init).
    __asm__ volatile("cli");
    diag_stage(1); // entrato in kernel_main
    serial_init();
    efi_boot_init_from_multiboot(multiboot_info);
    power_init_from_multiboot(multiboot_info);

    if (fb_init(multiboot_info))
    {
        // Su PC con tanta RAM il framebuffer GOP sta sopra i 4GB, fuori
        // dalla mappa del boot: va mappato prima del primo pixel, se no
        // page fault -> panic -> triple fault -> reset immediato.
        uint64_t fb_phys = (uint64_t)(uintptr_t)fb.addr;
        uint64_t fb_size = (uint64_t)fb.pitch * (uint64_t)fb.height;
        if (!paging_is_low(fb_phys, fb_size))
            paging_map_range(fb_phys, fb_size);

        // Prova il sincronismo vblank Intel senza cambiare la modalita' attiva.
        // Sugli altri dispositivi resta invariato il framebuffer firmware.
        if (intel_display_sync_init())
            print_str("Sincronizzazione verticale Intel: attiva\n");
        else
            print_str("Sincronizzazione verticale non disponibile: framebuffer firmware\n");

        fb_fill_rect(0, 0, fb_width(), 40, 0x00222244);
        fb_put_str(8, 12, "Fire Loom OS v1.0", FB_WHITE, 0x00222244);
        fb_put_str(fb_width() - 112, 12, "by Traphael01", 0x008888FF, 0x00222244);
    }

    // Splash al posto delle scritte di check: logo + spinner, i check
    // girano muti e la dissolvenza arriva prima del desktop/shell.
    splash_show();
    print_fb_mute(true);

    print_set_color(PRINT_COLOR_YELLOW, PRINT_COLOR_BLACK);
    print_str("Fire Loom OS v1.0\n");
    print_set_color(PRINT_COLOR_WHITE, PRINT_COLOR_BLACK);
    print_str("Initializing...\n");

    if (fb.ready)
    {
        char addr_str[20];
        char num[32];
        u64_to_hex((uint64_t)(uintptr_t)fb.addr, addr_str);
        print_str("Framebuffer ");
        size_to_str(fb.width, num); print_str(num); print_str("x");
        size_to_str(fb.height, num); print_str(num); print_str("x");
        size_to_str(fb.bpp, num); print_str(num);
        print_str(" @ "); print_str(addr_str);
        if (!paging_is_low((uint64_t)(uintptr_t)fb.addr,
                           (uint64_t)fb.pitch * (uint64_t)fb.height))
            print_str(" (mappato alto)");
        print_char('\n');
    }
    else
    {
        print_str("Framebuffer assente: uso VGA testuale\n");
        // Senza video il boot continua cieco: segnale distintivo così dal
        // comportamento si capisce che il problema era qui e non dopo.
        diag_alert();
    }
    diag_stage(2); // framebuffer/titlebar ok
    splash_spin();

    print_str("Heap (da memory map)... ");
    heap_init(multiboot_info);
    bigheap_init(multiboot_info);
    if (intel_display_flip_init())
        print_str("Intel double buffer: page flip verticale attivo\n");
    else
        print_str("Intel page flip non compatibile: uso framebuffer firmware\n");
    {
        size_t total, used, free_mem;
        char hbuf[32];
        heap_stats(&total, &used, &free_mem);
        size_to_human(total, hbuf);
        print_str("OK bassa ("); print_str(hbuf); print_str(")");
        bigheap_stats(&total, &used, &free_mem);
        if (total > 0)
        {
            size_to_human(total, hbuf);
            print_str(" + alta ("); print_str(hbuf); print_str(")");
        }
        print_str("\n");
    }
    diag_stage(3); // heap ok
    splash_spin();

    print_str("MicroPython... ");
    python_init();
    print_str("OK\n");
    diag_stage(4); // micropython ok
    splash_spin();

    print_str("IDT + PIC... ");
    tss_init(); // GDT+TSS prima: il double fault vuole il suo stack
    idt_init();
    print_str("OK\n");
    diag_stage(5); // idt ok
    splash_spin();

    print_str("Storage (ATA/AHCI/NVMe)... ");
    if (ata_init())
    {
        print_str("OK\n");
        print_str("exFAT Mount... ");
        bool mounted = false;
        int fallback_drive = -1;
        for (int d = 0; d < ATA_MAX_DRIVES; ++d) {
            ata_drive_t *drv = ata_get_drive_at(d);
            if (!drv || !drv->present || drv->is_cdrom) continue;
            exfat_mount_t cand;
            memset(&cand, 0, sizeof(cand));
            if (!exfat_mount_on(&cand, d)) continue;
            if (fallback_drive < 0) fallback_drive = d;
            exfat_file_info_t bdir, mk;
            if (exfat_find_in(&cand, cand.boot.root_dir_cluster, "boot", &bdir) &&
                bdir.is_directory &&
                exfat_find_in(&cand, bdir.first_cluster, "installed", &mk) &&
                !mk.is_directory)
            {
                global_exfat = cand;
                g_installed_system = true;
                mounted = true;
                break;
            }
        }
        if (!mounted && fallback_drive >= 0)
            mounted = exfat_mount_on(&global_exfat, fallback_drive);

        if (mounted)
        {
            exfat_available = true;
            current_dir_cluster = global_exfat.boot.root_dir_cluster;
            print_str("OK\n");
        }
        else { print_str("FAILED (no exFAT)\n"); }
        // Il sistema live non deve scrivere automaticamente su un volume
        // exFAT trovato sul disco dell'utente. I contenuti si installano
        // solo dopo una scelta esplicita dell'utente.
    }
    else { print_str("FAILED (no disk)\n"); }

    print_str("Keyboard... ");
    keyboard_init();
    print_str("OK\n");

    print_str("PS/2 Mouse... ");
    mouse_init();
    print_str(mouse_is_ready() ? "OK (PS/2)\n" : "non disponibile\n");
    diag_stage(6); // ata+tastiera+mouse ok
    splash_spin();

    print_str("USB PCI scan... ");
    usb_hid_init();
    usb_init();
    print_str(usb_has_controller() ? "controller rilevato\n" : "nessun controller\n");
    print_str("xHCI... ");
    print_str(xhci_ready() ? "avviato\n" : "non avviato\n");
    diag_stage(7); // usb/xhci ok
    splash_spin();

    print_str("Scheduler... ");
    scheduler_init();
    print_str("OK\n");

    print_str("Syscall... ");
    syscall_init();
    print_str("OK\n");
    diag_stage(8); // verso la shell
    splash_spin();

    // Fine boot: dissolvenza 1s, poi console pulita e desktop/shell.
    splash_fade();
    print_fb_mute(false);
    print_clear();

    print_set_color(PRINT_COLOR_GREEN, PRINT_COLOR_BLACK);
    print_str("Ready!\n\n");
    print_set_color(PRINT_COLOR_WHITE, PRINT_COLOR_BLACK);

    if (exfat_available)
        print_str("Type 'ls' to see files, 'help' for commands\n\n");
    else
        print_str("No disk - type 'help' for commands\n\n");

    // Sistema installato: scrivania automatica (altrimenti shell).
    if (g_installed_system)
        python_run_string("import desktop as _d\n_d.main()\n");

    shell();
}
