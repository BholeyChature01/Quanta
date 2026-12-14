"""Robot link scenario (Phase 3): engine `live` + simulated robot over localhost WebSocket.

Timeline (seconds after the sim robot starts):
   0  normal link            -> robot reaches Offload, laptop runs `follow`
   4  +150 ms delay           -> engine moves the task onto the robot
   8  delay removed           -> back to the laptop once RTT p95 recovers (window = rtt_window pings)
  12  link cut                -> robot: Offload -> Local within the watchdog
  14  ball hidden (to 16)     -> fallback has no target: Local -> SafeStop
  16  ball visible            -> SafeStop -> Local
  17  link restored           -> Local -> Offload
  24  end

Usage: python bench/robot_scenario.py [--engine build/quanta-engine.exe]
       [--sim build/robot/quanta-sim-robot.exe] [--port 17890] [--out bench/results/robot_scenario.json]
Exit code 1 if a check fails. Prints the transitions and reaction times.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import threading
import time

# Same as the CLI: idle OpenMP threads sleep instead of spin (the engine inherits this).
os.environ.setdefault("OMP_WAIT_POLICY", "PASSIVE")

EXE = ".exe" if os.name == "nt" else ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--engine", default=os.path.join("build", "quanta-engine" + EXE))
    ap.add_argument("--sim", default=os.path.join("build", "robot", "quanta-sim-robot" + EXE))
    ap.add_argument("--fits", default=os.path.join("bench", "results", "fits.json"))
    ap.add_argument("--port", type=int, default=17890)
    ap.add_argument("--out", default=os.path.join("bench", "results", "robot_scenario.json"))
    a = ap.parse_args()

    eng = subprocess.Popen([a.engine, "live", "--fits", a.fits, "--robot-port", str(a.port)],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                           text=True, bufsize=1)
    events = []
    threading.Thread(target=lambda: [events.append((time.monotonic(), json.loads(l)))
                                     for l in eng.stdout if l.startswith("{")], daemon=True).start()
    time.sleep(1.0)

    sim_t0 = time.monotonic()
    sim = subprocess.Popen([a.sim, "--server", f"ws://127.0.0.1:{a.port}/", "--seconds", "24",
                            "--hide-ball", "14-16"], stdout=subprocess.PIPE, text=True, bufsize=1)
    sim_lines = []
    threading.Thread(target=lambda: [sim_lines.append(l.rstrip()) for l in sim.stdout],
                     daemon=True).start()

    def cmd(at, c):
        delay = sim_t0 + at - time.monotonic()
        if delay > 0:
            time.sleep(delay)
        eng.stdin.write(json.dumps(c) + "\n")
        eng.stdin.flush()

    cmd(4, {"cmd": "net", "delay_ms": 150})
    cmd(8, {"cmd": "net"})
    cmd(12, {"cmd": "net", "cut": True})
    cmd(17, {"cmd": "net"})
    sim.wait(timeout=60)
    eng.stdin.write('{"cmd":"quit"}\n')
    eng.stdin.flush()
    eng.wait(timeout=15)

    # Robot-side transitions (sim clock = seconds since the sim started).
    modes, placements = [], []
    for line in sim_lines:
        m = re.match(r"\[t=([\d.]+)\] mode (\w+) -> (\w+) \((.*)\)", line)
        if m:
            modes.append((float(m.group(1)), m.group(2), m.group(3), m.group(4)))
        m = re.match(r"\[t=([\d.]+)\] placement -> (\w+)", line)
        if m:
            placements.append((float(m.group(1)), m.group(2)))
    robot = [(t - sim_t0, e) for t, e in events if e["type"] == "robot_stats" and e["connected"]]
    net = [(t - sim_t0, e) for t, e in events if e["type"] == "net_stats" and e["connected"]]

    def first(items, after, pred):
        for item in items:
            if item[0] >= after and pred(item):
                return item[0]
        return None

    def react(at, t):
        return None if t is None else round(t - at, 3)

    rtt_normal = [e["rtt_p95_ms"] for t, e in net if 2.5 <= t < 4 and e["rtt_p95_ms"] is not None]
    proc = [e["proc_ms_p50"] for t, e in robot if 2.5 <= t < 4 and e["proc_ms_p50"] is not None]
    r = {
        "offload_at_s": first(modes, 0, lambda m: m[2] == "Offload"),
        "delay_to_robot_placement_s": react(4, first(placements, 4, lambda p: p[1] == "robot")),
        "delay_off_to_laptop_placement_s": react(8, first(placements, 8, lambda p: p[1] != "robot")),
        "cut_to_local_s": react(12, first(modes, 12, lambda m: m[2] == "Local")),
        "hide_to_safestop_s": react(14, first(modes, 14, lambda m: m[2] == "SafeStop")),
        "show_to_local_s": react(16, first(modes, 16, lambda m: m[2] == "Local")),
        "restore_to_offload_s": react(17, first(modes, 17, lambda m: m[2] == "Offload")),
        "rtt_p95_ms_normal": max(rtt_normal) if rtt_normal else None,
        "engine_proc_ms_p50_normal": max(proc) if proc else None,
        "transitions": [f"{t:.3f} {a}->{b} ({why})" for t, a, b, why in modes],
        "placements": [f"{t:.3f} {p}" for t, p in placements],
        "direct_offload_safestop": any(a == "Offload" and b == "SafeStop" or
                                       a == "SafeStop" and b == "Offload" for _, a, b, _ in modes),
    }
    checks = [
        ("reaches Offload within 3 s", r["offload_at_s"] is not None and r["offload_at_s"] < 3),
        ("placement -> robot within 1 s of +150 ms delay",
         r["delay_to_robot_placement_s"] is not None and r["delay_to_robot_placement_s"] < 1.0),
        ("cut -> Local within 0.4 s (watchdog 200 ms)",
         r["cut_to_local_s"] is not None and r["cut_to_local_s"] < 0.4),
        ("ball hidden -> SafeStop within 0.5 s",
         r["hide_to_safestop_s"] is not None and r["hide_to_safestop_s"] < 0.5),
        ("ball back -> Local within 0.5 s",
         r["show_to_local_s"] is not None and r["show_to_local_s"] < 0.5),
        ("link back -> Offload within 3 s",
         r["restore_to_offload_s"] is not None and r["restore_to_offload_s"] < 3.0),
        ("no direct Offload <-> SafeStop (rule 5)", not r["direct_offload_safestop"]),
        ("RTT p95 <= 20 ms on a good link", r["rtt_p95_ms_normal"] is not None and
         r["rtt_p95_ms_normal"] <= 20),
    ]
    r["checks"] = {name: ok for name, ok in checks}
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, "w") as f:
        json.dump(r, f, indent=2)
    for k, v in r.items():
        if k not in ("checks",):
            print(f"{k}: {v}")
    for name, ok in checks:
        print(("PASS " if ok else "FAIL ") + name)
    return 0 if all(ok for _, ok in checks) else 1


if __name__ == "__main__":
    sys.exit(main())
