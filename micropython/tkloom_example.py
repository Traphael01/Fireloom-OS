"""Esempio grafico TkLoom per FireLoom (avvio: python /tkloom_example.py)."""

import tkloom as tk

root = tk.Tk(width=800, height=600, title='TkLoom su FireLoom', bg='#151a28')

title = tk.Label(root, text='La grafica gira nel kernel!', fg='white', bg='#263550',
                 width=420, height=36)
title.pack(pady=12)

canvas = tk.Canvas(root, width=420, height=190, bg='#ffffff20')
canvas.pack(pady=8)
canvas.create_rectangle(18, 18, 130, 92, fill='#e6394680', outline='white', width=2)
canvas.create_oval(155, 18, 260, 122, fill='#35c98b99', outline='#ffffffcc', width=2)
canvas.create_line(20, 150, 390, 130, fill='#ffd166', width=3)
canvas.create_text(275, 35, text='Alpha blending', fill='white')

name = tk.Entry(root, width=300, bg='#ffffffaa', fg='#111111')
name.pack(pady=8)
name.insert(0, 'Traphael')

result = tk.Label(root, text='Clicca il pulsante o premi Tab e Invio', fg='#9dd9ff')
result.pack(pady=5)

def greet():
    result.configure(text='Ciao, ' + name.get() + '!')

tk.Button(root, text='Saluta', command=greet, bg='#2463a5', fg='white').pack(pady=10)
root.mainloop()
