"""Phase 4 evaluation: QUANTA vs always-local vs always-offload on the simulated robot.

For every policy x condition x run: start `quanta-engine live`, set the robot policy, start the sim
robot with --csv (one row per camera frame, ground truth from the simulator), inject the condition's
link faults on a timeline, then score the frames after a 3 s warm-up.

Conditions (seconds after the warm-up):
  good   20 s clean localhost link
  wifi   20 s, +2 ms delay and 0-8 ms jitter each way (a busy Wi-Fi link)
  steps  delay 0 -> 50 -> 150 -> 300 -> 0 ms, 6 s each
  cut    8 s good, 4 s link cut, 8 s good

Metrics per run: deadline miss % (no command applied within frame_deadline_ms of capture),
latency p50/p95/p99 over answered frames, mean |bearing error| (deg, ball visible), ball-visible
%, offloaded % (commands computed on the laptop), reaction frames (frames from a fault change
until the robot's mode or placement changes; median over the condition's changes).

Usage: python bench/eval.py [--runs 3] [--policies quanta,local,offload]
       [--conditions good,wifi,steps,cut] [--engine P] [--sim P] [--fits P] [--out-dir bench/results]
Writes eval_summary.csv, eval_summary.md, eval_timeline.svg and eval_frames/<policy>_<cond>_<run>.csv.
"""
import argparse
import csv
import json
import os
import statistics
import subprocess
import sys
import time

# Same as the CLI: idle OpenMP threads sleep instead of spin (the engine inherits this).
os.environ.setdefault("OMP_WAIT_POLICY", "PASSIVE")

EXE = ".exe" if os.name == "nt" else ""
WARMUP_S = 3.0
DEADLINE_MS = 100.0  # frame_deadline_ms default (CLAUDE.md §5)
POLICIES = ["quanta", "local", "offload"]
# condition -> (duration s, [(t s after warm-up, net command)])
CONDITIONS = {
    "good": (20, []),
    "wifi": (20, [(0, {"delay_ms": 2, "jitter_ms": 8})]),
    "steps": (30, [(6, {"delay_ms": 50}), (12, {"delay_ms": 150}), (18, {"delay_ms": 300}),
                   (24, {})]),
    "cut": (20, [(8, {"cut": True}), (12, {})]),
}


def pct(sorted_vals, p):
    if not sorted_vals:
        return None
    i = min(len(sorted_vals) - 1, max(0, round(p / 100 * (len(sorted_vals) - 1))))
    return sorted_vals[i]


def run_one(a, policy, cond, run, port):
    """Runs engine + sim once; returns the path of the per-frame CSV."""
    dur, faults = CONDITIONS[cond]
    frames_csv = os.path.join(a.out_dir, "eval_frames", f"{policy}_{cond}_{run}.csv")
    os.makedirs(os.path.dirname(frames_csv), exist_ok=True)
    eng = sim = None
    try:
        eng = subprocess.Popen([a.engine, "live", "--fits", a.fits, "--robot-port", str(port)],
                               stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, text=True)

        def cmd(c):
            eng.stdin.write(json.dumps(c) + "\n")
            eng.stdin.flush()

        time.sleep(1.0)
        cmd({"cmd": "policy", "robot": policy})
        t0 = time.monotonic()
        sim = subprocess.Popen([a.sim, "--server", f"ws://127.0.0.1:{port}/", "--seconds",
                                str(WARMUP_S + dur), "--csv", frames_csv],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for at, f in faults:
            delay = t0 + WARMUP_S + at - time.monotonic()
            if delay > 0:
                time.sleep(delay)
            cmd(dict({"cmd": "net"}, **f))
        sim.wait(timeout=WARMUP_S + dur + 30)
        if sim.returncode != 0:
            raise RuntimeError(f"sim robot exited {sim.returncode}")
        cmd({"cmd": "quit"})
        eng.wait(timeout=15)
    finally:  # never leave processes behind
        for p in (sim, eng):
            if p and p.poll() is None:
                p.kill()
                p.wait()
    return frames_csv


def score(frames_csv, cond):
    _, faults = CONDITIONS[cond]
    rows = []
    with open(frames_csv, newline="") as f:
        for r in csv.DictReader(f):
            r["t"] = float(r["t"]) - WARMUP_S
            if r["t"] >= 0:
                rows.append(r)
    if not rows:
        raise RuntimeError(f"no frames after warm-up in {frames_csv}")
    answered = [r for r in rows if r["answered"] == "1"]
    lat = sorted(float(r["latency_ms"]) for r in answered)
    misses = sum(1 for r in rows if r["answered"] != "1" or float(r["latency_ms"]) > DEADLINE_MS)
    visible = [r for r in rows if r["ball_visible"] == "1"]
    reactions = []
    for at, _ in faults:
        if at <= 0:
            continue
        after = [r for r in rows if r["t"] >= at]
        if not after:
            continue
        state = (after[0]["mode"], after[0]["placement"])
        n = next((i for i, r in enumerate(after) if (r["mode"], r["placement"]) != state), None)
        if n is not None and after[n]["t"] - at < 6:
            reactions.append(n)
    return {
        "frames": len(rows),
        "miss_pct": 100.0 * misses / len(rows),
        "p50_ms": pct(lat, 50), "p95_ms": pct(lat, 95), "p99_ms": pct(lat, 99),
        "bearing_err_deg": statistics.fmean(abs(float(r["bearing_err_deg"])) for r in rows),
        "ball_visible_pct": 100.0 * len(visible) / len(rows),
        "offloaded_pct": 100.0 * sum(1 for r in answered if r["from_engine"] == "1") / len(rows),
        "reaction_frames": statistics.median(reactions) if reactions else None,
    }


def fmt(v, d=1):
    return "-" if v is None else f"{v:.{d}f}"


def timeline_svg(a, path, cond="steps", run=1):
    """Latency per frame for each policy in one run of `cond`; misses drawn on the top line."""
    w, h, pad, row = 900, 0, 50, 120
    pols = [p for p in a.policies if os.path.exists(
        os.path.join(a.out_dir, "eval_frames", f"{p}_{cond}_{run}.csv"))]
    if not pols:
        return False
    dur, faults = CONDITIONS[cond]
    h = pad + row * len(pols) + 30
    x = lambda t: pad + (w - pad - 20) * t / dur
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" '
           f'font-family="system-ui,sans-serif" font-size="11">',
           f'<rect width="{w}" height="{h}" fill="#0a1020"/>',
           f'<text x="{pad}" y="20" fill="#e6edf7" font-size="13">Frame latency, condition '
           f'"{cond}" (run {run}); red = deadline miss ({DEADLINE_MS:.0f} ms)</text>']
    for at, f in faults:
        label = "cut" if f.get("cut") else (f"+{f['delay_ms']} ms" if f.get("delay_ms") else "clear")
        out.append(f'<line x1="{x(at):.1f}" x2="{x(at):.1f}" y1="{pad - 14}" y2="{h - 30}" '
                   f'stroke="#22304a"/><text x="{x(at) + 3:.1f}" y="{pad - 4}" fill="#8b9ab3">'
                   f'{label}</text>')
    for i, p in enumerate(pols):
        top = pad + i * row
        y = lambda ms: top + row - 20 - (row - 30) * min(ms, 150) / 150
        out.append(f'<text x="6" y="{top + row / 2:.0f}" fill="#e6edf7">{p}</text>')
        out.append(f'<line x1="{pad}" x2="{w - 20}" y1="{y(DEADLINE_MS):.1f}" '
                   f'y2="{y(DEADLINE_MS):.1f}" stroke="#f8717a" stroke-dasharray="4 3"/>')
        with open(os.path.join(a.out_dir, "eval_frames", f"{p}_{cond}_{run}.csv"), newline="") as f:
            for r in csv.DictReader(f):
                t = float(r["t"]) - WARMUP_S
                if t < 0 or t > dur:
                    continue
                ok = r["answered"] == "1" and float(r["latency_ms"]) <= DEADLINE_MS
                ms = float(r["latency_ms"]) if r["answered"] == "1" else 150
                color = ("#5b8cff" if r["from_engine"] == "1" else "#a78bfa") if ok else "#f8717a"
                out.append(f'<circle cx="{x(t):.1f}" cy="{y(ms):.1f}" r="1.6" fill="{color}"/>')
    out.append(f'<text x="{pad}" y="{h - 10}" fill="#8b9ab3">blue = computed on the laptop, '
               f'violet = onboard; y axis 0-150 ms, x axis {dur} s</text></svg>')
    with open(path, "w") as f:
        f.write("\n".join(out))
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runs", type=int, default=3)
    ap.add_argument("--policies", default=",".join(POLICIES))
    ap.add_argument("--conditions", default=",".join(CONDITIONS))
    ap.add_argument("--engine", default=os.path.join("build", "quanta-engine" + EXE))
    ap.add_argument("--sim", default=os.path.join("build", "robot", "quanta-sim-robot" + EXE))
    ap.add_argument("--fits", default=os.path.join("bench", "results", "fits.json"))
    ap.add_argument("--out-dir", default=os.path.join("bench", "results"))
    ap.add_argument("--port", type=int, default=17900)
    a = ap.parse_args()
    a.policies = a.policies.split(",")
    conds = a.conditions.split(",")
    for v in a.policies:
        if v not in POLICIES:
            ap.error(f"unknown policy {v}")
    for c in conds:
        if c not in CONDITIONS:
            ap.error(f"unknown condition {c}")

    results, port = [], a.port
    for run in range(1, a.runs + 1):
        for cond in conds:
            for policy in a.policies:  # interleaved: drift on the laptop hits every policy alike
                port += 1
                m = score(run_one(a, policy, cond, run, port), cond)
                m.update(policy=policy, condition=cond, run=run)
                results.append(m)
                print(f"run {run} {cond:5s} {policy:7s} miss {m['miss_pct']:5.1f}%  "
                      f"p95 {fmt(m['p95_ms'])} ms  bearing {m['bearing_err_deg']:.1f} deg  "
                      f"offloaded {m['offloaded_pct']:.0f}%  reaction {fmt(m['reaction_frames'], 0)}",
                      flush=True)

    keys = ["policy", "condition", "run", "frames", "miss_pct", "p50_ms", "p95_ms", "p99_ms",
            "bearing_err_deg", "ball_visible_pct", "offloaded_pct", "reaction_frames"]
    with open(os.path.join(a.out_dir, "eval_summary.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=keys)
        w.writeheader()
        w.writerows({k: r[k] for k in keys} for r in results)

    # Markdown: median over runs, plus the min-max range of the miss rate.
    md = [f"# Phase 4 evaluation ({a.runs} runs, simulated robot, localhost)", "",
          "| condition | policy | miss % (min-max) | p50 ms | p95 ms | p99 ms | "
          "bearing err deg | offloaded % | reaction frames |",
          "|---|---|---|---|---|---|---|---|---|"]
    med = lambda rs, k: (statistics.median([r[k] for r in rs if r[k] is not None])
                         if any(r[k] is not None for r in rs) else None)
    for cond in conds:
        for policy in a.policies:
            rs = [r for r in results if r["condition"] == cond and r["policy"] == policy]
            lo, hi = min(r["miss_pct"] for r in rs), max(r["miss_pct"] for r in rs)
            md.append(f"| {cond} | {policy} | {med(rs, 'miss_pct'):.1f} ({lo:.1f}-{hi:.1f}) | "
                      f"{fmt(med(rs, 'p50_ms'))} | {fmt(med(rs, 'p95_ms'))} | "
                      f"{fmt(med(rs, 'p99_ms'))} | {med(rs, 'bearing_err_deg'):.1f} | "
                      f"{med(rs, 'offloaded_pct'):.0f} | {fmt(med(rs, 'reaction_frames'), 0)} |")
    with open(os.path.join(a.out_dir, "eval_summary.md"), "w") as f:
        f.write("\n".join(md) + "\n")
    print("\n".join(md))
    if timeline_svg(a, os.path.join(a.out_dir, "eval_timeline.svg")):
        print("wrote", os.path.join(a.out_dir, "eval_timeline.svg"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
