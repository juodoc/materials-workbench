import argparse
import csv
import ctypes as ct
from ctypes import wintypes as wt
import json
import os
from pathlib import Path
import subprocess
import time

arg = argparse.ArgumentParser()
arg.add_argument("--label", required=True)
arg.add_argument("--output-dir", required=True, type=Path)
arg.add_argument("--runtime-bin", required=True, type=Path)
arg.add_argument("--prepare-mesh", type=int, choices=(64,128,256))
arg.add_argument("--reserve-gib", type=float, default=0, help="End this optional trial if available physical memory drops below the named reserve.")
arg.add_argument("--frames", type=int, default=600)
arg.add_argument("--warmup", type=int, default=100)
arg.add_argument("--exe", type=Path)
arg.add_argument("--study", type=Path)
opts = arg.parse_args()
probe = opts.output_dir.resolve()
probe.mkdir(parents=True, exist_ok=True)
if not opts.exe or not opts.study:
    arg.error("--exe and --study are required")
exe, study, runtime = opts.exe.resolve(), opts.study.resolve(), opts.runtime_bin.resolve()
if not (runtime / "platforms/qwindows.dll").is_file():
    arg.error("Supply the extracted release's bin directory")
windows = Path(os.environ["SystemRoot"])
env = {k: os.environ[k] for k in ("SystemRoot","WINDIR","TEMP","TMP","USERPROFILE","LOCALAPPDATA","APPDATA","PROGRAMDATA","SYSTEMDRIVE") if k in os.environ}
env.update(PATH=os.pathsep.join(str(p) for p in (runtime,windows / "System32",windows)),QT_QPA_PLATFORM="windows",QT_PLUGIN_PATH=str(runtime))
startup = subprocess.STARTUPINFO()
startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
startup.wShowWindow = subprocess.SW_HIDE
class Memory(ct.Structure):
    _fields_ = [("cb", wt.DWORD), ("PageFaultCount", wt.DWORD)] + [(s, ct.c_size_t) for s in
        ("PeakWorkingSetSize","WorkingSetSize","QuotaPeakPagedPoolUsage","QuotaPagedPoolUsage",
         "QuotaPeakNonPagedPoolUsage","QuotaNonPagedPoolUsage","PagefileUsage","PeakPagefileUsage","PrivateUsage")]
class CounterData(ct.Union):
    _fields_ = [("long", wt.LONG), ("large", ct.c_int64), ("double", ct.c_double), ("pointer", ct.c_void_p)]
class Value(ct.Structure):
    _fields_ = [("status", wt.DWORD), ("data", CounterData)]
class Item(ct.Structure):
    _fields_ = [("name", wt.LPWSTR), ("value", Value)]
pdh = ct.WinDLL("pdh")
query, counter = wt.HANDLE(), wt.HANDLE()
pdh_ready = pdh.PdhOpenQueryW(None, 0, ct.byref(query)) == 0 and pdh.PdhAddEnglishCounterW(
    query, r"\GPU Process Memory(*)\Dedicated Usage", 0, ct.byref(counter)) == 0
def gpu(pid):
    if not pdh_ready or pdh.PdhCollectQueryData(query) != 0:
        return None
    size, count = wt.DWORD(), wt.DWORD()
    pdh.PdhGetFormattedCounterArrayW(counter, 0x400, ct.byref(size),ct.byref(count),None)
    if not size.value:
        return None
    data = ct.create_string_buffer(size.value)
    if pdh.PdhGetFormattedCounterArrayW(counter, 0x400,ct.byref(size),ct.byref(count),data) != 0:
        return None
    entries = ct.cast(data, ct.POINTER(Item))
    matched = [entries[i].value.data.large for i in range(count.value) if
               entries[i].name.startswith(f"pid_{pid}_") and entries[i].value.status in (0,1)]
    return sum(matched) if matched else None
class SystemMemory(ct.Structure):
    _fields_ = [("length",wt.DWORD),("load",wt.DWORD)] + [(name,ct.c_ulonglong) for name in
        ("total","available","page_total","page_available","virtual_total","virtual_available","extended")]
command = ([exe, "--prepare", study, str(opts.prepare_mesh)] if opts.prepare_mesh else
           [exe, "--native", study, probe/f"{opts.label}-timings.csv", str(opts.frames), str(opts.warmup)])
with (probe / f"{opts.label}.log").open("wb") as log, (probe/f"{opts.label}-memory.csv").open("w",newline="") as mem:
    p = subprocess.Popen(command, cwd=probe,env=env,stdout=log,stderr=subprocess.STDOUT,
                          startupinfo=startup,creationflags=subprocess.CREATE_NO_WINDOW)
    writer = csv.writer(mem)
    writer.writerow(["elapsed_s","working_bytes","private_bytes","peak_working_bytes","dedicated_gpu_bytes"])
    start = time.monotonic()
    highest = [0,0,0]
    while p.poll() is None:
        before = time.monotonic()
        physical=SystemMemory()
        physical.length=ct.sizeof(physical)
        if opts.reserve_gib and ct.windll.kernel32.GlobalMemoryStatusEx(ct.byref(physical)) and physical.available < opts.reserve_gib*1024**3:
            p.terminate(); p.wait(); print("Optional scaling trial reached physical-memory reserve", opts.reserve_gib, "GiB", flush=True); raise SystemExit(75)
        data = Memory()
        data.cb = ct.sizeof(data)
        if ct.windll.psapi.GetProcessMemoryInfo(wt.HANDLE(int(p._handle)),ct.byref(data),data.cb):
            g = gpu(p.pid)
            writer.writerow([before-start,data.WorkingSetSize,data.PrivateUsage,data.PeakWorkingSetSize,g])
            highest = [max(highest[0],data.PeakWorkingSetSize), max(highest[1],data.PrivateUsage),
                       max(highest[2], g or 0)]
        time.sleep(max(0.0,0.1 - (time.monotonic()-before)))
    print("exit",p.returncode,"peak working/private/GPU bytes",highest,"wall_s",time.monotonic()-start)
    print((probe/f"{opts.label}.log").read_text(errors="replace")[-1600:])
    if p.returncode:
        raise SystemExit(p.returncode)
