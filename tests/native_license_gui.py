#!/usr/bin/env python3
"""Exercise real SDL X11 message boxes using an isolated Xvfb display."""
import ctypes as C
import os
import signal
from pathlib import Path
import tempfile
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
x11.XGrabServer.argtypes = [Display]
x11.XUngrabServer.argtypes = [Display]
x11.XCloseDisplay.argtypes = [Display]
xtest.XTestFakeKeyEvent.argtypes = [Display, C.c_uint, C.c_int, C.c_ulong]
display = x11.XOpenDisplay(None)
if not display:
    raise RuntimeError('isolated X11 display unavailable')
root = x11.XDefaultRootWindow(display)

def windows():
    # Keep the window tree stable while looking up each title. In particular,
    # the child exits during the parent-death case and may destroy a window
    # between XQueryTree and XGetWindowProperty.
    x11.XGrabServer(display)
    try:
        return _windows_grabbed()
    finally:
        x11.XUngrabServer(display)
        x11.XSync(display, 0)

def _windows_grabbed():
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
            if title.startswith(b'Freelancer license'):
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


def start(document, profile):
    environment = dict(os.environ, XDG_CONFIG_HOME=str(profile))
    return subprocess.Popen([sys.argv[1], str(document)], env=environment,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True)

def cleanup(process):
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    process.communicate(timeout=2)

def finish(process, expected):
    stdout, stderr = process.communicate(timeout=8)
    if process.returncode != expected or f'LICENSE_DECISION {expected}' not in stdout:
        raise AssertionError((expected, process.returncode, stdout, stderr))

try:
    with tempfile.TemporaryDirectory(prefix='fl-license-ui-') as directory:
        fixture_root = Path(directory)
        document = fixture_root / 'license.txt'
        document.write_text('Synthetic test license Ω\nAcceptance fixture only.\n', encoding='utf-8')
        profile = fixture_root / 'profile'
        process = start(document, profile)
        try:
            window = wait_dialog(process, b'Freelancer license')
            time.sleep(0.2)
            key(window, 0xff1b)
            finish(process, 1)
            assert not (profile / 'freelancer/license.ini').exists()
            print('OK decline does not persist consent', flush=True)
        finally:
            cleanup(process)
        process = start(document, profile)
        try:
            window = wait_dialog(process, b'Freelancer license')
            time.sleep(0.2)
            key(window, 0xff0d)
            time.sleep(0.15)
            assert process.poll() is None, 'Accept closed without the consent checkbox'
            key(window, 0xff09)  # text view -> consent checkbox
            key(window, 0x20)
            time.sleep(0.1)
            key(window, 0xff09)  # Decline
            key(window, 0xff09)  # Accept
            key(window, 0x20)
            finish(process, 0)
            assert (profile / 'freelancer/license.ini').is_file()
            print('OK explicit checkbox consent is required and persisted', flush=True)
        finally:
            cleanup(process)
        process = start(document, profile)
        try:
            finish(process, 0)
            print('OK unchanged document reuses explicit consent', flush=True)
        finally:
            cleanup(process)
        document.write_text('Changed synthetic test license Ω\n', encoding='utf-8')
        process = start(document, profile)
        try:
            window = wait_dialog(process, b'Freelancer license')
            time.sleep(0.2)
            key(window, 0xff1b)
            finish(process, 1)
            print('OK changed document requires fresh consent', flush=True)
        finally:
            cleanup(process)
        stored = (profile / 'freelancer/license.ini').read_bytes()
        process = start(document, profile)
        try:
            window = wait_dialog(process, b'Freelancer license')
            process.kill()
            process.wait(timeout=2)
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline and any(w == window for w, _ in windows()):
                time.sleep(0.02)
            assert not any(w == window for w, _ in windows()), 'dialog outlived its parent'
            assert (profile / 'freelancer/license.ini').read_bytes() == stored
            print('OK parent death closes dialog without recording consent', flush=True)
        finally:
            cleanup(process)
finally:
    x11.XCloseDisplay(display)
