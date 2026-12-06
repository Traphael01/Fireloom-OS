# FireLoom OS

FireLoom è un sistema operativo sperimentale x86-64 scritto in C e Assembly. Include un kernel bare metal, una shell, un desktop a finestre, MicroPython integrato e un installer UEFI. Il progetto è in sviluppo: non è una distribuzione Linux né implementa POSIX in modo completo.

## Funzionalità

- **Avvio:** ISO ibrida BIOS/UEFI basata su GRUB e Multiboot2; boot UEFI da ESP FAT32 dopo l’installazione.
- **Kernel:** gestione della memoria, IDT/TSS, PIC, timer, scheduler cooperativo, syscall e un piccolo strato libc.
- **Video e interfaccia:** framebuffer firmware, desktop flwm in MicroPython, finestre ridimensionabili, taskbar e ridisegno periodico. TkLoom offre widget e disegno con trasparenza, con un’API ispirata a Tkinter.
- **Input:** tastiera e mouse PS/2; controller USB xHCI con dispositivi HID tastiera e mouse.
- **Dischi:** ATA/IDE, SATA/AHCI e NVMe condividono le API di accesso ai settori. Il kernel legge tabelle MBR e GPT.
- **File system:** exFAT per i dati del sistema; FAT32 per la partizione EFI. NTFS ed ext4 vengono riconosciuti in alcune schermate, ma non sono file system montabili o scrivibili da FireLoom.
- **Applicazioni:** shell, FySearch, FlCompiler, Task Manager, BurnDisk, Installer, Impostazioni, Cubo 3D e GraphyPy. Il desktop può avviare script `.py` e `.fly`; i pacchetti `.flz` sono gestiti da FlyLoom.
- **MicroPython:** versione 1.22.0 incorporata nel kernel, con script FireLoom congelati durante la compilazione.
- **DOOM:** DoomGeneric integrato, con il WAD presente in `doom/doom1.wad` incorporato nella build.

## Struttura del progetto

| Percorso | Contenuto |
| --- | --- |
| `src/arch/x86_64/` | Avvio Assembly e codice specifico x86-64 |
| `src/kernel/` | Kernel, driver, memoria, storage, framebuffer e API MicroPython |
| `src/include/` | Header del kernel e della libc ridotta |
| `micropython/` | Applicazioni e librerie Python specifiche di FireLoom, inclusi desktop, flwm e TkLoom |
| `micropython_src/` | Sorgenti upstream di MicroPython usati dalla build embedded |
| `doom/` | DoomGeneric e IWAD |
| `targets/x86_64/` | Configurazioni GRUB, linker e file dell’ISO |
| `buildenv/` | Immagine Docker con toolchain e strumenti di compilazione |
| `Makefile` | Build, avvio QEMU e manutenzione degli artefatti |
| `RUN.md` | Istruzioni rapide esistenti per build e avvio |

Gli output in `build/`, `dist/`, `micropython/out/` e `micropython/build-embed/` sono generati. `make clean` rimuove `build/` e `dist/`; `make clean-all` rimuove anche gli output MicroPython e li rigenera alla build successiva.

## Compilazione

Il target usato per il progetto è:

```sh
make build-x86_64
```

La build compila gli script congelati di MicroPython, i componenti C/Assembly, genera il loader GRUB UEFI e crea `dist/x86_64/kernel.iso`.

Per compilare in Docker dalla cartella principale:

```sh
docker build -t fireloom-buildenv buildenv
docker run --rm -it -v "$PWD":/root/env fireloom-buildenv
make build-x86_64
```

La toolchain richiede Python 3, Make, NASM, il cross-compiler `x86_64-elf-gcc` e `x86_64-elf-ld`, GRUB con moduli BIOS/UEFI, `xorriso` e `mtools`. Il Dockerfile del progetto installa i pacchetti necessari. Chiudi QEMU prima di rigenerare l’ISO.

## Avvio in QEMU

Per avviare la ISO senza collegare dischi:

```sh
qemu-system-x86_64 -boot d -cdrom dist/x86_64/kernel.iso
```

Per provare storage o installer, collega un’immagine virtuale temporanea. Le istruzioni e le varianti con USB sono in [RUN.md](RUN.md). Gli esempi che collegano `disk.img` o `data.img` consentono al sistema guest di scriverci: usa copie di prova quando vuoi preservare quegli artefatti.

## Shell e desktop

La shell mostra `help` per l’elenco aggiornato dei comandi. Tra quelli disponibili: `disk`, `usbdevices`, `ls`, `cat`, `cd`, `python`, `py`, `Fire`, `reboot` e `shutdown`. `python` apre il REPL MicroPython; `py <codice>` esegue una riga di Python; `python <file.py>` esegue uno script dal file system montato.

Su un sistema installato il desktop si avvia automaticamente. Nel sistema live si può entrare nel desktop con `Fire`; il menu Sistema contiene Installer e BurnDisk. Le API di TkLoom sono compatibili solo con una parte di Tkinter e sono progettate per il framebuffer e l’input del kernel.

## Installer e scritture su disco

L’installer supporta due percorsi distinti:

1. **Partizione esistente:** formatta in exFAT e installa i file sulla partizione scelta. Per l’avvio UEFI copia anche `EFI/FIRELOOM/GRUBX64.EFI` nella partizione EFI FAT32 dello stesso disco e registra una voce nel firmware. La partizione EFI non viene riformattata.
2. **Disco vuoto:** il percorso “disco intero” è proposto solo se la tabella e il settore iniziale risultano vuoti; crea il layout del disco e formatta il volume.

Le prove in QEMU con immagini temporanee IDE, AHCI e NVMe hanno completato un’installazione GPT sulla partizione selezionata: la partizione dati non scelta è rimasta invariata; l’ESP ha ricevuto il loader previsto. La partizione EFI è quindi una seconda area modificata nel percorso UEFI. Queste prove verificano i controller emulati, non ogni firmware o configurazione hardware reale.

## Stato e limiti

FireLoom è un progetto personale sperimentale. Le funzionalità hanno copertura hardware limitata e alcune interfacce sono ancora in evoluzione. Non sono inclusi un sistema POSIX completo, supporto generale a rete/Wi-Fi o driver per qualunque dispositivo USB. Il riconoscimento di un file system non significa che FireLoom possa montarlo. Non esiste una suite automatizzata che copra ogni applicazione e ogni periferica: la verifica attuale combina compilazione, avvio QEMU e prove mirate sui percorsi principali.

Le sorgenti di MicroPython e le componenti di terze parti mantengono i rispettivi file di licenza, ad esempio `micropython_src/LICENSE`; consultali prima di ridistribuire il progetto o i binari.

il sistema si avvia, funziona e si installa perfettamente su acer nitro 5 an515 58 (i9 12900h , 16gb ram) il supporto gpu è attualmente in sviluppo

##ATENZIONE
mouse potrebbe non funzionare in qemu, è consigliatissimo l'uso di virtualbox in modalita "sconosciuto 64bit"
