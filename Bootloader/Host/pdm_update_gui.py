"""Janela para atualizar a aplicação da PDM F722 pela UART.

Aceita o .bin como argumento, então dá para arrastar o arquivo até o programa.
"""

import queue
import sys
import threading
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

import serial
from serial.tools import list_ports

import pdm_update as pdm

DEFAULT_BIN = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "build/Debug/PDM_16_F72_Rtos.bin"


class App(ttk.Frame):
    def __init__(self, root):
        super().__init__(root, padding=16)
        self.root = root
        self.events = queue.Queue()
        self.busy = False
        self.port = tk.StringVar()
        self.file = tk.StringVar(value=str(DEFAULT_BIN) if DEFAULT_BIN.exists() else "")
        self.wait_reset = tk.BooleanVar()
        self.status = tk.StringVar(value="Desconecte as cargas antes de atualizar.")

        root.title("Atualizar PDM")
        root.resizable(False, False)
        root.protocol("WM_DELETE_WINDOW", self.close)
        self.grid()

        ttk.Label(self, text="Porta").grid(row=0, column=0, sticky="w")
        self.ports = ttk.Combobox(self, textvariable=self.port, state="readonly", width=50)
        self.ports.grid(row=0, column=1, padx=8, pady=4)
        self.refresh_button = ttk.Button(self, text="Procurar", command=self.refresh)
        self.refresh_button.grid(row=0, column=2)

        ttk.Label(self, text="Arquivo").grid(row=1, column=0, sticky="w")
        entry = ttk.Entry(self, textvariable=self.file, state="readonly", width=53)
        entry.grid(row=1, column=1, padx=8, pady=4)
        # Mostra o fim do caminho, onde está o nome do arquivo.
        self.file.trace_add("write", lambda *_: entry.after(50, entry.xview_moveto, 1))
        entry.after(200, entry.xview_moveto, 1)
        self.file_button = ttk.Button(self, text="Escolher", command=self.choose)
        self.file_button.grid(row=1, column=2)

        self.wait_check = ttk.Checkbutton(
            self, variable=self.wait_reset,
            text="A aplicação não responde: vou apertar o reset da placa")
        self.wait_check.grid(row=2, column=1, sticky="w", padx=8, pady=4)

        self.bar = ttk.Progressbar(self, length=480)
        self.bar.grid(row=3, column=0, columnspan=3, sticky="ew", pady=(8, 4))
        self.label = ttk.Label(self, textvariable=self.status, wraplength=480)
        self.label.grid(row=4, column=0, columnspan=3, sticky="w")
        self.start_button = ttk.Button(self, text="Atualizar", command=self.start)
        self.start_button.grid(row=5, column=0, columnspan=3, pady=(12, 0))
        root.bind("<Return>", self.start)
        self.start_button.focus_set()
        self.refresh()

    def refresh(self):
        self.ports["values"] = [f"{p.device} - {p.description}" for p in sorted(list_ports.comports())]
        if self.port.get() not in self.ports["values"]:
            self.port.set(self.ports["values"][0] if self.ports["values"] else "")

    def choose(self):
        name = filedialog.askopenfilename(filetypes=[("Aplicação da PDM", "*.bin")])
        if name:
            self.file.set(name)

    def close(self):
        if self.busy:
            self.show("Espere terminar. Fechar agora deixaria a PDM sem aplicação.", "#b35900")
        else:
            self.root.destroy()

    def show(self, text, color=""):
        self.status.set(text)
        self.label.configure(foreground=color)

    def set_busy(self, busy):
        self.busy = busy
        state = "disabled" if busy else "normal"
        for widget in (self.refresh_button, self.file_button, self.wait_check, self.start_button):
            widget.configure(state=state)
        self.ports.configure(state="disabled" if busy else "readonly")

    def start(self, _event=None):
        if self.busy:
            return
        if not self.port.get() or not self.file.get():
            self.show("Escolha a porta e o arquivo.", "#b00020")
            return
        if not messagebox.askokcancel(
                "Atualizar a PDM?", f"{pdm.UPDATE_WARNING}\n\nArquivo: {Path(self.file.get()).name}",
                icon="warning", default="cancel", parent=self.root):
            self.show("Cancelado. Nada foi enviado para a PDM.")
            return
        self.bar["value"] = 0
        self.set_busy(True)
        self.show("Aperte o reset da placa agora." if self.wait_reset.get() else "Falando com a PDM...")
        device = self.port.get().split(" - ")[0]
        threading.Thread(target=self.work, args=(device, self.file.get(), self.wait_reset.get()),
                         daemon=True).start()
        self.poll()

    def work(self, device, name, wait_reset):
        """Roda fora da janela. Só conversa com ela pela fila."""
        try:
            with open(name, "rb") as source:
                data = source.read(pdm.CAPACITY + 1)
            pdm.check_image(data)
            with serial.Serial(device, 115200, timeout=1, write_timeout=1) as port:
                version = pdm.identify(port, 30) if wait_reset else pdm.enter_bootloader(port)
                if version < (0, 2, 0):
                    raise ValueError("Versão de bootloader sem atualização")
                self.events.put(("text", "Apagando a flash..."))
                pdm.update(port, data, progress=lambda done, total: self.events.put(("bytes", done, total)))
                pdm.request_reset(port, 0)
            self.events.put(("end", "Pronto! A PDM conferiu o arquivo e está reiniciando.", "#1b7f3b"))
        except serial.SerialException:
            self.events.put(("end", f"Não consegui usar a porta {device}. Confira o cabo e feche "
                                    "outros programas que usem a porta.", "#b00020"))
        except (OSError, ValueError) as error:
            self.events.put(("end", f"Não atualizou. {error}", "#b00020"))

    def poll(self):
        while not self.events.empty():
            kind, *values = self.events.get()
            if kind == "bytes":
                self.bar.configure(value=values[0], maximum=values[1])
                self.show(f"Gravando: {values[0]} de {values[1]} bytes")
            elif kind == "text":
                self.show(values[0])
            else:
                self.show(*values)
                self.set_busy(False)
        if self.busy:
            self.root.after(50, self.poll)


if __name__ == "__main__":
    window = tk.Tk()
    App(window)
    window.mainloop()
