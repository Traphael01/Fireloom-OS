#!/bin/bash
# Build host-side del kernel FireLoom (senza docker): gcc+nasm+ld di sistema.
# Replica flags/obiettivi del Makefile. I .o MicroPython gia' pronti in
# build/micropython vengono riusati.
set -e
cd "$(dirname "$0")"
# nasm/mtools locali (niente sudo): ~/.local/bin, fallback /tmp di build precedenti
if [ -x "$HOME/.local/bin/fireloom-nasm" ]; then
    NASM="$HOME/.local/bin/fireloom-nasm"
else
    NASM=/tmp/nasmbuild/nasm-2.16.03/nasm
fi
MTOOLS_BIN=""
for c in "$HOME/.local/bin/fireloom-mtools" /tmp/opencode/mtoolsbuild/mtools-4.0.45/mtools; do
    if [ -x "$c" ]; then MTOOLS_BIN="$c"; break; fi
done
INCLUDES="-I src/include -I src/include/libc -I src/include/libc/sys -I micropython -I micropython/out/embed -I micropython/out/embed/port"
DEFINES="-DHAVE_MICROPY=1 -DMICROPY_MODULE_FROZEN_MPY=1 -DMICROPY_MODULE_FROZEN_STR=1 -DMICROPY_QSTR_EXTRA_POOL=mp_qstr_frozen_const_pool"
CFLAGS="-ffreestanding -fno-builtin -fno-stack-protector -fno-pie -fno-pic -mno-red-zone -march=x86-64 -O2 -Wall -Wno-builtin-declaration-mismatch -Wno-incompatible-pointer-types -Wno-implicit-function-declaration -Wno-address-of-packed-member -Wno-maybe-uninitialized $DEFINES"

fail=0
for src in $(find src/kernel -name '*.c'); do
    obj="build/${src#src/}"; obj="${obj%.c}.o"
    mkdir -p "$(dirname "$obj")"
    if [ "$src" -nt "$obj" ] || [ ! -f "$obj" ]; then
        echo "[CC] $src"
        gcc -c $INCLUDES $CFLAGS "$src" -o "$obj" || fail=1
    fi
done
for src in $(find src/arch -name '*.c'); do
    obj="build/x86_64/${src#src/arch/}"; obj="${obj%.c}.o"
    mkdir -p "$(dirname "$obj")"
    if [ "$src" -nt "$obj" ] || [ ! -f "$obj" ]; then
        echo "[CC] $src"
        gcc -c $INCLUDES $CFLAGS "$src" -o "$obj" || fail=1
    fi
done
for src in $(find src/arch -name '*.asm'); do
    obj="build/x86_64/${src#src/arch/}"; obj="${obj%.asm}.o"
    mkdir -p "$(dirname "$obj")"
    if [ "$src" -nt "$obj" ] || [ ! -f "$obj" ]; then
        echo "[AS] $src"
        "$NASM" -f elf64 "$src" -o "$obj" || fail=1
    fi
done
for src in $(find micropython/out/embed -name '*.c'); do
    obj="build/micropython/${src#micropython/out/embed/}"; obj="${obj%.c}.o"
    mkdir -p "$(dirname "$obj")"
    if [ "$src" -nt "$obj" ] || [ ! -f "$obj" ]; then
        echo "[CC-MP] $src"
        gcc -c $INCLUDES $CFLAGS -fno-strict-aliasing -std=gnu99 -Wno-unused-parameter -Wno-unused-function -Wno-sign-compare "$src" -o "$obj" || fail=1
    fi
done
[ $fail -ne 0 ] && { echo "COMPILAZIONE FALLITA"; exit 1; }

echo "[LINK] dist/x86_64/kernel.bin"
mkdir -p dist/x86_64
# Immagine GRUB UEFI autonoma destinata alla partizione EFI installata.
# Cerca il marker sulla partizione exFAT scelta e avvia il kernel da /boot.
EFI_CFG=/tmp/fireloom-grub-efi.cfg
cat > "$EFI_CFG" <<'EOF'
set timeout=3
set default=0
insmod part_gpt
insmod part_msdos
insmod exfat
insmod search
insmod search_fs_file
insmod multiboot2
search --no-floppy --file --set=root /boot/installed
if [ -f /boot/kernel.bin ]; then
    multiboot2 /boot/kernel.bin
    boot
fi
echo "FireLoom non trovato: verificare la partizione installata."
EOF
grub-mkimage --format=x86_64-efi \
    --output=dist/x86_64/fireloom-grubx64.efi \
    --prefix=/EFI/FIRELOOM \
    --config="$EFI_CFG" \
    all_video part_gpt part_msdos fat exfat search search_fs_file multiboot2
ld -r -b binary -o build/fireloom_grub_efi.o dist/x86_64/fireloom-grubx64.efi
ld -n -T targets/x86_64/linker.ld -o dist/x86_64/kernel-stage.bin $(find build -name '*.o' | sort)
cp dist/x86_64/kernel-stage.bin targets/x86_64/iso/boot/kernel.bin
echo "[LINK] incorporo il kernel corrente per l'installer"
ld -n -T targets/x86_64/linker.ld -m elf_x86_64 --oformat elf64-x86-64 \
    -o dist/x86_64/kernel.bin $(find build -name '*.o' | sort) \
    -b binary targets/x86_64/iso/boot/kernel.bin
cp dist/x86_64/kernel.bin targets/x86_64/iso/boot/kernel.bin
echo "[ISO] dist/x86_64/kernel.iso (ibrida BIOS+UEFI)"
if [ -n "$MTOOLS_BIN" ]; then
    # grub-mkrescue vuole la suite mtools sul PATH (mformat/mcopy/... per la FAT EFI).
    # Il binario mtools fa dispatch su argv[0]: basta linkarlo con vari nomi.
    mkdir -p /tmp/fireloom-mtools
    for t in mformat mcopy mmd mdel mdir mattrib mlabel mread mwrite mtype mcd mmove mren; do
        ln -sf "$MTOOLS_BIN" /tmp/fireloom-mtools/$t
    done
    export PATH="/tmp/fireloom-mtools:$PATH"
else
    echo "[ISO] ATTENZIONE: mtools non trovato, la parte UEFI potrebbe mancare"
fi
grub-mkrescue -o dist/x86_64/kernel.iso targets/x86_64/iso 2>&1 | tail -n 2
echo "[OK] fatto"
