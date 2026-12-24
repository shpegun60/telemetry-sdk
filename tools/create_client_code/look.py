"""Colours, letters and distances, and the few things Tk has to be told about Windows.

The page is ttk's own Windows theme. Every colour that means something comes
with a heading in words, and every pair of text and ground has 4.5:1 or more.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import base64
import ctypes
import struct
import sys
import tkinter as tk
import tkinter.font as tkfont
from tkinter import ttk
import zlib

PAGE, BAR = "#ffffff", "SystemButtonFace" if sys.platform == "win32" else "#ececec"
INK, QUIET, TEAL = "#1a1f24", "#55606b", "#0b6e62"
LINE, PALE = "#d3dade", "#f5f8f8"
PROBLEM = "#a3231b"
# Stripe and heading, ground.
TONES = {"problem": (PROBLEM, "#fdf1ef"), "warning": ("#8a5a00", "#fff6e0"), "good": (TEAL, "#e9f5f2"),
         "plain": (QUIET, PALE)}


def sharp_text():
    """Before the first window: without this Windows enlarges a picture of the window, and its text is blurred."""
    if sys.platform == "win32":
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except OSError:
            pass


def room(root):
    """What the screen has beside the taskbar: x, y, width, height."""
    if sys.platform == "win32":
        rect = (ctypes.c_long * 4)()
        if ctypes.windll.user32.SystemParametersInfoW(0x30, 0, rect, 0):
            return rect[0], rect[1], rect[2] - rect[0], rect[3] - rect[1]
    return 0, 0, root.winfo_screenwidth(), root.winfo_screenheight()


def icon(side):
    """Three lines of code on teal, as PNG: 4 x 4 samples for each pixel keep the edges smooth."""
    def light(u, v):
        if any(top <= v < top + 1.6 and left <= u < right for top, left, right in
               ((3.7, 4, 10), (7.2, 6, 13), (10.7, 4, 8.5))):
            return 255, 255
        x, y = min(u, 16 - u), min(v, 16 - v)
        return 0, 0 if x < 2 and y < 2 and (2 - x) ** 2 + (2 - y) ** 2 > 4 else 255

    teal = bytes.fromhex(TEAL[1:])
    rows = bytearray()
    for y in range(side):
        rows.append(0)
        for x in range(side):
            samples = [light((x + (i + 0.5) / 4) / side * 16, (y + (j + 0.5) / 4) / side * 16)
                       for i in range(4) for j in range(4)]
            white, cover = (sum(part) / 16 for part in zip(*samples))
            rows += bytes(round(c + (255 - c) * white / 255) for c in teal) + bytes([round(cover)])

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", side, side, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b""))


class Look:
    def __init__(self, root):
        self.scale = round(root.winfo_fpixels("1i") / 96, 2)
        root.configure(background=PAGE)
        self.icons = [tk.PhotoImage(master=root, data=base64.b64encode(icon(side))) for side in (48, 32, 16)]
        root.iconphoto(True, *self.icons)
        letters = ("Segoe UI", "Segoe UI Semibold", "Consolas")
        if letters[0] not in tkfont.families(root):
            letters = (tkfont.nametofont("TkDefaultFont").actual("family"),) * 2 + (
                tkfont.nametofont("TkFixedFont").actual("family"),)
        for name in ("TkDefaultFont", "TkTextFont", "TkHeadingFont"):
            tkfont.nametofont(name).configure(family=letters[0], size=10)
        self.text = "TkDefaultFont"
        self.title = tkfont.Font(root, family=letters[1], size=14)
        self.strong = tkfont.Font(root, family=letters[1], size=10)
        self.small = tkfont.Font(root, family=letters[0], size=9)
        self.fixed = tkfont.Font(root, family=letters[2], size=10)
        self.line = tkfont.nametofont("TkDefaultFont").metrics("linespace")

        style = ttk.Style(root)
        for kind in ("TFrame", "TLabel", "TCheckbutton", "TRadiobutton"):
            style.configure(kind, background=PAGE, foreground=INK)
        style.configure("TButton", padding=(self.px(9), self.px(1)))
        for tone, (_, ground) in TONES.items():
            style.configure(tone + ".TButton", background=ground)
        style.configure("Quiet.TLabel", foreground=QUIET)
        style.configure("Problem.TLabel", foreground=PROBLEM)
        style.configure("Bar.TFrame", background=BAR)
        style.configure("Bar.TLabel", background=BAR, foreground=QUIET)
        # ttk keeps a table's rows 20 pixels high whatever the letters: at 150 % they were cut.
        self.row = self.line + self.px(5)
        style.configure("Treeview", rowheight=self.row, font=self.text)
        style.configure("Treeview.Heading", foreground=QUIET, font=self.small)

    def px(self, distance):
        """A distance of the design, which is drawn at 100 %."""
        return round(distance * self.scale)


class Slider(ttk.Scrollbar):
    """A scroll bar that is there only when there is something to scroll."""

    def set(self, first, last):
        if float(first) <= 0 and float(last) >= 1:
            self.grid_remove()
        else:
            self.grid()
        super().set(first, last)
