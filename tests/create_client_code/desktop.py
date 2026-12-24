"""A Windows desktop of the tests' own, and pictures of the windows on it.

A window made there is never on the user's screen, takes no focus from it, and
no key or click of the user reaches it. A test calls run_on_own_desktop() first:
the program starts itself once more over there, and whatever it starts in turn
stays there too and ends with it. A picture is what a window draws itself.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import ctypes
from ctypes import c_int, c_void_p, wintypes
import msvcrt
import os
import struct
import subprocess
import sys
import zlib

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
GENERIC_ALL = 0x10000000


def declare(function, result, *arguments):
    function.restype, function.argtypes = result, arguments
    return function


declare(user32.CreateDesktopW, wintypes.HANDLE, wintypes.LPCWSTR, c_void_p, c_void_p, wintypes.DWORD, wintypes.DWORD,
        c_void_p)
declare(kernel32.CreateJobObjectW, wintypes.HANDLE, c_void_p, c_void_p)
declare(kernel32.SetInformationJobObject, wintypes.BOOL, wintypes.HANDLE, c_int, c_void_p, wintypes.DWORD)
declare(kernel32.AssignProcessToJobObject, wintypes.BOOL, wintypes.HANDLE, wintypes.HANDLE)
declare(kernel32.CreateProcessW, wintypes.BOOL, wintypes.LPCWSTR, wintypes.LPWSTR, c_void_p, c_void_p, wintypes.BOOL,
        wintypes.DWORD, c_void_p, wintypes.LPCWSTR, c_void_p, c_void_p)
declare(kernel32.ResumeThread, wintypes.DWORD, wintypes.HANDLE)
declare(kernel32.WaitForSingleObject, wintypes.DWORD, wintypes.HANDLE, wintypes.DWORD)
declare(kernel32.GetExitCodeProcess, wintypes.BOOL, wintypes.HANDLE, c_void_p)
declare(user32.GetWindowTextW, c_int, wintypes.HWND, wintypes.LPWSTR, c_int)
declare(user32.GetClassNameW, c_int, wintypes.HWND, wintypes.LPWSTR, c_int)
declare(user32.IsWindowVisible, wintypes.BOOL, wintypes.HWND)
declare(user32.PostMessageW, wintypes.BOOL, wintypes.HWND, wintypes.UINT, c_void_p, c_void_p)
declare(user32.GetWindowDC, wintypes.HDC, wintypes.HWND)
declare(user32.ReleaseDC, c_int, wintypes.HWND, wintypes.HDC)
declare(user32.PrintWindow, wintypes.BOOL, wintypes.HWND, wintypes.HDC, wintypes.UINT)
declare(user32.GetAncestor, wintypes.HWND, wintypes.HWND, wintypes.UINT)
declare(user32.GetWindowRect, wintypes.BOOL, wintypes.HWND, c_void_p)
declare(user32.GetClientRect, wintypes.BOOL, wintypes.HWND, c_void_p)
declare(user32.ClientToScreen, wintypes.BOOL, wintypes.HWND, c_void_p)
declare(user32.SendMessageW, c_void_p, wintypes.HWND, wintypes.UINT, c_void_p, c_void_p)
declare(gdi32.CreateCompatibleDC, wintypes.HDC, wintypes.HDC)
declare(gdi32.CreateCompatibleBitmap, wintypes.HBITMAP, wintypes.HDC, c_int, c_int)
declare(gdi32.SelectObject, wintypes.HGDIOBJ, wintypes.HDC, wintypes.HGDIOBJ)
declare(gdi32.GetDIBits, c_int, wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT, c_void_p, c_void_p,
        wintypes.UINT)
declare(gdi32.DeleteObject, wintypes.BOOL, wintypes.HGDIOBJ)
declare(gdi32.DeleteDC, wintypes.BOOL, wintypes.HDC)


class StartupInfo(ctypes.Structure):
    _fields_ = [("size", wintypes.DWORD), ("reserved", wintypes.LPWSTR), ("desktop", wintypes.LPWSTR),
                ("title", wintypes.LPWSTR), *((name, wintypes.DWORD) for name in
                                              ("x", "y", "width", "height", "columns", "lines", "fill", "flags")),
                ("show", wintypes.WORD), ("reserved_size", wintypes.WORD), ("reserved_bytes", c_void_p),
                ("input", wintypes.HANDLE), ("output", wintypes.HANDLE), ("error", wintypes.HANDLE)]


class ProcessInformation(ctypes.Structure):
    _fields_ = [("process", wintypes.HANDLE), ("thread", wintypes.HANDLE), ("process_id", wintypes.DWORD),
                ("thread_id", wintypes.DWORD)]


def _checked(result):
    if not result:
        raise ctypes.WinError(ctypes.get_last_error())
    return result


def _job():
    """A group of processes that ends when this program does, however it ends."""
    job = _checked(kernel32.CreateJobObjectW(None, None))
    limits = (ctypes.c_uint32 * 36)()  # JOBOBJECT_EXTENDED_LIMIT_INFORMATION; its LimitFlags are at byte 16.
    limits[4] = 0x2000  # KILL_ON_JOB_CLOSE
    _checked(kernel32.SetInformationJobObject(job, 9, limits, ctypes.sizeof(limits)))
    return job


def run_on_own_desktop():
    """Returns only in the program that is on the desktop of its own."""
    name = "telemetry-check"
    if os.environ.get("TELEMETRY_DESKTOP") == name:
        return
    _checked(user32.CreateDesktopW(name, None, None, 0, GENERIC_ALL, None))
    os.environ["TELEMETRY_DESKTOP"] = name
    startup, started = StartupInfo(), ProcessInformation()
    startup.size, startup.desktop, startup.flags = ctypes.sizeof(startup), "WinSta0\\" + name, 0x100
    streams = []
    for stream in (sys.stdin, sys.stdout, sys.stderr):
        handle = msvcrt.get_osfhandle(stream.fileno())
        os.set_handle_inheritable(handle, True)
        streams.append(handle)
    startup.input, startup.output, startup.error = streams
    command = subprocess.list2cmdline([sys.executable, *sys.argv])
    suspended = 0x4
    _checked(kernel32.CreateProcessW(None, ctypes.create_unicode_buffer(command), None, None, True, suspended, None,
                                     None, ctypes.byref(startup), ctypes.byref(started)))
    job = _job()
    _checked(kernel32.AssignProcessToJobObject(job, started.process))
    kernel32.ResumeThread(started.thread)
    kernel32.WaitForSingleObject(started.process, 0xFFFFFFFF)
    code = wintypes.DWORD()
    kernel32.GetExitCodeProcess(started.process, ctypes.byref(code))
    raise SystemExit(code.value)


def windows():
    """The windows on this program's desktop as {handle: (title, class)}."""
    found = {}

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(window, _):
        title, kind = ctypes.create_unicode_buffer(200), ctypes.create_unicode_buffer(200)
        user32.GetWindowTextW(window, title, 200)
        user32.GetClassNameW(window, kind, 200)
        if user32.IsWindowVisible(window):
            found[window] = title.value, kind.value
        return True
    user32.EnumWindows(each, 0)
    return found


def _png(path, width, height, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", width, height, 8, 2, 0, 0, 0))
                  + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def picture(part_of_window, path):
    """The whole window with its title bar as PNG, without the resizing edge nobody sees. Gives its size."""
    window = user32.GetAncestor(part_of_window, 2)
    # The title bar of a window that has the keyboard; only this window's own drawing.
    user32.SendMessageW(window, 0x86, 1, 0)
    outer, inner, origin = wintypes.RECT(), wintypes.RECT(), wintypes.POINT(0, 0)
    user32.GetWindowRect(window, ctypes.byref(outer))
    user32.GetClientRect(window, ctypes.byref(inner))
    user32.ClientToScreen(window, ctypes.byref(origin))
    width, height = outer.right - outer.left, outer.bottom - outer.top
    left, right = origin.x - outer.left, origin.x - outer.left + inner.right
    bottom = origin.y - outer.top + inner.bottom
    window_dc = user32.GetWindowDC(window)
    dc = gdi32.CreateCompatibleDC(window_dc)
    bitmap = gdi32.CreateCompatibleBitmap(window_dc, width, height)
    gdi32.SelectObject(dc, bitmap)
    user32.PrintWindow(window, dc, 2)
    head = ctypes.create_string_buffer(struct.pack("<IiiHHIIiiII", 40, width, -height, 1, 32, 0, 0, 0, 0, 0, 0))
    pixels = ctypes.create_string_buffer(width * height * 4)
    gdi32.GetDIBits(dc, bitmap, 0, height, pixels, head, 0)
    gdi32.DeleteObject(bitmap)
    gdi32.DeleteDC(dc)
    user32.ReleaseDC(window, window_dc)
    raw, rows = pixels.raw, bytearray()
    for y in range(bottom):
        line = raw[(y * width + left) * 4:(y * width + right) * 4]
        rgb = bytearray((right - left) * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = line[2::4], line[1::4], line[0::4]
        rows += b"\0" + rgb
    _png(path, right - left, bottom, bytes(rows))
    return right - left, bottom
