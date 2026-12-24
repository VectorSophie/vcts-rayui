#!/usr/bin/env python3
"""Footprint and CPU of RayUI programs against a bare raylib window, measured from outside the process under the same
conditions for every program (here: Xvfb 1920x1080, Mesa llvmpipe, 4 vCPU; record yours with the results). Xvfb :99 1920x1080, Mesa llvmpipe, 4 vCPU. For each: time until its window is
mapped (xdotool search --sync), resident and private (RssAnon) memory after 3 s, CPU while idle for 20 s, CPU while the
pointer sweeps the window for 10 s (60 moves/s), and peak RSS."""
import os, subprocess, sys, time, json
TICK = os.sysconf("SC_CLK_TCK")
def stat(pid):
    with open(f"/proc/{pid}/stat") as f: p = f.read().rsplit(")", 1)[1].split()
    return (int(p[11]) + int(p[12])) / TICK
def mem(pid):
    d = {}
    for line in open(f"/proc/{pid}/status"):
        k, v = line.split(":", 1)
        if k in ("VmRSS", "RssAnon", "VmHWM"): d[k] = int(v.split()[0]) / 1024
    return d
def run(name, cmd, cwd=None, env=None, title=None):
    e = dict(os.environ, DISPLAY=":99", **(env or {}))
    t0 = time.monotonic()
    p = subprocess.Popen(cmd, cwd=cwd, env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    wid = subprocess.run(["xdotool", "search", "--sync", "--onlyvisible", "--pid", str(p.pid)], capture_output=True, text=True, env=e, timeout=60).stdout.split()
    mapped = time.monotonic() - t0
    time.sleep(3)
    m = mem(p.pid)
    c0 = stat(p.pid); time.sleep(20); idle = (stat(p.pid) - c0) / 20 * 100
    w = wid[0] if wid else None
    c0 = stat(p.pid)
    if w:
        subprocess.run(["xdotool", "windowactivate", w], env=e, capture_output=True)
        for i in range(600):
            subprocess.run(["xdotool", "mousemove", "--window", w, str(300 + (i * 13) % 800), str(100 + (i * 7) % 600)], env=e, capture_output=True)
            time.sleep(1 / 60)
    active = (stat(p.pid) - c0) / 10 * 100
    peak = mem(p.pid)["VmHWM"]
    p.terminate(); p.wait(timeout=10)
    r = {"name": name, "mapped_s": round(mapped, 3), "rss_mib": round(m["VmRSS"], 1), "private_mib": round(m["RssAnon"], 1), "idle_cpu_pct": round(idle, 2), "active_cpu_pct": round(active, 1), "peak_rss_mib": round(peak, 1)}
    print(json.dumps(r), flush=True)
    return r
B = os.environ.get("RAYUI_BUILD", "build-rel") + "/examples"
H = os.environ.get("A3V_FIXTURE_HOME", "")
# RAYUI_BUILD: the CMake build folder; A3V_DESKTOP and A3V_FIXTURE_HOME: the A3V desktop app and a home folder with
# records (both optional; its rows are skipped without them). Usage: measure_linux.py [index ...]
progs = [
    ("bare raylib, 60 fps loop", [os.environ.get("RAYUI_BUILD", "build-rel") + "/bench/bare_raylib"], None, None),
    ("bare raylib, event waiting", [os.environ.get("RAYUI_BUILD", "build-rel") + "/bench/bare_raylib", "wait"], None, None),
    ("RayUI hello", [f"{B}/hello"], None, None),
    ("RayUI gallery", [f"{B}/gallery"], None, None),
    ("a3v-desktop (Activity, 11 sessions)", [os.environ.get("A3V_DESKTOP", "a3v-desktop"), "--page", "activity"], (f"{H}/work/payments-api" if H else None), {"HOME": H}),
    ("a3v-desktop (Protection)", [os.environ.get("A3V_DESKTOP", "a3v-desktop")], (f"{H}/work/payments-api" if H else None), {"HOME": H}),
]
if not H or not os.path.exists(os.environ.get("A3V_DESKTOP", "")):
    progs = [p for p in progs if "a3v-desktop" not in p[0]]
sel = sys.argv[1:]
res = [run(*p) for i, p in enumerate(progs) if not sel or str(i) in sel]
json.dump(res, open("results.json", "w"), indent=1)
