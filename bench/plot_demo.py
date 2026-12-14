#!/usr/bin/env python3
"""Summarise and plot the Phase 2 GPU-contention demo (bench/results/demo_<policy>.csv).

Usage: python bench/plot_demo.py <results_dir>
Prints per policy: deadline misses, latency p50/p95/p99, median prediction error,
reaction frames after hog on/off; writes <results_dir>/demo_timeline.svg.
"""
import csv
import glob
import os
import sys
from collections import defaultdict

from plot_crossover import percentile_sorted

COLORS = {"cpu": "#2563eb", "gpu": "#16a34a", "fallback": "#dc2626"}


def load(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def reaction_frames(rows, workload):
    """Frames from hog-on to first non-GPU placement, and from hog-off back to GPU."""
    task = sorted((r for r in rows if r["workload"] == workload and r["status"] != "probe"),
                  key=lambda r: int(r["frame"]))
    hog_frames = [int(r["frame"]) for r in task if r["hog"] == "1"]
    if not hog_frames:
        return None, None
    on, off = min(hog_frames), max(hog_frames) + 1
    before = [r for r in task if int(r["frame"]) < on]
    if not before or before[-1]["target"] != "gpu":
        return None, None  # not on GPU when the hog started: nothing to react to
    leave = next((int(r["frame"]) - on for r in task if int(r["frame"]) >= on and r["target"] != "gpu"), None)
    back = next((int(r["frame"]) - off for r in task if int(r["frame"]) >= off and r["target"] == "gpu"), None)
    return leave, back


def summarise(policy, rows):
    tasks = [r for r in rows if r["status"] == "ok"]
    lat = sorted(float(r["latency_ms"]) for r in tasks)
    misses = sum(r["missed"] == "1" for r in tasks)
    errs = sorted(abs(float(r["predicted_ms"]) - float(r["latency_ms"])) / float(r["latency_ms"])
                  for r in tasks if float(r["latency_ms"]) > 0)
    dec = sorted(float(r["decision_us"]) for r in rows if r["status"] != "probe")
    print(f"== {policy}: {len(tasks)} tasks, {sum(r['status'] == 'fallback' for r in rows)} fallbacks, "
          f"{sum(r['status'] == 'probe' for r in rows)} probes")
    print(f"   deadline misses: {misses} ({100.0 * misses / max(1, len(tasks)):.2f}%)")
    for phase, sel in (("before hog", lambda r: r["hog"] == "0" and float(r["t_submit_ms"]) < 10000),
                       ("hog on", lambda r: r["hog"] == "1"),
                       ("after hog", lambda r: r["hog"] == "0" and float(r["t_submit_ms"]) >= 10000)):
        sub = [r for r in tasks if sel(r)]
        m = sum(r["missed"] == "1" for r in sub)
        p95 = percentile_sorted(sorted(float(r["latency_ms"]) for r in sub), 95)
        print(f"   {phase:>10}: {len(sub):5d} tasks, misses {m:5d}, latency p95 {p95:8.2f} ms")
    print(f"   latency p50/p95/p99: {percentile_sorted(lat, 50):.2f} / {percentile_sorted(lat, 95):.2f} / "
          f"{percentile_sorted(lat, 99):.2f} ms")
    print(f"   median prediction error: {100.0 * percentile_sorted(errs, 50):.1f}%")
    print(f"   decision time p50/p99: {percentile_sorted(dec, 50):.1f} / {percentile_sorted(dec, 99):.1f} us")
    for wl in sorted({r["workload"] for r in rows}):
        leave, back = reaction_frames(rows, wl)
        placed = defaultdict(int)
        for r in tasks:
            if r["workload"] == wl:
                placed[(r["hog"], r["target"])] += 1
        print(f"   {wl:>7}: reaction frames leave-gpu={leave} back-to-gpu={back}; placements "
              + ", ".join(f"{'hog' if h == '1' else 'idle'}/{t}={n}" for (h, t), n in sorted(placed.items())))


def write_svg(by_policy, out_svg):
    workloads = sorted({r["workload"] for rows in by_policy.values() for r in rows})
    policies = sorted(by_policy)
    pw, ph, pad_l, pad_t, gap = 420, 150, 60, 40, 45
    width = pad_l + len(policies) * (pw + gap)
    height = pad_t + len(workloads) * (ph + gap) + 20
    t_max = max(float(r["t_submit_ms"]) for rows in by_policy.values() for r in rows) or 1.0
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" font-family="sans-serif">',
           f'<rect width="{width}" height="{height}" fill="white"/>',
           f'<text x="{width / 2}" y="22" text-anchor="middle" font-size="15" font-weight="600">'
           'Demo: task latency vs time (shaded = GPU hog on; dashed = deadline; log y)</text>']
    import math
    y_lo, y_hi = math.log10(0.1), math.log10(5000.0)
    for ci, pol in enumerate(policies):
        rows = [r for r in by_policy[pol] if r["status"] != "probe"]
        x0 = pad_l + ci * (pw + gap)
        for wi, wl in enumerate(workloads):
            y0 = pad_t + wi * (ph + gap)
            sub = [r for r in rows if r["workload"] == wl]
            sx = lambda t: x0 + pw * t / t_max
            sy = lambda v: y0 + ph - ph * (math.log10(min(max(v, 0.1), 5000.0)) - y_lo) / (y_hi - y_lo)
            out.append(f'<rect x="{x0}" y="{y0}" width="{pw}" height="{ph}" fill="#f9fafb" stroke="#d1d5db"/>')
            hog = [float(r["t_submit_ms"]) for r in sub if r["hog"] == "1"]
            if hog:
                out.append(f'<rect x="{sx(min(hog)):.1f}" y="{y0}" width="{sx(max(hog)) - sx(min(hog)):.1f}" '
                           f'height="{ph}" fill="#fde68a" opacity="0.5"/>')
            dl = float(sub[0]["deadline_ms"]) if sub else 100.0
            out.append(f'<line x1="{x0}" x2="{x0 + pw}" y1="{sy(dl):.1f}" y2="{sy(dl):.1f}" '
                       'stroke="#dc2626" stroke-dasharray="4,3"/>')
            for v in (1, 10, 100, 1000):
                out.append(f'<text x="{x0 - 5}" y="{sy(v) + 4:.1f}" text-anchor="end" font-size="9" fill="#4b5563">{v}</text>')
            for r in sub:
                v = float(r["latency_ms"]) if r["status"] == "ok" else 0.1
                out.append(f'<circle cx="{sx(float(r["t_submit_ms"])):.1f}" cy="{sy(v):.1f}" r="1.3" '
                           f'fill="{COLORS.get(r["target"], "#6b7280")}"/>')
            out.append(f'<text x="{x0 + 4}" y="{y0 - 6}" font-size="11" fill="#111827">{pol} / {wl} (ms)</text>')
        out.append(f'<text x="{x0 + pw / 2}" y="{height - 6}" text-anchor="middle" font-size="10" fill="#4b5563">'
                   f'time 0-{t_max / 1000:.0f} s</text>')
    lx = width - 200
    for i, (name, col) in enumerate(COLORS.items()):
        out.append(f'<rect x="{lx + i * 65}" y="30" width="10" height="10" fill="{col}"/>'
                   f'<text x="{lx + i * 65 + 14}" y="39" font-size="10">{name}</text>')
    out.append("</svg>")
    with open(out_svg, "w") as f:
        f.write("\n".join(out))


def main():
    results_dir = sys.argv[1] if len(sys.argv) > 1 else "bench/results"
    paths = sorted(glob.glob(os.path.join(results_dir, "demo_*.csv")))
    if not paths:
        print(f"no demo_*.csv in {results_dir}", file=sys.stderr)
        return 1
    by_policy = {}
    for p in paths:
        rows = load(p)
        if rows:
            by_policy[rows[0]["policy"]] = rows
    for pol, rows in sorted(by_policy.items()):
        summarise(pol, rows)
    out_svg = os.path.join(results_dir, "demo_timeline.svg")
    write_svg(by_policy, out_svg)
    print(f"wrote {out_svg}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
