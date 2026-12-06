# TkLoom per FireLoom

TkLoom è una libreria Python con API ispirata a Tkinter, disegnata direttamente
nel framebuffer di FireLoom. È inclusa nell'immagine MicroPython: non serve
copiare `tkloom.py` sul disco per importarla. Il modulo nativo `fireloom` collega
il framebuffer, la tastiera e il timer del kernel.

## Esempio

```python
import tkloom as tk

root = tk.Tk(title='La mia app')
root.configure(bg='#172033')

titolo = tk.Label(root, text='Ciao da FireLoom', fg='white')
titolo.pack(pady=12)

campo = tk.Entry(root, bg='#ffffff80', fg='black')
campo.pack(pady=8)

risultato = tk.Label(root, text='', fg='#80ff80')
risultato.pack(pady=8)

def saluta():
    risultato.configure(text='Ciao, ' + campo.get())

tk.Button(root, text='Saluta', command=saluta, bg='#2463a5', fg='white').pack()
root.mainloop()
```

Salva il programma sul disco exFAT e avvialo dalla shell con `python /nome.py`.
Il kernel legge il mouse PS/2 o USB HID e disegna il puntatore in C; TkLoom
inoltra gli eventi ai widget Python. Tab sposta il focus, Invio preme un
pulsante e puoi digitare nel campo selezionato. L'esempio completo è
`micropython/tkloom_example.py`.

## API disponibile

- Widget: `Tk`, `Toplevel`, `Frame`, `Label`, `Button`, `Entry`, `Text`,
  `Canvas`, `Listbox`, `Checkbutton`, `Radiobutton`, `Scale`.
- Layout: `pack`, `place` e una griglia semplice con `grid`.
- Variabili: `StringVar`, `IntVar` e `BooleanVar`.
- Canvas: linee, rettangoli, ovali, testo, modifica coordinate e cancellazione.
- Eventi base da mouse PS/2 e tastiera: `bind`, focus, Tab, Invio, click e
  inserimento testo.
- Timer: `after` e `after_cancel`, basati sul timer PIT del kernel.
- Colori nominati, `#RGB`, `#RRGGBB`, `#RRGGBBAA` e tuple RGB/RGBA. Il canale
  alpha fonde il disegno con i pixel già presenti nel framebuffer.

TkLoom non replica ancora tutta Tkinter: non ci sono finestre mobili, immagini,
menu nativi o tutte le opzioni dei widget standard. Il mouse USB dipende dal
controller xHCI; il testo usa il font bitmap 8x16 del kernel e supporta ASCII.
