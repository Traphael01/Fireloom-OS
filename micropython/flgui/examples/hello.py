"""
tkpher example - Hello World
Usage: python hello.py
"""

try:
    import sys
    sys.path.insert(0, '..')

    from flgui import Window, Button, Label, pack

    def on_click():
        label.text = "Hello from tkpher!"

    def on_quit():
        win.destroy()

    win = Window(title="tkpher Hello", width=400, height=200)

    label = Label(win, text="Hello, World!", font=("Arial", 16))
    pack(label, pady=20)

    btn = Button(win, text="Click Me", command=on_click)
    pack(btn, pady=10)

    quit_btn = Button(win, text="Quit", command=on_quit)
    pack(quit_btn, pady=10)

    print("Starting tkpher mainloop...")
    win.mainloop()
    print("Done!")

except ImportError as e:
    print(f"Note: Running outside FireLoom environment")
    print(f"Error: {e}")
    print("This example is designed to run on FireLoom with MicroPython")