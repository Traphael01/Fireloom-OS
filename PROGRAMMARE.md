# Programmare su FireLoom OS

Guida pratica per scrivere programmi singolo-file (`.py`) e compilarli
in `.fly` / `.flz` con **FlCompiler** (menu Fire). MicroPython con le
nostre librerie: niente stdlib completa, solo quello che c'è qui sotto.

## 1. I due modi di fare un programma

**A) App con bottoni e caselle (stile installer)** — modulo `tkloom`
(stile Tkinter semplificato):

```python
import tkloom as tk

def main():
    root = tk.Tk(width=480, height=320, title="Ciao", bg="#151a28")
    tk.Label(root, text="Ciao FireLoom!", fg="white",
             bg="#263550", width=300, height=30).pack(pady=10)

    def salutato():
        lab.configure(text="Hai premuto!")

    lab = tk.Label(root, text="premi...", fg="#9dd9ff",
                   bg="#151a28", width=300, height=24)
    lab.pack(pady=4)
    tk.Button(root, text="Premi", command=salutato,
              bg="#2463a5", fg="white").pack(pady=8)
    root.mainloop()

if __name__ in ("__main__", "__fireloom_app__"):
    main()
```

> Occhio al `__name__`: con doppio click il sistema esegue il file con
> `__name__ == "__fireloom_app__"`, NON `"__main__"`. Usa sempre la forma
> sopra (vale anche su CPython) altrimenti il programma non parte.

Widget disponibili: `Tk, Toplevel, Frame, Label, Button, Entry, Text,
Checkbutton, Radiobutton, Listbox, Scale, StringVar/IntVar/BooleanVar`.
Navigazione da tastiera: `Tab` + `Invio`. Layout con `.pack()`
(`pady=` per lo spazio). Colori: nomi (`"white"`) o `"#rrggbb"`.

**B) App disegnata a mano (stile FySearch)** — modulo `flwm`
(finestre fluttuanti con chrome, focus, ridimensionamento):

```python
import flwm

def main():
    win = flwm.create("Disegno", 480, 320)
    win.data["n"] = 0

    def draw(w):
        flwm.text(w, 20, 30, "Click: %d" % w.data["n"], "white")
        flwm.fill(w, 20, 60, 100, 40, "#2463a5")
        flwm.text(w, 40, 72, "OK", "white")
        flwm.bar(w, 20, 120, 200, 60, "#7fb2e5")

    def click(w, x, y, buttons):
        if 20 <= x < 120 and 60 <= y < 100:
            w.data["n"] += 1

    def key(w, k):
        if k == "\x1b":      # Esc
            flwm.close(w)

    win.on_draw = draw
    win.on_click = click     # (win, x, y, buttons) in coordinate locali
    win.on_key = key
    return win


# Avvio per doppio click (vedi nota __name__ sotto):
main()
```

Regole flwm: `on_draw` solo disegno (`text/fill/bar`), mai logica che
blocca; `on_click` click singolo (doppio click = due click entro ~450ms,
confronta tu i tempi con `disp.ticks_ms()`); coordinate sempre locali
alla finestra; `flwm.alert(titolo, msg)` per i messaggi.
**Coordinate contenuto: `x=0, y=0` e' SEMPRE dentro la finestra, sotto la
titlebar** (il framework aggiunge `TITLE_H=24` da solo; le finestre senza
chrome partono da 0). Stessa cosa per i click: `(x, y)` in `on_click`
sono gia' nel frame contenuto, quindi le costanti di disegno e click
coincidono. Il chrome (barra, bottoni, bordi) viene ridisegnato SOPRA il
contenuto: nessuna app puo' coprirlo. Altezza utile = `w.h - 24`
(per le ancore in basso usa `w.h - flwm.TITLE_H - N`). Le chiamate
`disp.*` dirette restano in coordinate schermo assolute (es. Doom e GL
usano `w.x + 2, w.y + 24`).
**Tema Breeze (stile Plasma 6)**: palette in `flwm.THEME` (fondi
`#232629`, accento `#3daee9`, testo `#eff0f1`) — usala invece dei
letterali. Helper: `rfill/rbar` (angoli tondi), `gradient` (sfumatura),
`win_bg()`. Binding C: `disp.round_rect(x,y,w,h,r,color[,alpha])`,
`disp.vgradient(x,y,w,h,c1,c2)`, `disp.vgradient_round(...,top_only)`.
Finestre con chrome = angoli arrotondati + ombra + titlebar gradiente
con sottolineatura accento sulla attiva. `win.translucent=True` salta
il fondo opaco (taskbar/menu in vetro). Regola d'oro: il chrome non
dipinge MAI corpo/bordo/ombra (stanno in `_draw_win` prima del
contenuto) o cancella le app.

## 2. Libreria `fireloom` (binding di sistema)

`import fireloom as disp`. Schermo, input, dischi, file:

| Funzione | Cosa fa |
|---|---|
| `size()` | `(larghezza, altezza)` framebuffer |
| `clear([colore])` | riempie lo schermo |
| `fill_rect(x,y,w,h,colore[,alpha])` | rettangolo pieno |
| `outline_rect(x,y,w,h,colore[,alpha])` | rettangolo vuoto |
| `line(x0,y0,x1,y1,colore)` | linea |
| `ellipse(x0,y0,x1,y1,fill,outline,largh)` | ellisse (`None` = niente) |
| `text(x,y,stringa,colore)` | testo 8x16 |
| `begin_frame() / present_frame()` | doppio buffer manuale |
| `cursor_hide() / cursor_show(x,y)` | cursore mouse |
| `poll_key()` | tasto premuto o `None` (mai bloccante) |
| `poll_mouse()` | `(x,y,pulsanti)` o `None` |
| `ticks_ms()` | millisecondi (orologio GUI) |
| `idle()` | da chiamare nei loop (pompa mouse/USB) |
| `disks()` | `[(idx, modello, settori, is_cd), ...]` |
| `disk_info(idx)` | `(tipo, etichetta, settori)` o `None` |
| `format_disk(idx, etichetta)` | formatta in exFAT (NON il sistema!) |
| `install_tree(idx, utente)` | installa l'albero di sistema |
| `install_error()` | dove si è piantato l'install (`""` = ok) |
| `reboot()` | riavvia subito |
| `log(msg)` | appende a `/install.log` (max 400 char) |
| `listdir(percorso)` | `[(nome, is_dir), ...]` o `None` (`""` = root) |
| `readfile(percorso)` | contenuto str o `None` (max 16MB, oltre usa `readfile_chunk`) |
| `filesize(percorso)` | dimensione in byte o `None` (nessun limite, per i file enormi) |
| `readfile_chunk(percorso, offset, n)` | pezzo di file str o `None` (max 1MB a chiamata, per file fino a 20GB) |
| `ram_info()` | `(bassa_tot, bassa_libera, alta_tot, alta_libera)` in byte |
| `proc_begin(nome)` | registra il programma come processo (PID), arma il watchdog |
| `proc_end()` | chiude il processo corrente |
| `proc_reg(nome)` | registra un nome (es. mouse) senza watchdog |
| `proc_list()` | `[(pid, nome, stato, motivo)]` vivi+uccisi (`run/killed`, `hang/user`) |
| `proc_kill(pid)` | termina il processo (`True`); no kernel/morti/te stesso |
| `proc_enter(pid)` | arma il watchdog sul PID (`True`); `False` se morto/ucciso |
| `proc_leave()` | disarma dopo la callback |
| `proc_exit(pid)` | chiude un PID preciso (`True`); la X lo chiama da sola |
| `cpu_info()` | `(nome, core, mhz)` (`mhz` 0 se TSC da calibrare) |
| `cpu_usage()` | `% uso CPU` dall'ultima chiamata (`None` alla prima) |
| `ticks_us()` | microsecondi da boot via TSC (timer fine per FPS) |
| `cpu_temp()` | decimi di grado (`None` se non leggibile: VM/AMD/senza DTS) |
| `disk_usage()` | `(totale, usati)` in byte del disco di sistema (`None` se smontato) |
| `gpu_info()` | `(nome, vram_byte)` (`None` se nessuna VGA; uso/temp n/d: serve driver) |
| `gl_create(w,h)` | contesto rasterizer sw3d (id o `None`; cap 640x480, max 4) |
| `gl_destroy(id)` | libera il contesto |
| `gl_clear(id,r,g,b)` | riempie di un colore |
| `gl_tri(id,x0,y0,x1,y1,x2,y2,col)` | triangolo piatto `0xRRGGBB` |
| `gl_clear_depth(id)` | pulisce il depth buffer (ogni frame 3D) |
| `gl_tri3(id,x0,y0,z0,x1,y1,z1,x2,y2,z2,col)` | triangolo 3D con z-test |
| `gl_fsr(src,dst)` | upscale EASU AMD FSR1 src->dst (dimensioni qualunque) |
| `gl_rcas(id,sharp)` | sharpen RCAS in-place (sharp decimi di stop, 0=max) |
| `gl_bilinear(src,dst)` | upscale bilineare di riferimento |
| `gl_present(id,sx,sy)` | blit nel backbuffer flwm (in `on_draw`) |
| `writefile(percorso, dati)` | scrive/sovrascrive (max 128KB), `True/False` |
| `mkdir(percorso)` | crea cartella (se esiste già = `True`) |

Colori come interi `0xRRGGBB`. Percorsi stile Linux dalla root:
`"user/raffa/desktop"`, `""` = root. Mai eccezioni da queste funzioni
che tornano `True/False/None`: controlla sempre il ritorno.

## 3. Moduli frozen (sempre importabili)

`tkloom, flwm, flyloom, fysearch, flcompiler, taskmgr, desktop, installer`
(vedi `micropython/manifest.py`). Utili nei programmi:

- `flyloom.create_fly(nome, vers, autore, sorgente)` → testo `.fly`
- `flyloom.create_flz(nome, vers, autore, file_fly, fly)` → testo `.flz`
- `flyloom.load_source(disp, path)` → `(manifest, sorgente)` da
  `.py` / `.fly` / `.flz` (il `.flz` contiene un `.fly` dentro)
- `flyloom.run_payload(sorgente, titolo, flwm, win, disp)` → esegue
  un sorgente dentro una finestra flwm già creata
- `flyloom.install_flz(disp, path)` → installa un `.flz` in `programs/`

## 4. Limiti da sapere (evitano crash strani)

- **Niente `open()`**: solo `disp.readfile/writefile/mkdir/listdir`.
- File intero max **16MB** (`readfile`); oltre si itera con
  `filesize()` + `readfile_chunk(percorso, offset, n)` da max 1MB
  (file fino a 20GB, in RAM sta solo il pezzo, 4GB sempre liberi
  quando la macchina li ha). Path max 200 char, `log()` max 400 char.
- Niente virgola mobile piena: resta sugli interi (`//`, `%`, `*` ok).
- Niente thread, niente rete, niente `import os/sys` completo
  (`sys` esiste ridotto). `try/except` ok, chiusure e generatori ok.
- La shell `py` mangia il carattere `*` (glob): per le moltiplicazioni
  nei one-liner usa loop o variabili, nei file `.py` nessun problema.
- GUI: un redraw pesante ogni tanto è normale (60 FPS max, non Hz del pannello); non fare
  `listdir` a ogni frame, ma su evento o con cache/TTL.

## 5. Provalo subito e compilalo

1. Scrivi `ciao.py` (uno degli esempi sopra) e mettilo sul disco
   (via `write` da shell, o in FySearch).
2. Provalo: doppio click in **FySearch** / sul **Desktop**, oppure
   `python ciao.py` da shell. Si apre in una sua finestra flwm.
3. Compilalo: apri **FlCompiler** dal menu Fire → doppio click sul
   tuo `.py` (seleziona) → **Crea .fly** (programma avviabile,
   doppio click = esegui) o **Crea .flz** (pacchetto: doppio click
   = installa in `programs/`, poi spunta nel menu Start).

Formati: `.fly` = sorgente + intestazione (`TYPE fly`); `.flz` =
contenitore (`TYPE flz`) con dentro il `.fly` e il nome del file
di destinazione. Entrambi sono testo, ispezionabili con `cat`.

## 6. Processi e watchdog (niente piu' crash di sistema)

Ogni app `.py`/`.fly` ha un processo proprio con PID per tutta la vita
della sua finestra (vedi `ps` da shell o il **Task manager** nel menu
Fire, che mostra anche le specifiche del PC e il tasto X per terminare).
Eccezioni: i comandi shell e **FySearch** girano nel desktop senza PID
proprio (come su Win); **FlCompiler** e **Task manager** hanno un PID
proprio come ogni altra app. Chiudere la finestra (X) chiude anche il
PID; terminare dal task manager chiude la finestra al frame dopo
(`flwm` spazza i PID morti in ogni `redraw`). Il watchdog termina
l'app che non fa yield da oltre ~3s (loop infinito Python): si chiude
solo la sua finestra, il resto vive. Chi lancia un'app e cade a meta'
non lascia mai PID armati in giro (`run_guarded`/frozen ripuliscono),
e la shell disinnesca comunque a fine riga/file: un PID dimenticato
armato avvelenerebbe ogni codice dopo ~3s (`OSError` ovunque).
Il **Task manager** si aggiorna ogni 2s: processi + CPU (nome, core, MHz
da TSC, uso %, temp solo Intel bare-metal) + RAM usata/totale + disco di
sistema + GPU (nome e VRAM da PCI; uso/temp `n/d` senza driver: onesto).
L'uso CPU e' reale perche' shell e desktop dormono in `hlt` quando
aspettano (prima giravano a vuoto sempre). La memoria e' protetta dal GC
(MemoryError resta isolato alla finestra dell'app). Limite onesto: un
loop infinito in C non e' interrompibile senza scheduler preemptive
(futuro) — i tick troppo lenti vengono comunque fermati (es. Doom).

## 7. DOOM (solo sistema installato)

L'installer crea `program/doom/` con `doom.py` + `doom1.wad`
(il WAD lo copia dal disco live se c'è). Nel menu Fire compare la
voce `doom`. Comandi: frecce = muovi, `CTRL` = fuoco, `SPAZIO` =
usa/apri, `SHIFT` = corsa, `ALT` = strafe, `ESC` = menu.

Per mettere il WAD: copia `doom1.wad` in `doom/` e dai `make wad`
(lo inietta in `disk.img`), poi `install` dal sistema live.
Nuove primitive utili: `disp.filesize()`, `disp.readfile_chunk()`,
`disp.doom_start/tick/stop/running()`, `disp.ram_info()`.

## 8. Stabilità (audit + hardening + batteria lab, 2026-10-15)

Dalle 7 aree di ChatGPT, fatto / verificato / rimandato onestamente:

1. **Allocatore**: `calloc` con guardia overflow `num*size`, `merge_from`
   che si ferma su magic corrotto (fail contenuto), `I_AtExit` Doom con
   check NULL, `doom_flwm_start` che fallisce pulito se il framebuffer non
   esiste. Heap: kernel first-fit (sotto 4GB, DMA-safe), GC Python 4MB
   separata, `bigheap` sopra 4GB inutilizzato (zero caller).
2. **Isolamento app**: niente MMU (scelta: costo enorme, senso zero qui).
   Contenimento cooperativo verificato in lab: app che hanga -> killata
   (OSError 125), finestra con errore, desktop e shell vivi.
3. **Interrupt/timer**: un solo ISR attivo (PIT 300Hz, solo tick); tastiera/
   mouse/USB sono polling, niente race ISR. Watchdog 900 tick (~3s) via
   hook VM. Limite noto: loop infinito NELLA SHELL inchioda (watchdog
   copre solo i processi armati; niente Ctrl-C) -> recovery = reboot.
4. **Filesystem**: `delete` libera l'INTERA catena (prima solo il primo
   cluster: ogni delete perdeva il resto); cleanup catene parziali su
   scrittura fallita; `resolve_path` con bound (era stack overflow con
   basename >63); `rename` con hash/checksum ricalcolati; `fclose/fflush`
   onesti (prima sempre 0 anche a disco pieno). Verificato: delete 4MB
   Wad = 129/129 cluster restituiti, conti al byte. Nota: in live il boot
   ripristina `doom1.wad` dal blob se manca (`disk_ensure_live_doom`).
5. **Rientranza**: code input single-thread + drop-oldest, framebuffer con
   protocollo begin/present. Nessun lock necessario (no ISR su strutture).
6. **Limiti risorse**: niente quote (scelta). Ma OOM Python = MemoryError
   pulito (verificato), disco pieno = False/EOF (verificato il False).
7. **Batteria lab** (QEMU, tutto PASS): eccezione, hang app, OOM,
   WAD corrotto (rifiutato prima del motore), delete multi-cluster,
   quit sporco -> reboot con file intatto e conti disco esatti.

## 9. Roadmap grafica (segnata, NON ancora iniziata)

1. **Rasterizer 3D software nostro** (CPU): triangoli, texture, shaderini.
   v0 dentro (`sw3d`: `gl_create/clear/tri/present`, triangolo piatto).
   3D dentro: depth buffer + `gl_tri3` + demo **Cubo 3D** nel menu Fire
   (rotazione/proiezione fixed-point, niente float).
2. **FSR 1** come upscaler post-processo nel rasterizer (FSR 2/DLSS no:
   vogliono motion vector / Tensor core).
   DENTRO: EASU+RCAS veri (port dal sorgente AMD MIT) + app **GraphyPy**
   nel menu (profili grafici per processo: lista finestre con FPS live,
   FSR on/off sulle app 3D, overlay FPS on/off, limite 30/60/OFF sulle
   app con tick; esclude se stessa dalla lista). Le demo FSR standalone
   (FSR Demo, FSR FPS) sono state rimosse dal menu: FSR si prova dal
   vivo sul Cubo 3D via GraphyPy. Dettagli: `disp.doom_present()`
   (ri-blit senza avanzare il gioco), `w.overlay`/`w.fps`/`w.fps_limit`/
   `w.on_throttled` in flwm (Doom: overlay di default; Cubo 3D: FSR via
   GraphyPy + ri-presentazione nei frame limitati). Il chrome del WM
   viene ridisegnato SOPRA il contenuto: nessuna app puo' coprirlo.
3. **Video multi-driver** (da iniziare): mantenere il framebuffer del
   firmware come fallback per qualunque GPU che GRUB/UEFI riesca ad avviare;
   aggiungere driver nativi separati dietro un'interfaccia comune. Non esiste
   un driver che possa modesettare in modo sicuro tutte le GPU: registri,
   firmware e sequenze di avvio sono specifici per famiglia e generazione.
4. **Modesetting e presentazione sincronizzata**: driver deve leggere EDID/
   modalità del pannello, esporre risoluzione + Hz effettivamente supportati,
   configurare il display engine e fare page-flip a vblank. Il backbuffer
   software attuale viene copiato sul buffer in scansione e quindi puo' fare
   tearing; alzare gli FPS senza page-flip/vblank non lo risolve.
5. **Primo bersaglio di sviluppo**: Intel Alder Lake-P `8086:4626`, GPU a cui
   il PC di sviluppo collega il pannello eDP. La NVIDIA RTX 4060 Mobile
   `10de:28a0` resta indipendente e non deve essere richiesta per il boot.
   Driver Intel non riconosciuto o inizializzazione fallita = ritorno al
   framebuffer firmware, mai schermata nera intenzionale.
6. **Altri vendor**: driver AMD e NVIDIA sono lavori separati, da aggiungere
   per famiglia e poi verificare su hardware reale. Senza driver nativo la
   modalita' firmware resta disponibile, ma refresh modesetting e accelerazione
   GPU non sono promessi. Evitare di dichiarare supporto universale sulla base
   del solo fallback.
7. **Accel 3D**: capability separata dal modesetting 2D; nessun vendor deve
   essere requisito per usare il desktop.
Nota: la famiglia Acer AN515-58 ha SKU diversi; identificatori GPU e pannello
vanno rilevati dal sistema, non dedotti dal solo nome commerciale. Il PC di
sviluppo osservato ha pannello eDP collegato a Intel e NVIDIA discreta.
