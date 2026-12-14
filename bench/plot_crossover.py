#!/usr/bin/env python3
"""Generate crossover plots (SVG, and PNG if matplotlib is installed) from QUANTA CSV results."""

import csv
import glob
import json
import math
import os
import sys
from collections import defaultdict


def percentile_sorted(vals, p):
    if not vals:
        return 0.0
    idx = (p / 100.0) * (len(vals) - 1)
    lo = int(math.floor(idx))
    hi = int(math.ceil(idx))
    frac = idx - lo
    return vals[lo] * (1.0 - frac) + vals[hi] * frac


def load_results(results_dir):
    # data[workload][target][size] -> list of total_ms
    data = defaultdict(lambda: defaultdict(lambda: defaultdict(list)))
    units = {}
    for path in sorted(glob.glob(os.path.join(results_dir, "*.csv"))):
        with open(path, newline="", encoding="utf-8") as f:
            reader = csv.DictReader(f)
            if "total_ms" not in (reader.fieldnames or []):
                continue  # not a §6.4 bench CSV (e.g. demo_*.csv)
            for row in reader:
                wl = row["workload"]
                tgt = row["target"]
                sz = int(row["size"])
                total_ms = float(row["total_ms"])
                data[wl][tgt][sz].append(total_ms)
                units[wl] = row["unit"]
    return data, units


def load_fits(fits_path):
    fits = {}
    if not os.path.exists(fits_path):
        return fits
    with open(fits_path, encoding="utf-8") as f:
        doc = json.load(f)
    for item in doc.get("fits", []):
        fits[(item["workload"], item["target"])] = item
    return fits


def write_svg_plot(wl, unit, tgt_map, fits, out_svg):
    width, height = 760, 440
    pad_l, pad_r, pad_t, pad_b = 75, 30, 45, 65
    pw = width - pad_l - pad_r
    ph = height - pad_t - pad_b

    all_sizes = sorted({sz for sz_map in tgt_map.values() for sz in sz_map.keys()})
    if not all_sizes:
        return

    series = {}
    max_y = 1e-6
    for tgt, sz_map in tgt_map.items():
        pts = []
        for sz in sorted(sz_map.keys()):
            vals = sorted(sz_map[sz])
            p50 = percentile_sorted(vals, 50.0)
            p95 = percentile_sorted(vals, 95.0)
            pts.append((sz, p50, p95))
            max_y = max(max_y, p95)
        series[tgt] = pts

    min_log_x = math.log2(max(1, min(all_sizes)))
    max_log_x = math.log2(max(2, max(all_sizes)))
    if max_log_x <= min_log_x:
        max_log_x = min_log_x + 1.0

    # Use log10 y-axis if dynamic range > 20x, else linear
    min_y = min(p[1] for pts in series.values() for p in pts)
    use_log_y = (max_y / max(min_y, 1e-6)) > 20.0
    if use_log_y:
        min_ly = math.log10(max(min_y * 0.7, 1e-4))
        max_ly = math.log10(max_y * 1.3)

    def x_px(sz):
        lx = math.log2(max(1, sz))
        return pad_l + ((lx - min_log_x) / (max_log_x - min_log_x)) * pw

    def y_px(val):
        if use_log_y:
            lv = math.log10(max(val, 1e-4))
            return pad_t + ph - ((lv - min_ly) / max(1e-6, max_ly - min_ly)) * ph
        return pad_t + ph - (val / (max_y * 1.15)) * ph

    colors = {"cpu": "#2563eb", "gpu": "#16a34a", "robot": "#ea580c"}
    lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
        f'viewBox="0 0 {width} {height}" style="background:#ffffff;font-family:system-ui,sans-serif">',
        f'<text x="{width/2}" y="26" text-anchor="middle" font-size="16" font-weight="600" fill="#111827">'
        f'QUANTA Crossover: {wl} (p50 solid, p95 dashed)</text>',
        f'<rect x="{pad_l}" y="{pad_t}" width="{pw}" height="{ph}" fill="#f9fafb" stroke="#d1d5db"/>',
    ]

    # X ticks (powers of two)
    for sz in all_sizes:
        xp = x_px(sz)
        label = f"{sz//1024}k" if sz >= 1024 and sz < 1048576 else (f"{sz//1048576}M" if sz >= 1048576 else str(sz))
        lines.append(f'<line x1="{xp:.1f}" y1="{pad_t}" x2="{xp:.1f}" y2="{pad_t+ph}" stroke="#e5e7eb"/>')
        lines.append(
            f'<text x="{xp:.1f}" y="{pad_t+ph+18}" text-anchor="middle" font-size="10" fill="#4b5563">{label}</text>'
        )

    # Y ticks
    for i in range(5):
        frac = i / 4.0
        if use_log_y:
            val = 10 ** (min_ly + frac * (max_ly - min_ly))
        else:
            val = frac * max_y * 1.15
        yp = y_px(val)
        lines.append(f'<line x1="{pad_l}" y1="{yp:.1f}" x2="{pad_l+pw}" y2="{yp:.1f}" stroke="#e5e7eb"/>')
        lines.append(
            f'<text x="{pad_l-8}" y="{yp+4:.1f}" text-anchor="end" font-size="10" fill="#4b5563">{val:.2g}</text>'
        )

    # Plot series
    legend_x = pad_l + 14
    legend_y = pad_t + 18
    for idx, (tgt, pts) in enumerate(sorted(series.items())):
        col = colors.get(tgt, "#6b7280")
        p50_pts = " ".join(f"{x_px(sz):.1f},{y_px(p50):.1f}" for sz, p50, _ in pts)
        p95_pts = " ".join(f"{x_px(sz):.1f},{y_px(p95):.1f}" for sz, _, p95 in pts)
        lines.append(f'<polyline fill="none" stroke="{col}" stroke-width="2.2" points="{p50_pts}"/>')
        lines.append(
            f'<polyline fill="none" stroke="{col}" stroke-width="1.3" stroke-dasharray="4,3" points="{p95_pts}"/>'
        )
        for sz, p50, _ in pts:
            lines.append(f'<circle cx="{x_px(sz):.1f}" cy="{y_px(p50):.1f}" r="3.2" fill="{col}"/>')

        # Fitted line if present
        fit = fits.get((wl, tgt))
        ly = legend_y + idx * 18
        fit_txt = ""
        if fit:
            fit_txt = f' (alpha={fit["alpha_ms"]:.2f}ms, beta={fit["beta_ms_per_unit"]:.2e})'
        lines.append(f'<rect x="{legend_x}" y="{ly-9}" width="12" height="10" fill="{col}"/>')
        lines.append(
            f'<text x="{legend_x+18}" y="{ly}" font-size="11" fill="#111827">{tgt}{fit_txt}</text>'
        )

    lines.append(
        f'<text x="{pad_l + pw/2}" y="{height - 14}" text-anchor="middle" font-size="12" fill="#374151">'
        f'Input size ({unit}, log2 scale)</text>'
    )
    lines.append(
        f'<text x="18" y="{pad_t + ph/2}" text-anchor="middle" font-size="12" fill="#374151" '
        f'transform="rotate(-90 18 {pad_t + ph/2})">Latency (ms{", log10" if use_log_y else ""})</text>'
    )
    lines.append("</svg>")

    with open(out_svg, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))
    print(f"[PLOT] Wrote {out_svg}")


def main():
    results_dir = sys.argv[1] if len(sys.argv) > 1 else "bench/results"
    data, units = load_results(results_dir)
    if not data:
        print(f"No CSV files found in {results_dir}", file=sys.stderr)
        return 1
    fits = load_fits(os.path.join(results_dir, "fits.json"))
    for wl, tgt_map in sorted(data.items()):
        out_svg = os.path.join(results_dir, f"{wl}_crossover.svg")
        write_svg_plot(wl, units.get(wl, "units"), tgt_map, fits, out_svg)
    return 0


if __name__ == "__main__":
    sys.exit(main())
