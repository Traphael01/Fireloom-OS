# FireLoom Kernel Makefile
# Bare-metal x86_64 with MicroPython embedded

# ─── Source Files ─────────────────────────────────────────────────────────────
kernel_source_files := $(shell find src/kernel -name *.c 2>/dev/null)
kernel_object_files := $(patsubst src/kernel/%.c, build/kernel/%.o, $(kernel_source_files))

x86_64_c_source_files := $(shell find src/arch -name *.c 2>/dev/null)
x86_64_c_object_files := $(patsubst src/arch/%.c, build/x86_64/%.o, $(x86_64_c_source_files))

x86_64_asm_source_files := $(shell find src/arch -name *.asm 2>/dev/null)
x86_64_asm_object_files := $(patsubst src/arch/%.asm, build/x86_64/%.o, $(x86_64_asm_source_files))

x86_64_object_files := $(x86_64_c_object_files) $(x86_64_asm_object_files)

# ─── Embedded MicroPython ─────────────────────────────────────────────────────
MICROPYTHON_DIR := micropython/out/embed
micropython_source_files := $(shell find $(MICROPYTHON_DIR) -name '*.c' \
	! -path '*/port/mphalport.c' 2>/dev/null)
micropython_object_files := $(patsubst $(MICROPYTHON_DIR)/%.c, \
	build/micropython/%.o, $(micropython_source_files))
HAVE_MICROPY := $(if $(wildcard $(MICROPYTHON_DIR)/port/embed_util.c),yes,no)

ifeq ($(HAVE_MICROPY),yes)
    PYTHON_DEFINES := -DHAVE_MICROPY=1
    $(info [Python] Embedded MicroPython sources found in $(MICROPYTHON_DIR))
else
    PYTHON_DEFINES := -DHAVE_MICROPY=0
    $(warning [Python] Embedded sources not generated yet)
endif

# ─── DOOM WAD incorporato ─────────────────────────────────────────────────────
# Se doom/doom1.wad esiste finisce dentro kernel.bin: l'installer lo scrive
# in program/doom/ da solo (fallback: copia dal disco live).
DOOM_WAD := $(wildcard doom/doom1.wad)
ifeq ($(DOOM_WAD),)
    WAD_BIN :=
    $(info [DOOM] doom/doom1.wad assente: niente WAD incorporato)
else
    WAD_BIN := -b binary doom/doom1.wad
    $(info [DOOM] WAD incorporato: $(DOOM_WAD))
endif

# ─── Compiler Configuration ────────────────────────────────────────────────────
# ─── DOOM (doomgeneric col backend FireLoom/flwm) ──────────────────────────────
# Stessa lista oggetti del Makefile upstream, meno il backend X11 (sostituito
# da src/kernel/doom_flwm.c). Niente SDL/X11: solo libc + framebuffer nostri.
DOOM_DIR := doom/doomgeneric
DOOM_NAMES := dummy am_map doomdef doomstat dstrings d_event d_items d_iwad \
	d_loop d_main d_mode d_net f_finale f_wipe g_game hu_lib hu_stuff info \
	i_cdmus i_endoom i_joystick i_scale i_sound i_system i_timer memio m_argv \
	m_bbox m_cheat m_config m_controls m_fixed m_menu m_misc m_random \
	p_ceilng p_doors p_enemy p_floor p_inter p_lights p_map p_maputl p_mobj \
	p_plats p_pspr p_saveg p_setup p_sight p_spec p_switch p_telept p_tick \
	p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky r_things sha1 \
	sounds statdump st_lib st_stuff s_sound tables v_video wi_stuff \
	w_checksum w_file w_main w_wad z_zone w_file_stdc i_input i_video doomgeneric
doom_object_files := $(patsubst %, build/doom/%.o, $(DOOM_NAMES))
DOOM_CFLAGS := -ffreestanding -fno-builtin -mno-red-zone -march=x86-64 -O2 \
	-Wall -Wno-unused-parameter -Wno-unused-function -Wno-sign-compare \
	-Wno-builtin-declaration-mismatch -Wno-incompatible-pointer-types \
	-Wno-implicit-function-declaration -Wno-address-of-packed-member \
	-Wno-maybe-uninitialized -Wno-int-conversion \
	-fstack-protector-strong -mstack-protector-guard=global \
	-DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE \
	-DHAVE_MICROPY=1
INCLUDES := -I src/include -I src/include/libc -I src/include/libc/sys \
	-I micropython -I $(MICROPYTHON_DIR) -I $(MICROPYTHON_DIR)/port \
	-I doom/doomgeneric \
	-I build

# CFLAGS: Removed -msse2, use -march=x86-64 for basic x86-64 compatibility
# Stack protector globale (niente TLS nel kernel): chi sborda lo stack
# viene fermato con messaggio invece di triplo-faultare muto.
STACKPROT := -fstack-protector-strong -mstack-protector-guard=global
CFLAGS   := -ffreestanding -fno-builtin -mno-red-zone -march=x86-64 -O2 -Wall \
            -Wno-builtin-declaration-mismatch \
            -Wno-incompatible-pointer-types \
            -Wno-implicit-function-declaration \
            -Wno-address-of-packed-member \
            -Wno-maybe-uninitialized \
            $(STACKPROT) \
            $(PYTHON_DEFINES)

LDFLAGS  := -n -T targets/x86_64/linker.ld
MICROPYTHON_CFLAGS := -ffreestanding -fno-builtin -fno-strict-aliasing \
	-mno-red-zone \
	-march=x86-64 -O2 -std=gnu99 -Wall \
	-fstack-protector-strong -mstack-protector-guard=global \
	-Wno-unused-parameter -Wno-unused-function -Wno-sign-compare \
	-Wno-builtin-declaration-mismatch -Wno-incompatible-pointer-types \
	-Wno-implicit-function-declaration -Wno-address-of-packed-member
MICROPYTHON_DEFINES := -DMICROPY_MODULE_FROZEN_MPY=1 \
	-DMICROPY_MODULE_FROZEN_STR=1 \
	-DMICROPY_QSTR_EXTRA_POOL=mp_qstr_frozen_const_pool
CFLAGS += $(MICROPYTHON_DEFINES)
MICROPYTHON_CFLAGS += $(MICROPYTHON_DEFINES)

CC       := x86_64-elf-gcc
LD       := x86_64-elf-ld
AS       := nasm

# ─── Build Rules ──────────────────────────────────────────────────────────────
# Logo splash: generato dal PNG in build/ prima di compilare splash.o
build/splash_logo.h: loghi/logo_1080_PNG.png tools/png2c.py
	@mkdir -p build
	@python3 tools/png2c.py loghi/logo_1080_PNG.png build/splash_logo.h

build/kernel/splash.o: build/splash_logo.h

$(kernel_object_files): build/kernel/%.o : src/kernel/%.c
	@mkdir -p $(dir $@)
	$(CC) -c $(INCLUDES) $(CFLAGS) \
	    $(patsubst build/kernel/%.o, src/kernel/%.c, $@) -o $@

$(x86_64_c_object_files): build/x86_64/%.o : src/arch/%.c
	@mkdir -p $(dir $@)
	$(CC) -c $(INCLUDES) $(CFLAGS) \
	    $(patsubst build/x86_64/%.o, src/arch/%.c, $@) -o $@

$(x86_64_asm_object_files): build/x86_64/%.o : src/arch/%.asm
	@mkdir -p $(dir $@)
	$(AS) -f elf64 $(patsubst build/x86_64/%.o, src/arch/%.asm, $@) -o $@


$(micropython_object_files): build/micropython/%.o : $(MICROPYTHON_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) -c $(INCLUDES) $(MICROPYTHON_CFLAGS) $(PYTHON_DEFINES) $< -o $@

$(doom_object_files): build/doom/%.o : $(DOOM_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) -c $(INCLUDES) $(DOOM_CFLAGS) $< -o $@

.PHONY: build-x86_64
build-x86_64:
	@./micropython/build.sh
	$(MAKE) build-x86_64-kernel

.PHONY: build-x86_64-kernel
build-x86_64-kernel: $(kernel_object_files) $(x86_64_object_files) $(micropython_object_files) $(doom_object_files)
	@mkdir -p dist/x86_64 build
	@echo "[EFI] Generating standalone FireLoom UEFI loader..."
	@if ! command -v grub-mkimage >/dev/null 2>&1 || \
	   [ ! -d /usr/lib/grub/x86_64-efi ]; then \
		echo "[EFI] Installo i moduli GRUB UEFI mancanti..."; \
		apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y grub-efi-amd64-bin mtools || \
		{ echo "[EFI] ERRORE: impossibile installare grub-efi-amd64-bin. Ricostruisci l'immagine buildenv con il Dockerfile aggiornato."; exit 1; }; \
	fi
	@grub-mkimage --format=x86_64-efi \
	    --output=dist/x86_64/fireloom-grubx64.efi \
	    --prefix=/EFI/FIRELOOM \
	    --config=targets/x86_64/efi/grub.cfg \
	    all_video part_gpt part_msdos fat exfat search search_fs_file multiboot2
	@ld -r -b binary -o build/fireloom_grub_efi.o dist/x86_64/fireloom-grubx64.efi
	@echo "[LINK] Linking kernel objects..."
	$(LD) $(LDFLAGS) -o dist/x86_64/kernel.bin \
	    $(kernel_object_files) $(x86_64_object_files) $(micropython_object_files) $(doom_object_files) build/fireloom_grub_efi.o
	@cp dist/x86_64/kernel.bin targets/x86_64/iso/boot/kernel.bin
	@echo "[LINK] Embedding install kernel blob..."
	$(LD) $(LDFLAGS) -m elf_x86_64 --oformat elf64-x86-64 -o dist/x86_64/kernel.bin \
	    $(kernel_object_files) $(x86_64_object_files) $(micropython_object_files) $(doom_object_files) build/fireloom_grub_efi.o \
	    -b binary targets/x86_64/iso/boot/kernel.bin $(WAD_BIN)
	@cp dist/x86_64/kernel.bin targets/x86_64/iso/boot/kernel.bin
	@echo "[ISO] Creating ISO image..."
	@if [ ! -d /usr/lib/grub/x86_64-efi ]; then \
		echo "[ISO] moduli UEFI non trovati, provo a installarli (serve rete)..."; \
		(apt-get update && apt-get install -y grub-efi-amd64-bin mtools) || \
		echo "[ISO] ATTENZIONE: solo BIOS legacy, su PC solo-UEFI non parte"; \
	fi
	@grub-mkrescue -o dist/x86_64/kernel.iso targets/x86_64/iso
	@echo "[OK] Kernel built: dist/x86_64/kernel.bin"

.PHONY: build
build: build-x86_64

.PHONY: rebuild
rebuild: clean build

.PHONY: run
run: build
	qemu-system-x86_64 -machine pc,i8042=off -boot d \
		-cdrom dist/x86_64/kernel.iso -hda disk.img \
		-device qemu-xhci,id=xhci \
		-device usb-kbd,bus=xhci.0 -device usb-mouse,bus=xhci.0

.PHONY: run-ps2
run-ps2: build
	qemu-system-x86_64 -boot d -cdrom dist/x86_64/kernel.iso -hda disk.img

.PHONY: run-usb-mouse
run-usb-mouse: build
	qemu-system-x86_64 -boot d -cdrom dist/x86_64/kernel.iso -hda disk.img \
		-device qemu-xhci,id=xhci \
		-device usb-mouse,bus=xhci.0

# ─── DOOM WAD ─────────────────────────────────────────────────────────────────
# Mette doom/doom1.wad (portato da te) in data.img (MBR + partizione exFAT),
# il disco che avvii diretto. Fuori dal container: serve python3 host.
.PHONY: wad
wad:
	@command -v python3 >/dev/null || (echo "make wad: python3 manca qui; eseguilo FUORI dal container (host)"; exit 1)
	python3 inject_exfat_tests.py data.img

# ─── Cleaning ─────────────────────────────────────────────────────────────────
.PHONY: clean
clean:
	@echo "[CLEAN] Removing build artifacts..."
	@rm -rf build dist
	@rm -f targets/x86_64/iso/boot/kernel.bin

.PHONY: clean-all
clean-all: clean
	@echo "[CLEAN] Removing MicroPython..."
	@./micropython/build.sh clean

# ─── Help ─────────────────────────────────────────────────────────────────────
.PHONY: help
help:
	@echo "FireLoom Kernel Build System"
	@echo ""
	@echo "Targets:"
	@echo "  make build           - Build kernel (default)"
	@echo "  make rebuild         - Clean and build"
	@echo "  make run             - Build and run with USB HID only (no PS/2 emulation)"
	@echo "  make run-ps2         - Build and run with QEMU's PS/2 devices"
	@echo "  make run-usb-mouse  - Build and run with PS/2 keyboard plus USB mouse"
	@echo "  make clean           - Remove build artifacts"
	@echo "  make clean-all       - Clean everything (including MicroPython)"
	@echo "  make help            - Show this message"
	@echo ""
	@echo "MicroPython uses micropython_src and is embedded during make build."

.DEFAULT_GOAL := build
