"""The window: which device, then what to make, then what to do with it.

It holds no rule of its own about names, folders, files or the example: what the
user chose goes to the generator, and what the generator answers is shown.
All of Tk is on one thread; the generator runs beside it (script.py).
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import csv
import io
import os
from pathlib import Path
import subprocess
import sys
import time
import tkinter as tk
from tkinter import filedialog, messagebox, ttk
import webbrowser

from . import words
from .look import INK, LINE, PAGE, PALE, TONES, Look, Slider, room
from .script import Script

SDK = Path(__file__).resolve().parents[2]
WEB = "https://github.com/shpegun60/telemetry-sdk"
HOW_TO_SERVE = WEB + "/blob/main/doc/DeviceFileConventions.md"
DOWNLOAD = WEB + "/releases/latest"
WHOLE_PROGRAM = {"cpp": SDK / "examples/static_client_tcp", "js": SDK / "examples/client_web",
                 "ts": SDK / "examples/client_web"}
BAUD_RATES = ("9600", "19200", "38400", "57600", "115200", "230400", "460800", "921600", "1000000", "2000000")

# Milliseconds.
LISTEN = 30
TYPING = 300
BAR_AFTER = 400
PORTS_AGAIN = 2000
DOUBLE_CLICK = 400

# States of a folder that may be over the next time.
AGAIN = ("folder-held", "not-permitted", "failed")


class Window:
    # What reaches outside the program. A check puts its own in place of these.
    open_page = staticmethod(webbrowser.open)
    ask_file = staticmethod(filedialog.askopenfilename)
    ask_folder = staticmethod(filedialog.askdirectory)
    room = staticmethod(room)

    def __init__(self, root, settings, temporary):
        self.root, self.settings, self.temporary = root, settings, Path(temporary)
        self.script, self.waiting = Script(), {}
        self.look = Look(root)
        self.px = self.look.px
        self.view = "source"
        self.answer = None              # The plan that is shown.
        self.descriptor = None
        self.failure = None             # Why the last creation failed, until something else is tried.
        self.reading = self.planning = self.creating = self.asking_ports = None
        self.first_plan = self.closing = self.over = self.enter_down = self.filling = False
        self.reads, self.read_from, self.after_typing, self.main = 0, "", None, None
        self.wrapped, self.shown_rows, self.values, self.asking_values = [], None, None, None
        self.forget_choices()

        root.title(words.TITLE)
        root.report_callback_exception = self.broken
        root.protocol("WM_DELETE_WINDOW", self.close)
        px = self.px
        # The bar takes its place first, so no height can push it off the screen; the keyboard goes by creation.
        self.page = ttk.Frame(root, padding=(px(20), px(16), px(20), px(14)))
        self.bar = ttk.Frame(root, style="Bar.TFrame", padding=(px(20), px(10)))
        self.bar.pack(side="bottom", fill="x")
        tk.Frame(root, background=LINE, height=1).pack(side="bottom", fill="x")
        self.page.pack(side="top", fill="both", expand=True)
        self.page.rowconfigure(0, weight=1)
        self.page.columnconfigure(0, weight=1)
        self.form = ttk.Frame(self.page)
        self.form.columnconfigure(0, weight=1)
        self.form.rowconfigure(4, weight=1)
        self.finish = None
        self.make_source()
        self.make_device()
        self.notice = ttk.Frame(self.form)
        self.notice.grid(row=1, sticky="ew")
        self.rule = tk.Frame(self.form, background=LINE, height=1)
        self.rule.grid(row=2, sticky="ew", pady=(px(14), px(12)))
        self.make_choices()
        self.make_files()
        self.make_bar()

        root.bind_all("<KeyPress-Return>", self.on_enter)
        root.bind_all("<KeyPress-KP_Enter>", self.on_enter)
        root.bind_all("<KeyRelease-Return>", self.on_enter_released)
        root.bind_all("<KeyRelease-KP_Enter>", self.on_enter_released)
        root.bind("<Escape>", self.on_escape)
        self.form.bind("<Configure>", lambda _: self.fit())
        self.page.bind("<Configure>", self.wrap)

        self.show_source()
        self.place()
        self.focus_source()
        self.listen()
        self.look_for_ports()

    # ---- parts ----

    def label(self, parent, text="", style="TLabel", font=None, beside=0):
        """Text that breaks at the width of the page. beside: what stands in the same line, at 100 %."""
        made = ttk.Label(parent, text=text, style=style, font=font or self.look.text, justify="left")
        self.wrapped.append((made, beside))
        made.configure(wraplength=self.px(560 - beside))
        return made

    def wrap(self, event):
        width = event.width - self.px(40)
        self.wrapped = [(label, beside) for label, beside in self.wrapped if label.winfo_exists()]
        for label, beside in self.wrapped:
            label.configure(wraplength=max(width - self.px(beside), self.px(120)))

    def button(self, parent, text, command, **options):
        return ttk.Button(parent, text=text, command=command, **options)

    def make_source(self):
        px = self.px
        self.source = ttk.Frame(self.form)
        self.source.columnconfigure(0, weight=1)
        self.label(self.source, "Which device is the code for?", font=self.look.title).grid(row=0, sticky="w")
        self.explanation = self.label(
            self.source, "A device describes its own values and commands. From that description this program makes "
            "code for a program of yours that talks to the device. It is not code for the device's firmware.",
            "Quiet.TLabel")
        self.explanation.grid(row=1, sticky="w", pady=(px(2), 0))
        self.kind = tk.StringVar(self.root, self.settings.source)
        row = ttk.Frame(self.source)
        row.grid(row=2, sticky="w", pady=(px(12), 0))
        self.kinds = []
        for value, text in (("tcp", "Network"), ("serial", "Serial port"), ("file", "File on this computer")):
            choice = ttk.Radiobutton(row, text=text, value=value, variable=self.kind, command=self.kind_chosen)
            choice.pack(side="left", padx=(0, px(18)))
            self.kinds.append(choice)

        self.rows, self.read_button, self.cancel_button, self.fields = {}, {}, {}, []
        row = self.source_row("tcp", "Address")
        self.address = ttk.Combobox(row, values=[item[0] for item in self.settings.addresses],
                                    postcommand=self.list_addresses)
        self.address.bind("<<ComboboxSelected>>", self.address_chosen)
        self.address.grid(row=0, column=1, sticky="ew")
        self.label(row, "Port").grid(row=0, column=2, padx=(px(12), px(8)))
        self.port = ttk.Entry(row, width=7)
        self.port.grid(row=0, column=3)
        host, port = self.settings.addresses[0] if self.settings.addresses else ("", "5577")
        self.address.set(host)
        self.port.insert(0, port)
        self.read_and_cancel("tcp", row)

        row = self.source_row("serial", "Port")
        self.serial = ttk.Combobox(row)
        self.serial.set(self.settings.port)
        self.serial.grid(row=0, column=1, sticky="ew")
        self.label(row, "Baud rate").grid(row=0, column=2, padx=(px(12), px(8)))
        self.baud = ttk.Combobox(row, width=9, values=BAUD_RATES)
        self.baud.set(self.settings.baud)
        self.baud.grid(row=0, column=3)
        self.read_and_cancel("serial", row)

        row = self.source_row("file", "File")
        self.file = ttk.Entry(row)
        self.file.insert(0, self.settings.file)
        self.file.grid(row=0, column=1, sticky="ew")
        self.read_button["file"] = self.button(row, "Browse...", self.browse_file)
        self.read_button["file"].grid(row=0, column=2, padx=(px(6), 0))
        self.fields += [self.address, self.port, self.serial, self.baud, self.file]

        self.source_note = self.label(self.source, style="Problem.TLabel", beside=82)
        self.source_note.grid(row=4, sticky="w", padx=(px(82), 0), pady=(px(3), 0))
        self.progress = ttk.Frame(self.source)
        self.progress.columnconfigure(0, weight=1)
        self.progress.grid(row=5, sticky="ew", pady=(px(12), 0))
        self.progress_bar = ttk.Progressbar(self.progress)
        self.progress_bar.grid(row=0, sticky="ew")
        self.progress_text = self.label(self.progress, style="Quiet.TLabel")
        self.progress_text.grid(row=1, sticky="w", pady=(px(4), 0))
        self.progress.grid_remove()

    def source_row(self, kind, first):
        row = self.rows[kind] = ttk.Frame(self.source)
        row.columnconfigure(0, minsize=self.px(82))
        row.columnconfigure(1, weight=1)
        self.label(row, first).grid(row=0, column=0, sticky="w")
        return row

    def read_and_cancel(self, kind, row):
        for made, text, command in ((self.read_button, "Read device", self.read),
                                    (self.cancel_button, "Cancel", self.cancel)):
            made[kind] = self.button(row, text, command)
            made[kind].grid(row=0, column=4, padx=(self.px(10), 0), sticky="ew")
        self.cancel_button[kind].grid_remove()

    def make_device(self):
        px = self.px
        self.device = ttk.Frame(self.form)
        self.device.columnconfigure(0, weight=1)
        self.device_name = self.label(self.device, font=self.look.title, beside=130)
        self.device_name.grid(row=0, column=0, sticky="w")
        self.button(self.device, "Another device", self.another_device).grid(row=0, column=1, sticky="ne")
        self.device_from = self.label(self.device, style="Quiet.TLabel")
        self.device_from.grid(row=1, column=0, columnspan=2, sticky="w")
        self.device_counts = self.label(self.device, beside=130)
        self.device_counts.grid(row=2, column=0, sticky="w", pady=(px(6), 0))
        self.device_groups = self.label(self.device, beside=130)
        self.device_groups.grid(row=3, column=0, sticky="w")
        self.button(self.device, "Show them all", self.show_table).grid(row=2, rowspan=2, column=1, sticky="se")

    def make_choices(self):
        px, gap = self.px, self.px(4)
        form = self.choices = ttk.Frame(self.form)
        form.grid(row=3, sticky="ew")
        form.columnconfigure(0, minsize=px(82))
        form.columnconfigure(1, weight=1)
        self.label(form, "Language").grid(row=0, column=0, sticky="w", pady=gap)
        row = ttk.Frame(form)
        row.grid(row=0, column=1, columnspan=2, sticky="w")
        self.languages, self.first_choice = {}, None
        for name, text in words.LANGUAGES:
            self.languages[name] = tk.BooleanVar(self.root, name in self.settings.languages)
            choice = ttk.Checkbutton(row, text=text, variable=self.languages[name], command=self.language_changed)
            choice.pack(side="left", padx=(0, px(18)))
            self.first_choice = self.first_choice or choice
        self.language_note = self.label(form, words.NO_LANGUAGE, "Problem.TLabel", beside=82)
        self.language_note.grid(row=1, column=1, columnspan=2, sticky="w", pady=(0, gap))

        self.label(form, "Namespace").grid(row=2, column=0, sticky="w", pady=gap)
        row = ttk.Frame(form)
        row.grid(row=2, column=1, columnspan=2, sticky="ew")
        self.namespace = tk.StringVar(self.root)
        self.namespace_field = ttk.Entry(row, width=24, textvariable=self.namespace)
        self.namespace_field.pack(side="left")
        self.namespace_says = self.label(row, style="Quiet.TLabel", beside=270)
        self.namespace_says.pack(side="left", padx=px(8))
        self.namespace_note = ttk.Frame(form)
        self.namespace_note.grid(row=3, column=1, columnspan=2, sticky="w", pady=(0, gap))
        self.namespace_problem = self.label(self.namespace_note, style="Problem.TLabel", beside=240)
        self.namespace_problem.pack(side="left")
        self.namespace_offer = self.button(self.namespace_note, "", self.use_suggested_name)
        self.namespace_offer.pack(side="left", padx=px(8))

        self.label(form, "Folder").grid(row=4, column=0, sticky="w", pady=gap)
        self.folder = tk.StringVar(self.root, self.settings.folder)
        self.folder_field = ttk.Entry(form, textvariable=self.folder)
        self.folder_field.grid(row=4, column=1, sticky="ew")
        self.button(form, "Browse...", self.browse_folder).grid(row=4, column=2, padx=(px(6), 0))
        self.folder_note = self.label(form, words.NO_FOLDER, "Problem.TLabel", beside=82)
        self.folder_note.grid(row=5, column=1, columnspan=2, sticky="w")
        self.namespace.trace_add("write", self.namespace_changed)
        self.folder.trace_add("write", self.folder_changed)

    def make_files(self):
        px = self.px
        self.files = ttk.Frame(self.form)
        self.files.grid(row=4, sticky="nsew")
        self.files.columnconfigure(0, weight=1)
        self.files.rowconfigure(1, weight=1)
        self.files_title = self.label(self.files, "Files", font=self.look.strong)
        self.files_title.grid(row=0, column=0, sticky="w", pady=(px(12), px(4)))
        self.empty = tk.Frame(self.files, background=PAGE, highlightthickness=1, highlightbackground=LINE)
        self.empty.grid(row=1, column=0, sticky="nsew")
        self.label(self.empty, "Every file is listed here with its folder before it is made.\nRead the device first.",
                   "Quiet.TLabel").pack(anchor="w", padx=px(10), pady=(px(8), px(12)))
        self.table = ttk.Treeview(self.files, columns=("file", "what"), show="headings", selectmode="browse", height=9)
        self.table.heading("file", text="File", anchor="w")
        self.table.heading("what", text="What happens", anchor="w")
        self.table.tag_configure("changed", foreground=TONES["warning"][0])
        self.table.tag_configure("in the way", foreground=TONES["problem"][0])
        self.table.grid(row=1, column=0, sticky="nsew")
        self.slider = Slider(self.files, command=self.table.yview)
        self.slider.grid(row=1, column=1, sticky="ns")
        self.table.configure(yscrollcommand=self.slider.set)

    def make_bar(self):
        px = self.px
        self.bar_text = ttk.Label(self.bar, style="Bar.TLabel")
        self.bar_text.pack(side="left")
        self.bar_moves = ttk.Progressbar(self.bar, mode="indeterminate", length=px(90))
        self.action = self.button(self.bar, "Create files", self.create, width=0)
        self.back = self.button(self.bar, "Back", self.go_back, width=0)
        self.close_button = self.button(self.bar, "Close", self.close, width=0)
        self.close_button.pack(side="right", padx=(px(6), 0))
        self.action.pack(side="right", padx=(px(6), 0))

    # ---- the size ----

    def place(self):
        """600 wide, as high as the page asks for, in the middle of what the screen has."""
        self.root.update_idletasks()
        x, y, width, height = self.room(self.root)
        title_bar = self.px(40)
        wanted = max(self.root.winfo_reqheight(), self.px(560))
        size = min(self.px(600), width), min(wanted, height - title_bar)
        self.root.minsize(min(self.px(600), width), min(self.px(420), size[1]))
        self.root.geometry(f"{size[0]}x{size[1]}+{x + (width - size[0]) // 2}+{y + (height - title_bar - size[1]) // 2}")

    def grow(self):
        """A panel makes the window higher where the screen has room; it never gets lower by itself."""
        self.show_part(self.explanation, True)
        self.show_part(self.files, True)
        self.root.update_idletasks()
        height, wanted = self.root.winfo_height(), self.root.winfo_reqheight()
        if wanted <= height or height <= 1 or self.root.state() != "normal":
            return
        _, top, _, room = self.room(self.root)
        room -= self.px(40)
        wanted = max(height, min(wanted, room))
        x, y = self.root.winfo_x(), max(top, min(self.root.winfo_y(), top + room - wanted))
        self.root.geometry(f"{self.root.winfo_width()}x{wanted}+{x}+{y}")
        self.root.update_idletasks()

    def fit(self):
        """On a low screen the list gives way first, to three rows; then the empty part, then the explanation."""
        if self.view == "finish":
            return
        title = self.files_title.winfo_reqheight() + self.px(16)
        others = sum(part.winfo_reqheight() for part in (self.notice, self.choices)) + self.px(26) + 1
        if self.view == "device":
            least = title + 4 * self.look.row
            self.form.rowconfigure(4, minsize=least)
            return
        explanation = self.explanation.winfo_reqheight() + self.px(2)
        others += self.source.winfo_reqheight() - (explanation if self.explanation.grid_info() else 0)
        height = self.form.winfo_height()
        self.form.rowconfigure(4, minsize=0)
        self.show_part(self.explanation, height >= others + explanation)
        self.show_part(self.files, height >= others + explanation + title + self.empty.winfo_reqheight())

    @staticmethod
    def show_part(part, there):
        if there != bool(part.grid_info()):
            part.grid() if there else part.grid_remove()

    # ---- what is shown ----

    def mark(self, button):
        """The one main action: Windows draws a frame around it, and Enter presses it."""
        if self.main is not None and self.main is not button and self.main.winfo_exists():
            self.main.configure(default="normal")
        self.main = button
        if button is not None:
            button.configure(default="active")

    def show_view(self, view):
        self.view = view
        if self.finish is not None:
            self.finish.destroy()
            self.finish = None
        self.show_part(self.source, False)
        self.show_part(self.device, False)
        if view == "source":
            self.source.grid(row=0, sticky="ew")
            self.table.grid_remove()
            self.slider.grid_remove()
            self.empty.grid()
        elif view == "device":
            self.device.grid(row=0, sticky="ew")
            self.empty.grid_remove()
            self.table.grid()
            self.files.grid()
        self.form.grid_remove() if view == "finish" else self.form.grid(row=0, column=0, sticky="nsew")
        self.back.pack_forget()
        if view == "finish":
            self.back.pack(side="right", padx=(self.px(6), 0), after=self.close_button)

    def show_source(self, message=None, facts=None):
        self.answer = None
        self.forget_table()
        self.show_view("source")
        self.files_title.configure(text="Files")
        self.filling = True
        self.namespace.set("")
        self.filling = False
        self.namespace_field.configure(state="disabled")
        self.namespace_says.configure(text="comes from the device's name")
        self.show_notes()
        self.show_message(message, facts)
        self.action.configure(text="Create files", state="disabled", command=self.create)
        self.show_kind()

    def kind_chosen(self):
        """What was said about the last try is not about this one."""
        self.show_message(None)
        self.show_kind()

    def show_kind(self):
        for kind, row in self.rows.items():
            row.grid_remove()
        self.rows[self.kind.get()].grid(row=3, sticky="ew", pady=(self.px(8), 0))
        self.source_says("")
        self.mark(self.read_button[self.kind.get()])
        self.fit()

    def source_says(self, text):
        self.source_note.configure(text=text)
        self.show_part(self.source_note, bool(text))

    def show_message(self, message, facts=None):
        """The panel under the device. Returns its first button."""
        for part in self.notice.winfo_children():
            part.destroy()
        first = None
        if message is not None:
            first = self.panel(self.notice, message, facts or {})
            self.notice.configure(padding=(0, self.px(12), 0, 0))
        else:
            # A frame that has lost its last child keeps its size until it is given another.
            self.notice.configure(padding=0)
            tk.Frame(self.notice, background=PAGE, height=1, width=1).pack()
        self.grow()
        self.fit()
        return first

    def panel(self, parent, message, facts):
        px, (stripe, ground) = self.px, TONES[message.tone]
        outer = tk.Frame(parent, background=stripe)
        outer.pack(fill="x")
        box = tk.Frame(outer, background=ground, padx=px(12), pady=px(10))
        box.pack(fill="x", padx=(px(4), 0))
        for text, colour, font, above in ((message.heading, stripe, self.look.strong, 0),
                                          (message.text, INK, self.look.text, px(2))):
            line = tk.Label(box, text=text, font=font, foreground=colour, background=ground, borderwidth=0, padx=0,
                            pady=0, justify="left", wraplength=px(530))
            line.pack(anchor="w", pady=(above, 0))
            self.wrapped.append((line, 30))
        first = None
        if message.buttons:
            row = tk.Frame(box, background=ground)
            row.pack(anchor="w", pady=(px(8), 0))
            does = {"open-file": self.open_a_file, "how": lambda: self.open_page(HOW_TO_SERVE),
                    "download": lambda: self.open_page(DOWNLOAD), "another": self.another_device,
                    "browse": self.browse_folder, "own-folder": self.use_own_folder, "replace": self.create}
            for name in message.buttons:
                made = self.button(row, words.LABELS[name].format(**facts), does[name], style=message.tone + ".TButton")
                made.pack(side="left", padx=(0, px(6)))
                first = first or made
        return first

    def show_notes(self, state=None, facts=None):
        """What is wrong with a choice stands under it."""
        self.show_part(self.language_note, state == "no-target")
        self.show_part(self.folder_note, state == "no-folder")
        self.show_part(self.namespace_note, state == "bad-namespace")
        if state == "bad-namespace":
            self.namespace_problem.configure(text=words.namespace(facts))
            self.namespace_offer.configure(text="Use " + self.answer["suggested_namespace"])

    # ---- the questions ----

    def ask(self, then, *arguments):
        question = self.script.ask(*arguments)
        self.waiting[question] = then
        return question

    def drop(self, question):
        if question is not None:
            self.waiting.pop(question, None)
            question.stop()

    def listen(self):
        for question, answer, last in self.script.heard():
            then = self.waiting.pop(question, None) if last else self.waiting.get(question)
            if then is not None:
                then(answer, last)
        if not self.over:
            self.root.after(LISTEN, self.listen)

    # ---- which device ----

    def list_addresses(self):
        self.address.configure(values=[item[0] for item in self.settings.addresses])

    def address_chosen(self, _):
        for address, port in self.settings.addresses:
            if address == self.address.get():
                self.port.delete(0, "end")
                self.port.insert(0, port)

    def look_for_ports(self):
        """The list looks again while the serial port is what the user is choosing."""
        if (self.asking_ports is None and self.view == "source" and self.kind.get() == "serial"
                and self.reading is None and self.root.state() != "iconic"):
            self.asking_ports = self.ask(self.on_ports, "ports", "--json")
        self.root.after(PORTS_AGAIN if self.asking_ports else TYPING, self.look_for_ports)

    def on_ports(self, answer, _):
        self.asking_ports = None
        if "ports" not in answer:
            return
        # The port's name first; the description is for the eye.
        shown = {port["port"]: "  ".join(filter(None, (port["port"], port["description"]))) for port in answer["ports"]}
        self.serial.configure(values=list(shown.values()))
        chosen = self.serial_port() or answer["suggested"]
        typing = self.serial.get() and self.focused() is self.serial
        if chosen in shown and self.serial.get() != shown[chosen] and not typing:
            self.serial.set(shown[chosen])

    def serial_port(self):
        return self.serial.get().split(None, 1)[0] if self.serial.get().strip() else ""

    def browse_file(self):
        """A chosen file is read at once; so is one whose path was typed, by Enter."""
        if self.reading is None:
            chosen = self.ask_file(parent=self.root, title="A device's description", filetypes=[
                ("Descriptions", "*.bin"), ("All files", "*.*")])
            if chosen:
                self.file.delete(0, "end")
                self.file.insert(0, os.path.normpath(chosen))
                self.read()

    def open_a_file(self):
        self.kind.set("file")
        self.kind_chosen()
        self.browse_file()

    def read(self):
        if self.reading or self.creating:
            return
        kind = self.kind.get()
        problem = field = None
        if kind == "tcp":
            host, port = self.address.get().strip(), self.port.get().strip()
            if not host:
                problem, field = words.NO_ADDRESS, self.address
            elif not (port.isdecimal() and 1 <= int(port) <= 65535):
                problem, field = words.NO_PORT, self.port
            self.read_from = f"{host}:{port}"
            where = ["--link=tcp", f"--host={host}", f"--port={port}", "--timeout=5"]
        elif kind == "serial":
            port, baud = self.serial_port(), self.baud.get().strip()
            if not port:
                problem, field = words.NO_SERIAL_PORT, self.serial
            elif not (baud.isdecimal() and 1 <= int(baud) <= 100_000_000):
                problem, field = words.NO_BAUD, self.baud
            self.read_from = port
            where = ["--link=serial", f"--device={port}", f"--baud={baud}"]
        else:
            # "Copy as path" in Windows puts the path in quotes.
            self.read_from = os.path.abspath(self.file.get().strip().strip('"'))
        if problem:
            self.source_says(problem)
            self.focus_on(field)
            return
        self.failure = None
        self.first_plan = True
        self.show_message(None)
        self.show_reading(kind)
        if kind == "file":
            self.descriptor = self.read_from
            self.plan()
            return
        self.reads += 1
        self.descriptor = str(self.temporary / str(self.reads) / "descriptor.bin")
        self.reading = self.ask(self.on_read, "fetch", *where, "--identity", "--json", "--output=" + self.descriptor)

    def show_reading(self, kind):
        """The fields wait, Cancel stands in the place of Read device, the bar comes when it takes longer."""
        self.started = time.monotonic()
        self.source_says("")
        for field in (*self.fields, *self.kinds):
            field.configure(state="disabled")
        self.progress_bar.configure(mode="indeterminate", value=0)
        self.progress_text.configure(text="Reading the file..." if kind == "file"
                                     else f"Connecting to {self.read_from}...")
        self.bar_after = self.root.after(BAR_AFTER, self.show_progress)
        if kind in self.cancel_button:
            wanted = self.focused() in (self.read_button[kind], *self.fields, self.root)
            self.read_button[kind].grid_remove()
            self.cancel_button[kind].grid()
            self.mark(None)
            if wanted:
                self.focus_on(self.cancel_button[kind])

    def show_progress(self):
        if str(self.progress_bar.cget("mode")) == "indeterminate":
            self.progress_bar.start(15)
        self.show_part(self.progress, True)

    def end_reading(self):
        self.root.after_cancel(self.bar_after)
        self.progress_bar.stop()
        self.show_part(self.progress, False)
        for field in (*self.fields, *self.kinds):
            field.configure(state="normal")
        for kind, button in self.cancel_button.items():
            button.grid_remove()
            self.read_button[kind].grid()
        self.mark(self.read_button[self.kind.get()])

    def cancel(self):
        """Never waits: the question is dropped, whatever it was doing."""
        if self.reading_now() and time.monotonic() - self.started > DOUBLE_CLICK / 1000:
            self.drop(self.reading)
            self.drop(self.planning)
            self.reading = self.planning = None
            self.end_reading()
            self.focus_source()

    def reading_now(self):
        return self.view == "source" and (self.reading is not None or self.planning is not None)

    def on_read(self, answer, last):
        if not last:
            if answer.get("size"):
                self.progress_bar.stop()
                self.progress_bar.configure(mode="determinate", maximum=answer["size"], value=answer["read"])
                self.progress_text.configure(text=words.reading(answer) + self.time_left(answer))
            return
        self.reading = None
        if answer["state"] != "read":
            self.end_reading()
            self.show_message(words.message(answer), answer["facts"])
            self.focus_source()
            return
        self.plan()

    def time_left(self, answer):
        """Told only of a reading that takes more than ten seconds."""
        spent = time.monotonic() - self.started
        if not answer["read"] or spent < 1:
            return ""
        whole = spent * answer["size"] / answer["read"]
        return ", " + words.left(whole - spent) if whole > 10 and whole - spent > 2 else ""

    def remember_source(self):
        settings, kind = self.settings, self.kind.get()
        settings.source = kind
        if kind == "tcp":
            settings.answered(self.address.get().strip(), self.port.get().strip())
        elif kind == "serial":
            settings.port, settings.baud = self.serial_port(), self.baud.get().strip()
        else:
            settings.file = self.read_from
        settings.save()

    def another_device(self):
        if self.creating:
            return
        self.stop_waiting()
        self.drop(self.planning)
        self.planning = self.failure = None
        self.forget_choices()
        self.show_source()
        self.focus_source()

    def focus_source(self):
        """Where the next word is to be typed, with the text there selected."""
        self.focus_on({"tcp": self.address, "serial": self.serial, "file": self.read_button["file"]}[self.kind.get()])

    def focused(self):
        """What has the keyboard, also while another program is in front."""
        return self.root.focus_lastfor() or self.root

    def focus_on(self, part):
        part.focus_set()
        if isinstance(part, ttk.Entry):
            part.selection_range(0, "end")

    # ---- what to make ----

    def forget_choices(self):
        """What the user has not chosen himself is taken from the folder or the device, by the generator."""
        self.languages_chosen = self.name_chosen = self.folder_chosen = self.languages_offered = False
        self.own_folder = None

    def language_changed(self):
        self.languages_chosen = True
        self.choices_changed()

    def namespace_changed(self, *_):
        if not self.filling:
            self.name_chosen = True
            self.choices_changed()

    def folder_changed(self, *_):
        if not self.filling:
            self.folder_chosen, self.own_folder, self.languages_offered = True, None, False
            self.choices_changed()

    def choices_changed(self):
        """The files are listed again when nothing was typed for a moment; until then the button waits."""
        if self.view == "device" and not self.creating:
            self.failure = None
            self.stop_waiting()
            self.after_typing = self.root.after(TYPING, self.plan)
            self.action.configure(state="disabled")

    def stop_waiting(self):
        if self.after_typing is not None:
            self.root.after_cancel(self.after_typing)
            self.after_typing = None

    def use_suggested_name(self):
        self.namespace.set(self.answer["suggested_namespace"])
        self.focus_on(self.namespace_field)

    def use_own_folder(self):
        """The free folder the generator found beside the one that holds another device's code."""
        if self.creating:
            return
        self.own_folder = self.answer["alternative"]["output"]
        self.filling = True
        self.namespace.set(self.answer["alternative"]["namespace"])
        self.filling = False
        self.name_chosen = True
        self.plan()
        self.focus_on(self.action)

    def browse_folder(self):
        chosen = self.ask_folder(parent=self.root, title="The folder for the code", mustexist=False,
                                 initialdir=self.folder.get())
        if chosen:
            self.folder.set(os.path.normpath(chosen))

    def ticked(self):
        return [name for name, _ in words.LANGUAGES if self.languages[name].get()]

    def plan(self):
        self.stop_waiting()
        self.drop(self.planning)
        chosen = []
        if self.languages_chosen or self.languages_offered:
            chosen.append("--targets=" + ",".join(self.ticked()))
        if self.name_chosen:
            chosen.append("--namespace=" + self.namespace.get().strip())
        folder = self.folder.get().strip().strip('"')
        chosen += ["--output=" + self.own_folder] if self.own_folder else ["--inside", "--output=" + folder]
        self.action.configure(state="disabled")
        self.planning = self.ask(self.on_plan, "generate", self.descriptor, "--plan", "--json", "--client-runtime",
                                 *chosen)

    def on_plan(self, answer, _):
        self.planning = None
        if "device" not in answer:  # The description itself is refused.
            if self.view == "source":
                self.end_reading()
            self.show_source(words.message(answer), answer["facts"])
            self.focus_source()
            return
        if self.asks_again(answer):
            self.plan()
            return
        if self.failure and answer["state"] in AGAIN:
            # It fails for the same reason as before, which is on the page: what was listed can be tried again.
            self.action.configure(state="normal")
            return
        first, self.first_plan = self.first_plan, False
        self.answer = answer
        if first:
            self.end_reading()
            self.remember_source()
        self.fill(answer)
        if first and answer["state"] == "up-to-date":
            self.show_finish(words.message(answer), answer)
            return
        came = self.view != "device"
        if came:
            in_choices = str(self.focused()).startswith(str(self.choices))
            self.show_view("device")
        self.show_device(answer)
        first_button = self.show_answer(answer)
        if came and not in_choices:
            self.focus_after_reading(answer, first_button)

    def asks_again(self, answer):
        """Only now is it known whose code it is: the folder is that device's, the languages the last ones."""
        if self.first_plan and not self.folder_chosen:
            folder = self.settings.folder_of(self.device_key(answer))
            if folder != self.folder.get():
                self.filling = True
                self.folder.set(folder)
                self.filling = False
                return True
        remembered = [name for name, _ in words.LANGUAGES if name in self.settings.languages]
        if answer["from_folder"] or self.languages_chosen or self.languages_offered or not remembered or (
                sorted(remembered) == sorted(answer["targets"])):
            return False
        for name, value in self.languages.items():
            value.set(name in remembered)
        self.languages_offered = True
        return True

    @staticmethod
    def device_key(answer):
        return answer["device"]["id"] or answer["device"]["name"]

    def fill(self, answer):
        """Shows the choices the generator took from the folder and the device."""
        self.filling = True
        if not self.languages_chosen:
            for name, value in self.languages.items():
                value.set(name in answer["targets"])
        self.namespace_field.configure(state="normal")
        if not self.name_chosen:
            self.namespace.set(answer["namespace"])
        self.filling = False

    def show_device(self, answer):
        device = answer["device"]
        self.device_name.configure(text=device["name"] or device["id"] or "A device without a name")
        about = [device["id"], device["firmware"] and "firmware " + device["firmware"], words.read_from(self.read_from)]
        self.device_from.configure(text=", ".join(filter(None, about)))
        counts, groups = words.holds(answer["summary"])
        self.device_counts.configure(text=counts)
        self.device_groups.configure(text=groups)
        self.namespace_says.configure(text=words.NO_NAME if not device["name"] else "for C++ only" if (
            answer["namespace"] != answer["suggested_namespace"]) else "from the device's name; for C++ only")

    def show_answer(self, answer):
        """The files, the panel and the main button for a plan. Returns the panel's first button."""
        self.files_title.configure(text="In " + answer["output"] if answer["output"] else "Files")
        self.show_rows(answer)
        state, count = answer["state"], words.files(answer["count"])
        self.show_notes(state, answer["facts"])
        self.action.configure(command=self.create)
        text, ready = "Create files", False
        if "alternative" in answer:
            pass  # Its two ways are in the panel.
        elif "create" in answer:
            new = state == "new"
            text, ready = f"{'Create' if new else 'Update'} {count}", True
            if answer["create"][-1] == "--keep-changed":
                text += ", keep mine"
        elif state == "up-to-date":
            text, ready = "Open folder", True
            self.action.configure(command=self.open_folder)
        elif state in AGAIN:
            ready = True  # The folder could not even be looked at: pressing again looks again.
            self.action.configure(command=self.plan)
        self.action.configure(text=text, state="normal" if ready else "disabled")
        facts = {**answer["facts"], **answer.get("alternative", {}), "button": text.split()[0]}
        message = words.message({**answer, "facts": facts}, answer["device"]["name"])
        first = self.show_message(message or self.failure, facts)
        self.mark(first if not ready and first is not None else self.action)
        return first

    def show_rows(self, answer):
        rows = [(*words.row(item, answer["manifest"]), item["state"]) for item in answer["files"]]
        if rows == self.shown_rows:
            return
        self.shown_rows = rows
        self.table.delete(*self.table.get_children())
        for file, what, state in rows:
            self.table.insert("", "end", values=(file, what), tags={"changed by hand": "changed"}.get(state, state))
        # Half and half, unless one side needs more: a name is told apart by its end.
        measure = self.table.tk.call
        left, right = (max((int(measure("font", "measure", self.look.text, row[side])) for row in rows), default=0)
                       + self.px(16) for side in (0, 1))
        whole = self.table.winfo_width() if self.table.winfo_width() > 1 else self.px(558)
        file = round(whole * 0.52)
        if left > file:
            file = max(file, min(left, whole - right))
        elif right > whole - file:
            file = max(left, whole - right)
        self.table.column("file", width=file, stretch=True)
        self.table.column("what", width=whole - file, stretch=True)

    def focus_after_reading(self, answer, first_button):
        """To the main button; where that would replace the user's own changes, to one that does nothing."""
        if "create" in answer and answer["create"][-1] == "--keep-changed" and "alternative" not in answer:
            self.focus_on(self.close_button)
        elif self.action.instate(["!disabled"]):
            self.focus_on(self.action)
        else:
            self.focus_on(first_button or self.namespace_field)

    # ---- making it ----

    def create(self):
        if self.creating or not self.answer or "create" not in self.answer or self.after_typing or self.planning:
            return
        self.failure, self.made_in = None, self.folder.get().strip()
        self.action.configure(state="disabled")
        self.creating = self.ask(self.on_created, *self.answer["create"], "--json")
        self.bar_after = self.root.after(BAR_AFTER, self.show_creating)

    def show_creating(self):
        self.bar_text.configure(text="Creating the files...")
        self.bar_moves.pack(side="left", padx=self.px(10))
        self.bar_moves.start(15)

    def on_created(self, answer, _):
        self.creating = None
        self.root.after_cancel(self.bar_after)
        self.bar_moves.stop()
        self.bar_moves.pack_forget()
        self.bar_text.configure(text="")
        if answer["state"] != "created":
            self.closing = False
            facts = {**answer["facts"], "button": self.action.cget("text").split()[0]}
            self.failure = words.message({**answer, "facts": facts}, self.answer["device"]["name"])
            self.show_message(self.failure, facts)
            self.plan()  # Whatever stopped it may have changed what is to be done.
            return
        self.settings.made(self.device_key(self.answer), self.made_in, self.answer["targets"])
        self.settings.save()
        if self.closing:
            self.end()
            return
        count = words.files(answer["facts"]["count"])
        heading = f"\u2713  {count} {'updated' if answer['facts']['updated'] else 'created'}"
        self.show_finish(words.Message(
            "good", heading, "In " + self.answer["output"]
            + "\nCreate them again when a new firmware changes what the device describes."), self.answer)

    # ---- what to do next ----

    def show_finish(self, message, answer):
        self.show_view("finish")
        px = self.px
        page = self.finish = ttk.Frame(self.page)
        page.grid(row=0, column=0, sticky="nsew")
        page.columnconfigure(0, weight=1)
        page.rowconfigure(6, weight=1, minsize=3 * self.look.line)
        top = ttk.Frame(page)
        top.grid(row=0, sticky="ew", pady=(px(12), 0))
        self.panel(top, message, {})
        self.label(page, "What to do next", font=self.look.title).grid(row=1, sticky="w", pady=(px(14), px(2)))
        made = [(name, text) for name, text in words.LANGUAGES if name in answer["examples"]]
        self.language = tk.StringVar(self.root, made[0][0])
        if len(made) > 1:
            row = ttk.Frame(page)
            row.grid(row=2, sticky="w", pady=(px(2), px(4)))
            for name, text in made:
                ttk.Radiobutton(row, text=text, value=name, variable=self.language,
                                command=lambda: self.show_example(answer)).pack(side="left", padx=(0, px(18)))
        self.path_text = self.label(page)
        self.path_text.grid(row=3, sticky="w")
        row = ttk.Frame(page)
        row.grid(row=4, sticky="ew", pady=(px(4), px(10)))
        self.path = tk.StringVar(self.root)
        ttk.Entry(row, font=self.look.fixed, state="readonly", textvariable=self.path).pack(
            side="left", fill="x", expand=True)
        self.button(row, "Copy path", lambda: self.copy(self.path.get())).pack(side="left", padx=(px(6), 0))
        row = ttk.Frame(page)
        row.grid(row=5, sticky="ew", pady=(0, px(4)))
        self.button(row, "Copy code", lambda: self.copy(self.code.get("1.0", "end-1c"))).pack(side="right")
        self.code_text = self.label(row, beside=110)
        self.code_text.pack(side="left", anchor="s")
        box = tk.Frame(page, background=PALE, highlightthickness=1, highlightbackground=LINE)
        box.grid(row=6, sticky="nsew")
        box.columnconfigure(0, weight=1)
        box.rowconfigure(0, weight=1)
        self.code = tk.Text(box, font=self.look.fixed, height=11, width=30, background=PALE, foreground=INK,
                            relief="flat", borderwidth=0, highlightthickness=0, wrap="none", padx=px(10), pady=px(8),
                            takefocus=False)
        self.code.grid(row=0, column=0, sticky="nsew")
        down, across = Slider(box, command=self.code.yview), Slider(box, orient="horizontal", command=self.code.xview)
        down.grid(row=0, column=1, sticky="ns")
        across.grid(row=1, column=0, sticky="ew")
        self.code.configure(yscrollcommand=down.set, xscrollcommand=across.set)
        row = ttk.Frame(page)
        row.grid(row=7, sticky="ew", pady=(px(10), 0))
        self.button(row, "See the whole program", self.open_program).pack(side="right")
        self.label(row, "The connection is your program's own part, about 60 lines.\n"
                   "The SDK has a whole program to start from.", "Quiet.TLabel", beside=160).pack(side="left")
        self.show_example(answer)
        self.action.configure(text="Open folder", state="normal", command=self.open_folder)
        self.mark(self.action)
        self.focus_on(self.action)

    def show_example(self, answer):
        """The lines are the generator's, for this very device."""
        language = self.language.get()
        example, name = answer["examples"][language], answer["device"]["name"] or "the device"
        self.path_text.configure(
            text="Add this folder to your program's include paths, beside the Telemetry SDK:" if language == "cpp"
            else "Put this folder beside your program's own files:")
        self.path.set(example["path"])
        self.code_text.configure(text=f"Then read the first value of {name}:" if example["reads"]
                                 else "Then begin your program with it:")
        self.code.configure(state="normal")
        self.code.delete("1.0", "end")
        self.code.insert("1.0", example["code"].rstrip("\n"))
        self.code.configure(state="disabled")

    def go_back(self):
        """To the form, with the files as they are now."""
        self.show_view("device")
        self.show_device(self.answer)
        self.show_message(None)
        self.plan()
        self.focus_on(self.first_choice)

    def open_folder(self):
        self.open_path(self.answer["output"])

    def open_program(self):
        self.open_path(str(WHOLE_PROGRAM[self.language.get()]))

    def open_path(self, path):
        try:
            if sys.platform == "win32":
                os.startfile(path)
            else:
                subprocess.Popen(["xdg-open", path])
        except OSError as error:
            messagebox.showerror(words.TITLE, f"{path}\n\n{error.strerror or error}", parent=self.root)

    def copy(self, text):
        self.root.clipboard_clear()
        self.root.clipboard_append(text)

    # ---- all the values ----

    def show_table(self):
        if self.values is not None and self.values.winfo_exists():
            self.values.lift()
        elif self.asking_values is None:
            self.asking_values = self.ask(self.on_table, "inspect", self.descriptor, "--csv")

    def forget_table(self):
        """It is of the device the user is leaving."""
        self.drop(self.asking_values)
        if self.values is not None:
            self.values.destroy()
        self.values = self.asking_values = None

    def on_table(self, answer, _):
        self.asking_values = None
        if "text" not in answer:
            self.show_message(words.message(answer), answer["facts"])
            return
        titles, *rows = csv.reader(io.StringIO(answer["text"]))
        window = self.values = tk.Toplevel(self.root, background=PAGE)
        window.title(self.device_name.cget("text"))
        window.transient(self.root)
        window.columnconfigure(0, weight=1)
        window.rowconfigure(0, weight=1)
        # What few devices say has a column only where one of its values does, as in `inspect --table`.
        shown = [title for place, title in enumerate(titles)
                 if title not in ("decimals", "ask") or any(row[place] for row in rows)]
        table = ttk.Treeview(window, columns=titles, displaycolumns=shown, show="headings", selectmode="browse", height=18)
        widths = {"path": 230, "type": 130, "access": 70, "unit": 60, "range": 130, "step": 60, "default": 80,
                  "decimals": 70, "ask": 200}
        for title in titles:
            table.heading(title, text=title.capitalize(), anchor="w")
            table.column(title, width=self.px(widths.get(title, 80)), stretch=title in ("path", "type", "range", "ask"))
        table.grid(row=0, column=0, sticky="nsew")
        down, across = Slider(window, command=table.yview), Slider(window, orient="horizontal", command=table.xview)
        down.grid(row=0, column=1, sticky="ns")
        across.grid(row=1, column=0, sticky="ew")
        table.configure(yscrollcommand=down.set, xscrollcommand=across.set)
        window.bind("<Escape>", lambda _: window.destroy())

        def more(start):
            """A few at a time: a device may hold thousands, and the window goes on answering."""
            if window.winfo_exists():
                for row in rows[start:start + 200]:
                    table.insert("", "end", values=row)
                if start + 200 < len(rows):
                    window.after(1, more, start + 200)
        more(0)
        table.focus_set()

    # ---- the keyboard and the end ----

    def on_enter(self, event):
        """The main action, or the button that has the keyboard. A key still held from before does nothing."""
        held, self.enter_down = self.enter_down, True
        part = event.widget
        # A text here is the open list of a combobox, which has its own Enter.
        if held or isinstance(part, str) or part.winfo_toplevel() is not self.root:
            return
        if self.after_typing is not None and not isinstance(part, ttk.Button):
            self.plan()
        elif part is self.file and self.file.get().strip():
            self.read()
        else:
            button = part if isinstance(part, ttk.Button) else self.main
            if button is not None:
                button.invoke()

    def on_enter_released(self, _):
        self.enter_down = False

    def on_escape(self, _):
        if self.reading_now():
            self.started = 0  # A key, not the second half of a double click.
            self.cancel()

    def close(self):
        """While files are being made the window stays for that moment; asked twice, it does not."""
        if self.creating and not self.closing:
            self.closing = True
            return
        if not self.creating:
            for question in list(self.waiting):
                self.drop(question)
        self.end()

    def end(self):
        self.over = True
        for later in self.root.tk.splitlist(self.root.tk.call("after", "info")):
            self.root.after_cancel(later)
        self.root.destroy()

    def broken(self, kind, error, _):
        messagebox.showerror(words.TITLE, f"The program met an error of its own:\n\n{kind.__name__}: {error}",
                             parent=self.root)
