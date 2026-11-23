#!/usr/bin/env python3
"""Exercise real SDL X11 message boxes using an isolated Xvfb display."""
import ctypes as C
import os
import signal
import subprocess
import sys
import time

x11 = C.CDLL('libX11.so.6')
xtest = C.CDLL('libXtst.so.6')
Display = C.c_void_p
Window = C.c_ulong
x11.XOpenDisplay.argtypes = [C.c_char_p]
x11.XOpenDisplay.restype = Display
x11.XDefaultRootWindow.argtypes = [Display]
x11.XDefaultRootWindow.restype = Window
x11.XQueryTree.argtypes = [Display, Window, C.POINTER(Window), C.POINTER(Window),
                          C.POINTER(C.POINTER(Window)), C.POINTER(C.c_uint)]
x11.XFetchName.argtypes = [Display, Window, C.POINTER(C.c_void_p)]
x11.XInternAtom.argtypes = [Display, C.c_char_p, C.c_int]
x11.XInternAtom.restype = C.c_ulong
x11.XGetWindowProperty.argtypes = [Display, Window, C.c_ulong, C.c_long, C.c_long,
    C.c_int, C.c_ulong, C.POINTER(C.c_ulong), C.POINTER(C.c_int),
    C.POINTER(C.c_ulong), C.POINTER(C.c_ulong), C.POINTER(C.c_void_p)]
x11.XFree.argtypes = [C.c_void_p]
x11.XSetInputFocus.argtypes = [Display, Window, C.c_int, C.c_ulong]
x11.XKeysymToKeycode.argtypes = [Display, C.c_ulong]
x11.XKeysymToKeycode.restype = C.c_ubyte
x11.XSync.argtypes = [Display, C.c_int]
x11.XCloseDisplay.argtypes = [Display]
xtest.XTestFakeKeyEvent.argtypes = [Display, C.c_uint, C.c_int, C.c_ulong]
display = x11.XOpenDisplay(None)
if not display:
    raise RuntimeError('isolated X11 display unavailable')
root = x11.XDefaultRootWindow(display)

def windows():
    root_result, parent = Window(), Window()
    children = C.POINTER(Window)()
    count = C.c_uint()
    if not x11.XQueryTree(display, root, C.byref(root_result), C.byref(parent),
                          C.byref(children), C.byref(count)):
        raise RuntimeError('XQueryTree failed')
    result = []
    try:
        for i in range(count.value):
            window = children[i]
            # Modern SDL stores UTF-8 captions in EWMH _NET_WM_NAME; legacy
            # WM_NAME can be absent or contain locale-dependent compound text.
            atom = x11.XInternAtom(display, b'_NET_WM_NAME', 0)
            actual_type, count, after = C.c_ulong(), C.c_ulong(), C.c_ulong()
            actual_format = C.c_int()
            name = C.c_void_p()
            status = x11.XGetWindowProperty(display, window, atom, 0, 4096, 0, 0,
                C.byref(actual_type), C.byref(actual_format), C.byref(count),
                C.byref(after), C.byref(name))
            if status == 0 and name.value and actual_format.value == 8:
                try:
                    result.append((window, C.string_at(name, count.value)))
                finally:
                    x11.XFree(name)
            else:
                if name.value:
                    x11.XFree(name)
                name = C.c_void_p()
                if x11.XFetchName(display, window, C.byref(name)) and name.value:
                    try:
                        result.append((window, C.string_at(name)))
                    finally:
                        x11.XFree(name)
                else:
                    result.append((window, b''))
    finally:
        if children:
            x11.XFree(children)
    return result

def wait_dialog(process, expected_title):
    deadline = time.monotonic() + 6
    while time.monotonic() < deadline:
        for window, title in windows():
            if title.startswith(b'Native dialog contract'):
                if title != expected_title:
                    raise AssertionError(f'caption encoding: {title!r} != {expected_title!r}')
                return window
        if process.poll() is not None:
            raise RuntimeError(f'process exited before showing a real dialog: {process.communicate()}')
        time.sleep(0.02)
    raise TimeoutError(f'real message box did not appear; X11 windows: {windows()!r}')

def key(window, symbol):
    x11.XSetInputFocus(display, window, 2, 0)
    code = x11.XKeysymToKeycode(display, symbol)
    if not code:
        raise RuntimeError('test keycode unavailable')
    if not xtest.XTestFakeKeyEvent(display, code, 1, 0):
        raise RuntimeError('XTest key press failed')
    if not xtest.XTestFakeKeyEvent(display, code, 0, 0):
        raise RuntimeError('XTest key release failed')
    x11.XSync(display, 0)

cases = [
    (0, 1, 'wide', 'return'),
    (0, 1, 'ansi', 'escape'),
    (1, 2, 'ansi', 'escape'),
    (0x104, 7, 'wide', 'return'),
    (0x203, 2, 'wide', 'return'),
    (0x102, 4, 'ansi', 'return'),
    (5, 2, 'wide', 'escape'),
    (6, 2, 'ansi', 'return'),
    (4, 6, 'wide', 'escape_then_return'),
    (0x10030, 1, 'wide', 'return'),
]
try:
    for flags, expected, encoding, action in cases:
        command = [sys.argv[1], '--dialog', str(flags), str(expected), encoding]
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   text=True, start_new_session=True)
        try:
            title = ('Native dialog contract Ω🚀' if encoding == 'wide'
                     else 'Native dialog contract café').encode()
            window = wait_dialog(process, title)
            time.sleep(0.1)
            if action.startswith('escape'):
                key(window, 0xff1b)
            if action == 'escape_then_return':
                time.sleep(0.1)
                if process.poll() is not None:
                    raise AssertionError('Yes/No dialog accepted Escape without Cancel')
                window = wait_dialog(process, title)
            if action.endswith('return'):
                key(window, 0xff0d)
            stdout, stderr = process.communicate(timeout=6)
            if process.returncode != 0 or f'DIALOG_RESULT {expected}' not in stdout:
                raise AssertionError((command, process.returncode, stdout, stderr))
            print(f'OK flags={flags:#x} {encoding} {action} -> {expected}', flush=True)
        finally:
            # SDL X11 message boxes can fork. Reap the entire isolated group
            # on failure so a dialog child cannot keep output pipes open.
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.communicate(timeout=2)
finally:
    x11.XCloseDisplay(display)
