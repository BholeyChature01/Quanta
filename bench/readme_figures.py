"""README figures from measured results (no hand-entered numbers).

Reads bench/results/{eval_summary.csv, eval_frames/*_steps_1.csv, demo_quanta.csv, demo_gpu.csv,
robot_scenario.json} and writes assets/{hero,steps,contention}.svg. Re-run after bench/eval.py,
`quanta-engine demo` and bench/robot_scenario.py so the README shows the latest numbers.

    python bench/readme_figures.py [--results bench/results] [--out assets]
"""
import argparse
import csv
import json
import math
import os
import statistics

# Dashboard theme (dashboard/src/theme/tokens.ts): navy #111844, indigo slate #4B5694, steel, cream
BG, PANEL, BORDER, GRID = "#111844", "#171e4c", "#292e53", "#1e244c"
TEXT, MUTED, FAINT = "#eae0cf", "#aeb4c4", "#7b8fb4"
ACCENT, OK, BAD, WARN = "#eae0cf", "#86c29b", "#e8867f", "#ee9f6e"
CPU, GPU, ROBOT = "#8da2c8", "#e2c27a", "#eae0cf"
FONT = "'Segoe UI', -apple-system, 'Helvetica Neue', Arial, sans-serif"
TARGET = {"cpu": CPU, "gpu": GPU, "robot": ROBOT}

# bench/eval.py: warm-up before scoring, and the "steps" condition's fault times after it
WARMUP_S = 3.0
STEPS = [(6, "+50 ms"), (12, "+150 ms"), (18, "+300 ms"), (24, "clear")]
STEPS_SECONDS = 30
DEADLINE_MS = 100.0


def esc(s):
    return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def text(x, y, s, size=13, fill=TEXT, weight=400, anchor="start", extra=""):
    return (f'<text x="{x:.1f}" y="{y:.1f}" font-family="{FONT}" font-size="{size}" '
            f'font-weight="{weight}" fill="{fill}" text-anchor="{anchor}" {extra}>{esc(s)}</text>')


def svg(w, h, body):
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">'
            f'<rect width="{w}" height="{h}" rx="14" fill="{BG}"/>{"".join(body)}</svg>\n')


def med(rows, policy, cond, key):
    v = [float(r[key]) for r in rows if r["policy"] == policy and r["condition"] == cond and r[key] != ""]
    return statistics.median(v) if v else None


def demo_misses(path):
    rows = [r for r in csv.DictReader(open(path)) if r["status"] != "probe"]  # shadow probes are not tasks
    return sum(int(r["missed"]) for r in rows), len(rows), rows


def hero(res):
    ev = list(csv.DictReader(open(os.path.join(res, "eval_summary.csv"))))
    q50, l50 = med(ev, "quanta", "good", "p50_ms"), med(ev, "local", "good", "p50_ms")
    qs, os_ = med(ev, "quanta", "steps", "miss_pct"), med(ev, "offload", "steps", "miss_pct")
    qm, qn, _ = demo_misses(os.path.join(res, "demo_quanta.csv"))
    gm, gn, _ = demo_misses(os.path.join(res, "demo_gpu.csv"))
    sc = json.load(open(os.path.join(res, "robot_scenario.json")))
    stats = [
        (f"{l50 / q50:.1f}×", "faster commands",
         f"{q50:.1f} ms via the laptop vs {l50:.1f} ms onboard (p50, good link)", TEXT),
        (f"{qs:.1f}%", "missed as Wi-Fi fades",
         f"always-offload: {os_:.1f}% (link delay 0 to 300 ms)", TEXT),
        (f"{100 * qm / qn:.1f}%", "missed, GPU contended",
         f"always-GPU: {100 * gm / gn:.1f}% ({gm} of {gn} tasks)", TEXT),
        (f"{1000 * sc['cut_to_local_s']:.0f} ms", "to drive alone",
         "after the link is cut (watchdog 200 ms)", TEXT),
    ]
    w, h, pad = 960, 250, 28
    cw = (w - 2 * pad) / len(stats)
    body = [text(pad, 46, "QUANTA against always-onboard, always-offload and always-GPU", 13, FAINT, 400)]
    for i, (big, label, sub, color) in enumerate(stats):
        x = pad + i * cw
        if i:
            body.append(f'<line x1="{x - 12:.1f}" y1="78" x2="{x - 12:.1f}" y2="214" stroke="{BORDER}"/>')
        body.append(text(x, 128, big, 46, color, 500))
        body.append(text(x, 162, label, 15, MUTED, 400))
        for j, line in enumerate(wrap(sub, 28)):
            body.append(text(x, 186 + 18 * j, line, 12.5, MUTED))
    return svg(w, h, body)


def wrap(s, n):
    words, lines, cur = s.split(), [], ""
    for wd in words:
        if cur and len(cur) + 1 + len(wd) > n:
            lines.append(cur)
            cur = wd
        else:
            cur = f"{cur} {wd}".strip()
    return lines + [cur] if cur else lines


def steps(res):
    names = [("quanta", "QUANTA"), ("offload", "Always offload"), ("local", "Always onboard")]
    w, pad_l, pad_r, top, ph, gap = 960, 190, 24, 70, 118, 26
    h = top + len(names) * (ph + gap) + 46
    t0, t1, ymax = WARMUP_S, WARMUP_S + STEPS_SECONDS, 170.0
    x = lambda t: pad_l + (t - t0) / (t1 - t0) * (w - pad_l - pad_r)
    body = [text(24, 36, "Wi-Fi gets worse every 6 s. Each dot is one camera frame's command latency.", 15, TEXT, 500),
            text(24, 56, "steel: computed on the laptop; cream: onboard; red: missed the 100 ms deadline",
                 12.5, MUTED)]
    for at, label in STEPS:
        xx = x(WARMUP_S + at)
        body.append(f'<line x1="{xx:.1f}" y1="{top - 6}" x2="{xx:.1f}" y2="{h - 40}" stroke="{BORDER}" stroke-dasharray="3 4"/>')
        body.append(text(xx + 4, top + 4, label, 11.5, MUTED))
    for i, (pol, title) in enumerate(names):
        y0 = top + 14 + i * (ph + gap)
        y = lambda ms: y0 + ph - min(ms, ymax) / ymax * ph
        path = os.path.join(res, "eval_frames", f"{pol}_steps_1.csv")
        rows = [r for r in csv.DictReader(open(path)) if float(r["t"]) >= t0]
        miss = sum(1 for r in rows if r["answered"] != "1" or float(r["latency_ms"]) > DEADLINE_MS)
        body.append(f'<rect x="{pad_l}" y="{y0}" width="{w - pad_l - pad_r}" height="{ph}" fill="{PANEL}" stroke="{GRID}"/>')
        body.append(f'<line x1="{pad_l}" y1="{y(DEADLINE_MS):.1f}" x2="{w - pad_r}" y2="{y(DEADLINE_MS):.1f}" stroke="{BAD}" stroke-opacity="0.6" stroke-dasharray="5 4"/>')
        body.append(text(24, y0 + 26, title, 14, TEXT, 500))
        body.append(text(24, y0 + 46, f"{100 * miss / len(rows):.1f}% missed", 12.5, BAD if miss else OK))
        for ms in (0, 50, 100, 150):
            body.append(text(pad_l - 8, y(ms) + 4, f"{ms}", 10.5, FAINT, anchor="end"))
        dots = []
        for r in rows:
            t, lat = float(r["t"]), float(r["latency_ms"])
            if r["answered"] != "1":
                dots.append(f'<rect x="{x(t) - 1:.1f}" y="{y0 + 2:.1f}" width="2" height="6" fill="{BAD}"/>')
                continue
            c = BAD if lat > DEADLINE_MS else (CPU if r["from_engine"] == "1" else ROBOT)
            dots.append(f'<circle cx="{x(t):.1f}" cy="{y(lat):.1f}" r="1.6" fill="{c}"/>')
        body.append("".join(dots))
    body.append(text(w - pad_r, h - 16, "ms per command (y), 30 s of a simulated robot run (x), from bench/eval.py",
                     11, FAINT, anchor="end"))
    return svg(w, h, body)


def contention(res):
    panels = [("demo_gpu.csv", "Always GPU"), ("demo_quanta.csv", "QUANTA")]
    w, pad_l, pad_r, top, ph, gap = 960, 200, 24, 76, 150, 30
    h = top + len(panels) * (ph + gap) + 40
    lo, hi = math.log10(0.5), math.log10(5000)
    body = [text(24, 36, "Another program grabs the GPU from 10 s to 20 s (shaded). Three vision tasks, 30 fps each.", 15, TEXT, 500),
            text(24, 56, "steel: ran on the laptop CPU; brass: GPU; red: missed the 100 ms deadline; log scale",
                 12.5, MUTED)]
    for i, (fname, title) in enumerate(panels):
        misses, n, rows = demo_misses(os.path.join(res, fname))
        y0 = top + i * (ph + gap)
        tmax = max(float(r["t_submit_ms"]) for r in rows) / 1000
        x = lambda t: pad_l + t / tmax * (w - pad_l - pad_r)
        y = lambda ms: y0 + ph - (math.log10(min(max(ms, 0.5), 5000)) - lo) / (hi - lo) * ph
        hog = [float(r["t_submit_ms"]) / 1000 for r in rows if r["hog"] == "1"]
        body.append(f'<rect x="{pad_l}" y="{y0}" width="{w - pad_l - pad_r}" height="{ph}" fill="{PANEL}" stroke="{GRID}"/>')
        if hog:
            body.append(f'<rect x="{x(min(hog)):.1f}" y="{y0}" width="{x(max(hog)) - x(min(hog)):.1f}" height="{ph}" fill="{BAD}" fill-opacity="0.09"/>')
        body.append(f'<line x1="{pad_l}" y1="{y(DEADLINE_MS):.1f}" x2="{w - pad_r}" y2="{y(DEADLINE_MS):.1f}" stroke="{BAD}" stroke-opacity="0.6" stroke-dasharray="5 4"/>')
        for ms in (1, 10, 100, 1000):
            body.append(text(pad_l - 8, y(ms) + 4, f"{ms} ms", 10.5, FAINT, anchor="end"))
        body.append(text(24, y0 + 26, title, 14, TEXT, 500))
        body.append(text(24, y0 + 46, f"{100 * misses / n:.1f}% missed", 12.5, BAD if misses else OK))
        body.append(text(24, y0 + 64, f"{misses} of {n} tasks", 11.5, MUTED))
        dots = []
        for r in rows:
            t, lat = float(r["t_submit_ms"]) / 1000, float(r["latency_ms"])
            c = BAD if r["missed"] == "1" else TARGET.get(r["target"], MUTED)
            dots.append(f'<circle cx="{x(t):.1f}" cy="{y(lat):.1f}" r="1.4" fill="{c}"/>')
        body.append("".join(dots))
    body.append(text(w - pad_r, h - 14, "task latency from submit to finish (y), 30 s (x), from quanta-engine demo on an RTX 5050 Laptop",
                     11, FAINT, anchor="end"))
    return svg(w, h, body)


def main():
    ap = argparse.ArgumentParser(description="README figures from measured results (no hand-entered numbers).")
    ap.add_argument("--results", default=os.path.join("bench", "results"))
    ap.add_argument("--out", default="assets")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    for name, fn in (("hero", hero), ("steps", steps), ("contention", contention)):
        p = os.path.join(a.out, f"{name}.svg")
        with open(p, "w", encoding="utf-8") as f:
            f.write(fn(a.results))
        print(f"wrote {p} ({os.path.getsize(p) // 1024} KB)")


if __name__ == "__main__":
    main()
