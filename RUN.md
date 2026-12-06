# Compilare e avviare FireLoom

## Compilazione

Dalla cartella principale del progetto:

```sh
make build-x86_64
```

La ISO generata è `dist/x86_64/kernel.iso`.

Per compilare nell’ambiente Docker del progetto:

```sh
docker build -t fireloom-buildenv buildenv
docker run --rm -it -v "$PWD":/root/env fireloom-buildenv
```

Poi, nella shell del container:

```sh
make build-x86_64
```

## Avvio in QEMU senza dischi

Questo avvia il sistema live senza collegare immagini disco:

```sh
qemu-system-x86_64 -boot d -cdrom dist/x86_64/kernel.iso
```

## Avvio con tastiera e mouse USB emulati

Per provare xHCI/HID senza i dispositivi PS/2 emulati da QEMU:

```sh
qemu-system-x86_64 -machine pc,i8042=off -boot d \
  -cdrom dist/x86_64/kernel.iso \
  -drive file=disk.img,format=raw \
  -device qemu-xhci,id=xhci \
  -device usb-kbd,bus=xhci.0 \
  -device usb-mouse,bus=xhci.0
```

Per collegare anche una seconda immagine dati:

```sh
qemu-system-x86_64 -machine pc,i8042=off -boot d \
  -cdrom dist/x86_64/kernel.iso \
  -drive file=disk.img,format=raw \
  -drive file=data.img,format=raw \
  -device qemu-xhci,id=xhci \
  -device usb-kbd,bus=xhci.0 \
  -device usb-mouse,bus=xhci.0
```

Le immagini collegate sono accessibili in scrittura dal sistema guest. Per testare installer, formattazione o scritture, usa copie temporanee delle immagini e controlla i nomi dei file prima di avviare QEMU. Chiudi QEMU prima di ricompilare la ISO.
