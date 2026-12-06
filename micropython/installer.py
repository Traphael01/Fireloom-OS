"""FireLoom installer: installa sulla partizione scelta e registra GRUB UEFI."""
import tkloom as tk
import fireloom as disp
import sys


def log(msg):
    try:
        disp.log(msg)
    except Exception:
        pass


def mb(sectors):
    return sectors * 512 // (1024 * 1024)


def partitions_for_install():
    out = []
    try:
        ds = disp.disks()
    except Exception:
        return out
    for d in ds:
        idx, model, sectors, is_cd = d[0], d[1], d[2], d[3]
        if is_cd:
            continue
        try:
            parts = disp.partitions(idx)
        except Exception:
            parts = []
        for p in parts:
            number, start, count, mbr_type, fs, gpt, logical = p
            out.append((idx, model, number, count, fs, gpt))
    return out


def page_warn():
    log("PAGE warn")
    root = tk.Tk(width=560, height=360, title="FireLoom installer",
                 bg="#151a28")
    tk.Label(root, text="FireLoom installer", fg="white",
             bg="#263550", width=400, height=30).pack(pady=10)
    tk.Label(root, text="Verranno cancellati i dati della partizione scelta.",
             fg="#ffb0b0", bg="#151a28", width=500,
             height=24).pack(pady=4)
    tk.Label(root, text="Le altre partizioni non verranno formattate.",
             fg="#ffb0b0", bg="#151a28", width=500,
             height=24).pack(pady=2)
    tk.Label(root, text="Per l'avvio UEFI serve una partizione EFI FAT32 sullo stesso disco.",
             fg="#ffcc80", bg="#151a28", width=540,
             height=24).pack(pady=2)
    go = {"next": None}

    def start():
        go["next"] = "disks"
        root.quit()

    def cancel():
        go["next"] = None
        root.quit()

    tk.Button(root, text="Avvia installer", command=start,
              bg="#2463a5", fg="white").pack(pady=10)
    tk.Button(root, text="Annulla", command=cancel,
              bg="#7a2e2e", fg="white").pack(pady=2)
    root.mainloop()
    return go["next"]


def page_disks():
    log("PAGE disks")
    ds = partitions_for_install()
    try:
        drives = [d for d in disp.disks() if not d[3]]
    except Exception:
        drives = []
    root = tk.Tk(width=640, height=440, title="Scegli il disco",
                 bg="#151a28")
    tk.Label(root, text="Dischi e partizioni rilevati (scegli la destinazione):",
             fg="white", bg="#263550", width=480,
             height=30).pack(pady=10)
    pick = {"target": None}
    shown = 0
    visible = set()
    for (idx, model, number, sectors, fs, gpt) in ds:
        try:
            protected = disp.disk_is_system_partition(idx, number)
        except Exception:
            protected = True
        if protected:
            continue
        def choose(i=idx, n=number):
            pick["target"] = (i, n)
            root.quit()

        descr = "hd%d p%d: %d MB [%s, %s]" % (
            idx, number, mb(sectors), fs, "GPT" if gpt else "MBR")
        tk.Button(root, text=descr, command=choose,
                  bg="#2463a5", fg="white").pack(pady=4)
        shown += 1
        visible.add(idx)
    # Un disco nuovo/non partizionato non compare in disp.partitions().
    # Lo offriamo come destinazione intero-disco (partizione sentinel 0);
    # disk_format crea il layout MBR avviabile ed exFAT.
    for d in drives:
        idx, model, sectors = d[0], d[1], d[2]
        if idx in visible:
            continue
        try:
            if disp.disk_is_system(idx):
                continue
            # Only offer whole-disk formatting when the kernel confirms that
            # LBA 0 is entirely blank. An unreadable/unknown partition table
            # must not be presented as an unpartitioned disk.
            info = disp.disk_info(idx)
            if not info or info[0] != "empty":
                continue
        except Exception:
            continue
        def choose_disk(i=idx):
            pick["target"] = (i, 0)
            root.quit()
        descr = "hd%d: disco intero, %d MB (non partizionato)" % (
            idx, mb(sectors))
        tk.Button(root, text=descr, command=choose_disk,
                  bg="#a52a24", fg="white").pack(pady=4)
        shown += 1
    if not shown:
        tk.Label(root, text="Nessuna partizione installabile rilevata.",
                 fg="#ffb0b0", bg="#151a28",
                 width=400, height=24).pack(pady=6)

    def back():
        pick["target"] = None
        root.quit()

    tk.Button(root, text="Indietro", command=back,
              bg="#7a2e2e", fg="white").pack(pady=8)
    root.mainloop()
    return pick["target"]


def page_user(target):
    idx, part = int(target[0]), int(target[1])
    log("PAGE user hd=%d part=%d" % (idx, part))
    root = tk.Tk(width=560, height=400, title="Utente ed etichetta",
                 bg="#151a28")
    if part <= 0:
        target_name = "hd%d intero: nome ed etichetta" % idx
    else:
        target_name = "hd%d partizione %d: nome ed etichetta" % (idx, part)
    tk.Label(root, text=target_name,
             fg="white", bg="#263550", width=440,
             height=30).pack(pady=10)
    tk.Label(root, text="Utente (a-z, 0-9, max 15):", fg="#9dd9ff",
             bg="#151a28", width=300, height=24).pack(pady=2)
    eu = tk.Entry(root, width=280, bg="#ffffffaa", fg="#111111")
    eu.pack(pady=4)
    eu.insert(0, "raffa")
    tk.Label(root, text="Etichetta disco:", fg="#9dd9ff",
             bg="#151a28", width=300, height=24).pack(pady=2)
    el = tk.Entry(root, width=280, bg="#ffffffaa", fg="#111111")
    el.pack(pady=4)
    el.insert(0, "FIRELOOM")
    msg = tk.Label(root, text="", fg="#ffb0b0", bg="#151a28",
                   width=440, height=24)
    msg.pack(pady=2)
    res = {"user": None, "label": None}

    def ok():
        log("user avanti premuto")
        u = eu.get().strip().lower()
        lb = el.get().strip().upper()
        good = len(u) > 0 and len(u) <= 15
        for ch in u:
            if ch not in "abcdefghijklmnopqrstuvwxyz0123456789_-":
                good = False
        if not good:
            msg.configure(text="Utente non valido.")
            return
        if not lb:
            msg.configure(text="Etichetta vuota.")
            return
        log("user ok u=" + u + " lb=" + lb[:11])
        log("dbg ok: assign res")
        res["user"] = u
        res["label"] = lb[:11]
        log("dbg ok: res=" + str(res))
        log("dbg ok: quit")
        root.quit()
        log("dbg ok: quit done")

    def back():
        root.quit()

    tk.Button(root, text="Avanti", command=ok,
              bg="#2463a5", fg="white").pack(pady=6)
    tk.Button(root, text="Indietro", command=back,
              bg="#7a2e2e", fg="white").pack(pady=2)
    root.mainloop()
    if res["user"]:
        return idx, part, res["user"], res["label"]
    return None


def page_confirm(idx, part, user, label):
    log("dbg confirm: enter")
    log("dbg confirm: raw hd=" + str(idx) + " part=" + str(part) + " user=" + str(user))
    idx = int(idx)
    log("dbg confirm: int ok idx=" + str(idx))
    s = "PAGE confirm idx=" + str(idx) + " user=" + str(user)
    log("dbg confirm: fmt ok")
    log(s)
    log("dbg confirm: logged, build tk")
    root = tk.Tk(width=600, height=400, title="Conferma cancellazione",
                 bg="#151a28")
    log("confirm tk ok")
    tk.Label(root, text="ULTIMO AVVISO", fg="#ff6060",
             bg="#263550", width=400, height=30).pack(pady=10)
    log("confirm l1 ok")
    if part <= 0:
        target_text = "TUTTO il disco hd%d verrà formattato in exFAT." % idx
    else:
        target_text = "hd%d partizione %d verrà formattata in exFAT (%s)." % (idx, part, label)
    tk.Label(root,
             text=target_text,
             fg="white", bg="#151a28", width=520, height=24).pack(pady=2)
    log("confirm l2 ok")
    warning = ("Tutti i dati e la tabella partizioni del disco andranno persi."
               if part <= 0 else
               "Tutti i dati di questa partizione andranno persi.")
    tk.Label(root, text=warning,
             fg="#ffb0b0", bg="#151a28", width=520, height=24).pack(pady=2)
    log("confirm l3 ok")
    boot = {"first": False}
    if part > 0:
        tk.Label(root, text="Avvio UEFI:", fg="#9dd9ff", bg="#151a28",
                 width=240, height=22).pack(pady=2)
        boot_first_btn = tk.Button(root,
            text="Sì: FireLoom come prima scelta",
            command=lambda: select_boot(True), bg="#263550", fg="white")
        boot_first_btn.pack(pady=2)
        boot_keep_btn = tk.Button(root,
            text="No: aggiungilo senza cambiare la priorità",
            command=lambda: select_boot(False), bg="#2463a5", fg="white")
        boot_keep_btn.pack(pady=2)

        def select_boot(first):
            boot["first"] = first
            boot_first_btn.configure(bg="#39734a" if first else "#263550")
            boot_keep_btn.configure(bg="#263550" if first else "#2463a5")

        select_boot(False)
    tk.Label(root, text='Scrivi FORMATTA e premi il bottone:',
             fg="#9dd9ff", bg="#151a28", width=520, height=24).pack(pady=4)
    log("confirm l4 ok")
    e = tk.Entry(root, width=280, bg="#ffffffaa", fg="#111111")
    e.pack(pady=4)
    log("confirm entry ok")
    msg = tk.Label(root, text="", fg="#ffb0b0", bg="#151a28",
                   width=440, height=24)
    msg.pack(pady=2)
    log("confirm msg ok")
    go = {"ok": False}

    def doit():
        log("confirm FORMATTA premuto")
        if e.get().strip() == "FORMATTA":
            if part > 0:
                try:
                    boot_ok = disp.efi_boot_available(idx, part)
                except Exception:
                    boot_ok = False
                if not boot_ok:
                    msg.configure(text="Manca una ESP FAT32 o l'avvio UEFI non è disponibile.")
                    return
            go["ok"] = True
            go["first"] = boot["first"]
            root.quit()
        else:
            msg.configure(text="Scrivi esattamente FORMATTA.")

    def back():
        root.quit()

    tk.Button(root, text="Formatta e installa", command=doit,
              bg="#a52a24", fg="white").pack(pady=6)
    tk.Button(root, text="Indietro", command=back,
              bg="#7a2e2e", fg="white").pack(pady=2)
    root.mainloop()
    if go["ok"]:
        return idx, part, user, label, go["first"]
    return None


def page_progress(idx, part, user, label, make_first):
    idx = int(idx)
    log("PAGE progress hd=%d part=%d" % (idx, part))
    root = tk.Tk(width=560, height=320, title="Installazione",
                 bg="#151a28")
    target_name = ("hd%d intero" % idx if part <= 0 else
                   "hd%d p%d" % (idx, part))
    st = tk.Label(root, text="Formattazione %s in corso..." % target_name,
                  fg="#9dd9ff", bg="#151a28", width=480,
                  height=30)
    st.pack(pady=20)
    res = {"ok": False, "err": ""}

    def run():
        log("progress run: format start")
        try:
            if part <= 0:
                ok = disp.format_disk(idx, label)
            else:
                ok = disp.format_partition(idx, part, label)
        except Exception as ex:
            ok = False
            res["err"] = str(ex)
        if not ok:
            if not res["err"]:
                res["err"] = "formattazione rifiutata/fallita"
            st.configure(text="ERRORE: " + res["err"])
            return
        st.configure(text="Copia file di sistema...")
        root.update()
        try:
            if part <= 0:
                ok2 = disp.install_tree(idx, user)
            else:
                ok2 = disp.install_tree_partition(idx, part, user)
        except Exception as ex:
            ok2 = False
            res["err"] = str(ex)
        if not ok2:
            if not res["err"]:
                res["err"] = "copia fallita"
            st.configure(text="ERRORE: " + res["err"])
            return
        # Per l'installazione in una partizione specifica, deposita il loader
        # UEFI nella vera EFI System Partition FAT32 dello stesso disco.
        # Non sostituire il loader standard del firmware/di Windows.
        if part > 0:
            try:
                efi_ok = disp.install_efi_bootloader(idx, part, make_first)
            except Exception as ex:
                efi_ok = False
                res["err"] = str(ex)
            if not efi_ok:
                if not res["err"]:
                    res["err"] = "ESP FAT32 o registrazione GRUB UEFI fallita"
                st.configure(text="ERRORE: " + res["err"][:45])
                return
        log("progress: copy ok")
        res["ok"] = True
        root.quit()

    def abort():
        root.quit()

    tk.Button(root, text="Annulla", command=abort,
              bg="#7a2e2e", fg="white").pack(pady=8)
    root.after(400, run)
    root.mainloop()
    if res["ok"]:
        return idx, part, user, label
    if not res["err"]:
        return None
    # pagina errore semplice (con fase: dice DOVE si e' piantato)
    try:
        step = disp.install_error()
    except Exception:
        step = ""
    if not step:
        step = "?"
    er = tk.Tk(width=520, height=280, title="Errore",
               bg="#151a28")
    tk.Label(er, text="Installazione fallita:", fg="#ff6060",
             bg="#263550", width=400, height=30).pack(pady=10)
    tk.Label(er, text=res["err"][:60], fg="white",
             bg="#151a28", width=480, height=24).pack(pady=4)
    tk.Label(er, text="fase: " + str(step)[:60], fg="#9dd9ff",
             bg="#151a28", width=480, height=24).pack(pady=4)

    def close():
        er.quit()

    tk.Button(er, text="Chiudi", command=close,
               bg="#7a2e2e", fg="white").pack(pady=8)
    er.mainloop()
    return None


def page_done(idx, part, user, label):
    log("PAGE done")
    root = tk.Tk(width=600, height=340, title="Installato",
                 bg="#151a28")
    tk.Label(root, text="Installazione completata!", fg="#80ff80",
             bg="#263550", width=440, height=30).pack(pady=10)
    tk.Label(root, text="hd%d p%d [%s], utente %s" % (idx, part, label, user),
             fg="white", bg="#151a28", width=520,
             height=24).pack(pady=4)
    done_text = ("GRUB UEFI registrato nel firmware."
                 if part > 0 else
                 "Sistema installato; avvio UEFI su partizione non configurato.")
    tk.Label(root, text=done_text,
             fg="#9dd9ff", bg="#151a28", width=520,
             height=24).pack(pady=4)

    def reboot():
        try:
            disp.reboot()
        except Exception:
            pass
        root.quit()

    def close():
        root.quit()

    tk.Button(root, text="Riavvia ora", command=reboot,
              bg="#2463a5", fg="white").pack(pady=8)
    tk.Button(root, text="Chiudi", command=close,
              bg="#7a2e2e", fg="white").pack(pady=2)
    root.mainloop()


def page_error(text):
    er = tk.Tk(width=520, height=240, title="Errore",
               bg="#151a28")
    tk.Label(er, text="Errore installer:", fg="#ff6060",
             bg="#263550", width=400, height=30).pack(pady=10)
    tk.Label(er, text=text[:60], fg="white",
             bg="#151a28", width=480, height=24).pack(pady=4)

    def close():
        er.quit()

    tk.Button(er, text="Chiudi", command=close,
              bg="#7a2e2e", fg="white").pack(pady=8)
    er.mainloop()


def main():
    log("installer main start")
    try:
        run()
    except Exception as ex:
        try:
            page_error("Errore: " + str(ex))
        except Exception:
            pass
        print("installer errore:", ex)
        try:
            sys.print_exception(ex)
        except Exception:
            pass
        try:
            tb = ex.__traceback__
            depth = 0
            while tb is not None and depth < 12:
                try:
                    print("tb:", tb.tb_frame.f_code.co_name,
                          tb.tb_lineno)
                except Exception:
                    break
                tb = tb.tb_next
                depth += 1
        except Exception:
            pass


def run():
    if page_warn() is None:
        print("installer annullato")
        return
    while True:
        target = page_disks()
        if target is None:
            print("installer annullato")
            return
        u = page_user(target)
        log("dbg run: page_user returned")
        log("dbg run: u=" + str(u))
        if u is None:
            continue
        idx2, part2, user, label = u
        log("dbg run: unpack ok")
        log("dbg run: idx2=" + str(idx2) + " user=" + str(user) + " label=" + str(label))
        log("dbg run: calling confirm")
        c = page_confirm(idx2, part2, user, label)
        log("dbg run: confirm returned")
        if c is None:
            continue
        idx3, part3, user3, label3, make_first = c
        d = page_progress(idx3, part3, user3, label3, make_first)
        if d is None:
            return
        page_done(d[0], d[1], d[2], d[3])
        print("installato su hd%d p%d (%s), utente %s" % (d[0], d[1], d[3], d[2]))
        return


if __name__ == "__main__":
    main()
