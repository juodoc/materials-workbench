"""Inspect modules of the installed native Windows window, then close it normally."""
import ctypes as ct
from ctypes import wintypes as wt
from pathlib import Path
import subprocess
import time


def window_for(pid):
    found = []
    callback = ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    @callback
    def inspect(handle, unused):
        owner = wt.DWORD()
        ct.windll.user32.GetWindowThreadProcessId(handle, ct.byref(owner))
        if owner.value == pid:
            title = ct.create_unicode_buffer(512)
            ct.windll.user32.GetWindowTextW(handle, title, len(title))
            if "Materials Workbench" in title.value:
                found.append(handle)
        return True

    ct.windll.user32.EnumWindows(inspect, 0)
    return found


def module_names(process):
    library = ct.WinDLL("psapi", use_last_error=True)
    modules = (wt.HMODULE * 2048)()
    needed = wt.DWORD()
    handle = wt.HANDLE(int(process._handle))
    if not library.EnumProcessModulesEx(handle, ct.byref(modules), ct.sizeof(modules),
                                        ct.byref(needed), 3):
        raise ct.WinError(ct.get_last_error())
    if needed.value > ct.sizeof(modules):
        raise RuntimeError("Process module inventory exceeded its buffer")
    result = []
    for module in modules[:needed.value // ct.sizeof(wt.HMODULE)]:
        name = ct.create_unicode_buffer(32768)
        if not library.GetModuleFileNameExW(handle, wt.HMODULE(module), name, len(name)):
            raise ct.WinError(ct.get_last_error())
        result.append(Path(name.value).resolve())
    return result


def inspect_window(command, options, binary, windows, results):
    with (results / "native-window.log").open("wb") as output:
        process = subprocess.Popen(command, **options, stdout=output, stderr=subprocess.STDOUT)
        try:
            until = time.monotonic() + 45
            while time.monotonic() < until:
                if process.poll() is not None:
                    raise RuntimeError(f"Native application exited before opening: {process.returncode}")
                handles = window_for(process.pid)
                if handles:
                    break
                time.sleep(.1)
            else:
                raise TimeoutError("Native application did not create its main window")
            # Qt and the display driver can briefly unload a module between enumeration and
            # GetModuleFileNameExW. Require two identical complete snapshots after startup.
            previous = None
            until = time.monotonic() + 12
            while time.monotonic() < until:
                try:
                    paths = sorted(module_names(process))
                except OSError as exc:
                    if exc.winerror not in (6, 126, 299) or process.poll() is not None:
                        raise
                    paths = []
                if paths and paths == previous and binary / "platforms/qwindows.dll" in paths:
                    break
                previous = paths
                time.sleep(.25)
            else:
                raise RuntimeError("Could not obtain two stable complete native module snapshots")
            if binary / "platforms/qwindows.dll" not in paths:
                raise ValueError("Packaged native Qt platform plugin was not loaded")
            unexpected = [str(p) for p in paths if not (p.is_relative_to(binary) or p.is_relative_to(windows))]
            if unexpected:
                raise ValueError(f"Loaded modules outside package and Windows: {unexpected}")
            ct.windll.user32.PostMessageW(wt.HWND(handles[0]), 0x10, 0, 0)
            if process.wait(timeout=30) != 0:
                raise ValueError("Native window failed to close normally")
            return sorted(str(p) for p in paths)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=10)
