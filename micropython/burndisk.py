"""BurnDisk: gestione delle partizioni e formattazione exFAT."""
import tkloom as tk
import fireloom as disp


def _size(sectors):
    return int(sectors) // 2048


def _message(title, message):
    root = tk.Tk(width=620, height=220, title=title, bg="#151a28")
    tk.Label(root, text=message[:100], fg="white", bg="#263550",
             width=560, height=48).pack(pady=18)
    tk.Button(root, text="OK", command=root.quit,
              bg="#2463a5", fg="white").pack(pady=8)
    root.mainloop()


def _pick_disk():
    try:
        drives = []
        for d in disp.disks():
            if d[3]:
                continue
            try:
                if disp.disk_is_system(d[0]):
                    continue
            except Exception:
                continue
            drives.append(d)
    except Exception:
        drives = []
    root = tk.Tk(width=700, height=460, title="BurnDisk - scegli disco",
                 bg="#151a28")
    tk.Label(root, text="BurnDisk — scegli un disco", fg="white",
             bg="#263550", width=540, height=30).pack(pady=10)
    result = [None]
    for d in drives[:8]:
        idx, model, sectors = d[0], d[1], d[2]
        def choose(i=idx):
            result[0] = i
            root.quit()
        tk.Button(root, text="hd%d  %s  (%d MB)" %
                  (idx, model, _size(sectors)), command=choose,
                  bg="#2463a5", fg="white").pack(pady=4)
    if not drives:
        tk.Label(root, text="Nessun disco ATA rilevato.", fg="#ffb0b0",
                 bg="#151a28", width=500, height=24).pack(pady=8)
    tk.Button(root, text="Esci", command=root.quit,
              bg="#7a2e2e", fg="white").pack(pady=10)
    root.mainloop()
    return result[0]


def _pick_partition(drive):
    try:
        parts = disp.partitions(drive)
    except Exception:
        parts = []
    root = tk.Tk(width=760, height=520, title="BurnDisk - partizioni",
                 bg="#151a28")
    tk.Label(root, text="hd%d — partizioni" % drive, fg="white",
             bg="#263550", width=600, height=30).pack(pady=8)
    result = [None]
    for p in parts[:12]:
        number, start, count, mbr_type, fs, gpt, logical = p
        driver = ("exFAT: lettura e scrittura" if fs == "exFAT" else
                  "riconosciuto; driver di lettura non disponibile"
                  if fs in ("FAT32", "NTFS", "ext4") else
                  "filesystem sconosciuto")
        text = "p%d  %d MB  %s  %s" % (
            number, _size(count), fs,
            "GPT" if gpt else "MBR logica" if logical else "MBR")
        def choose(n=number):
            result[0] = ("partition", n)
            root.quit()
        tk.Button(root, text=text, command=choose, bg="#2463a5",
                  fg="white").pack(pady=3)
        tk.Label(root, text=driver, fg="#9dd9ff", bg="#151a28",
                 width=600, height=18).pack(pady=0)
    if not parts:
        tk.Label(root, text="Tabella partizioni MBR/GPT non trovata.",
                 fg="#ffb0b0", bg="#151a28", width=600,
                 height=24).pack(pady=8)
    result_create = [False]
    def create():
        result_create[0] = True
        root.quit()
    tk.Button(root, text="Crea partizione primaria MBR",
              command=create, bg="#39734a", fg="white").pack(pady=8)
    tk.Button(root, text="Indietro", command=root.quit,
              bg="#7a2e2e", fg="white").pack(pady=4)
    root.mainloop()
    if result[0]:
        return result[0]
    if result_create[0]:
        return ("create", 0)
    return None


def _action(part):
    number, start, count, mbr_type, fs, gpt, logical = part
    root = tk.Tk(width=680, height=340, title="BurnDisk - p%d" % number,
                 bg="#151a28")
    tk.Label(root, text="Partizione %d — %d MB — %s" %
             (number, _size(count), fs), fg="white", bg="#263550",
             width=560, height=30).pack(pady=10)
    result = [None]
    def set_action(value):
        result[0] = value
        root.quit()
    tk.Button(root, text="Formatta in exFAT",
              command=lambda: set_action("format"), bg="#2463a5",
              fg="white").pack(pady=6)
    if not gpt and not logical:
        tk.Button(root, text="Elimina voce partizione MBR",
                  command=lambda: set_action("delete"), bg="#a52a24",
                  fg="white").pack(pady=6)
    else:
        tk.Label(root, text="Modifica GPT non ancora supportata.",
                 fg="#ffcc80", bg="#151a28", width=520,
                 height=22).pack(pady=4)
    tk.Button(root, text="Indietro", command=root.quit,
              bg="#7a2e2e", fg="white").pack(pady=8)
    root.mainloop()
    return result[0]


def _confirm(title, message, word):
    root = tk.Tk(width=680, height=300, title=title, bg="#151a28")
    tk.Label(root, text=message, fg="#ffb0b0", bg="#263550",
             width=620, height=40).pack(pady=10)
    tk.Label(root, text="Per confermare scrivi: " + word,
             fg="white", bg="#151a28", width=520,
             height=24).pack(pady=5)
    entry = tk.Entry(root, width=280, bg="#ffffffaa", fg="#111111")
    entry.pack(pady=6)
    result = [False]
    def accept():
        if entry.get().strip() == word:
            result[0] = True
            root.quit()
    tk.Button(root, text="Conferma", command=accept, bg="#a52a24",
              fg="white").pack(pady=6)
    tk.Button(root, text="Annulla", command=root.quit,
              bg="#7a2e2e", fg="white").pack(pady=2)
    root.mainloop()
    return result[0]


def _create_partition(drive):
    root = tk.Tk(width=620, height=300, title="BurnDisk - nuova partizione",
                 bg="#151a28")
    tk.Label(root, text="Dimensione in MiB (esempio: 4096 per 4 GB)",
             fg="white", bg="#263550", width=560,
             height=30).pack(pady=10)
    entry = tk.Entry(root, width=220, bg="#ffffffaa", fg="#111111")
    entry.pack(pady=6)
    entry.insert(0, "4096")
    value = [None]
    def next_page():
        try:
            n = int(entry.get().strip())
            if n > 0:
                value[0] = n
                root.quit()
        except Exception:
            pass
    tk.Button(root, text="Avanti", command=next_page,
              bg="#2463a5", fg="white").pack(pady=6)
    tk.Button(root, text="Annulla", command=root.quit,
              bg="#7a2e2e", fg="white").pack(pady=3)
    root.mainloop()
    if value[0] is None:
        return
    if _confirm("Crea partizione", "Verrà modificata la tabella MBR del disco.",
                "CREA"):
        ok = disp.create_partition(drive, value[0])
        _message("BurnDisk", "Partizione creata." if ok else
                 "Creazione non riuscita: spazio, MBR o disco non supportato.")


def main():
    while True:
        drive = _pick_disk()
        if drive is None:
            return
        while True:
            choice = _pick_partition(drive)
            if choice is None:
                break
            if choice[0] == "create":
                _create_partition(drive)
                continue
            number = choice[1]
            parts = disp.partitions(drive)
            selected = None
            for p in parts:
                if p[0] == number:
                    selected = p
                    break
            if selected is None:
                continue
            action = _action(selected)
            if action == "format":
                if _confirm("Formatta partizione",
                            "Tutti i file della partizione saranno cancellati.",
                            "FORMATTA"):
                    ok = disp.format_partition(drive, number, "FIRELOOM")
                    _message("BurnDisk", "exFAT pronto." if ok else
                             "Formattazione exFAT non riuscita.")
            elif action == "delete":
                if _confirm("Elimina partizione",
                            "La voce MBR verrà rimossa; i dati non saranno più accessibili.",
                            "ELIMINA"):
                    ok = disp.delete_partition(drive, number)
                    _message("BurnDisk", "Voce rimossa." if ok else
                             "Eliminazione rifiutata o non riuscita.")


if __name__ == "__main__":
    main()
