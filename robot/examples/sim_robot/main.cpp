// Simulated robot: the QUANTA robot library driving a virtual robot that follows a red ball.
// This is also the reference example of how a real robot program uses the library: replace the
// World calls with your camera, motor driver and distance sensor.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>  // timeBeginPeriod: 1 ms sleeps instead of ~15.6 ms
#endif

#include "quanta/quanta.h"
#include "world.h"

namespace {

void usage() {
  std::printf(
      "quanta-sim-robot [--server ws://127.0.0.1:7879/] [--name sim-robot] [--token T]\n"
      "                 [--fps 30] [--seconds S] [--onboard-ms 20] [--hide-ball A-B] [--csv P]\n"
      "  --onboard-ms  extra compute time of the onboard detector, to act like a small board\n"
      "  --hide-ball   hide the ball between A and B seconds (shows Local -> SafeStop)\n"
      "  --csv         one row per camera frame (evaluation): t, seq, mode, placement, answered,\n"
      "                latency_ms (capture -> command applied), from_engine, ball_visible,\n"
      "                bearing_err_deg (true ball bearing from the robot heading)\n");
}

double now_s(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

const char* placement_name(uint8_t p) { return p == 0 ? "robot" : (p == 2 ? "gpu" : "cpu"); }

/// Per-frame evaluation log. A frame's row is written once no command can apply to it any more.
struct FrameLog {
  struct Row {
    double t = 0;
    const char* mode = "";
    const char* placement = "";
    bool answered = false, from_engine = false, ball_visible = false;
    float latency_ms = -1;
    double bearing_deg = 0;
  };
  std::FILE* f = nullptr;
  std::map<uint32_t, Row> open;

  bool start(const std::string& path) {
    f = std::fopen(path.c_str(), "w");
    if (f)
      std::fprintf(f, "t,seq,mode,placement,answered,latency_ms,from_engine,ball_visible,"
                      "bearing_err_deg\n");
    return f != nullptr;
  }
  void flush_older_than(double t) {  // commands expire after watchdog_ms: rows older are final
    while (f && !open.empty() && open.begin()->second.t < t) {
      const auto& [seq, r] = *open.begin();
      std::fprintf(f, "%.4f,%u,%s,%s,%d,%.3f,%d,%d,%.2f\n", r.t, seq, r.mode, r.placement,
                   r.answered ? 1 : 0, r.answered ? r.latency_ms : -1.0f, r.from_engine ? 1 : 0,
                   r.ball_visible ? 1 : 0, r.bearing_deg);
      open.erase(open.begin());
    }
  }
  ~FrameLog() {
    flush_older_than(1e300);
    if (f) std::fclose(f);
  }
};

}  // namespace

int main(int argc, char** argv) {
  std::string server = "ws://127.0.0.1:7879/", name = "sim-robot", token, csv;
  double fps = 30, seconds = 0, onboard_ms = 20, hide_a = -1, hide_b = -1;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> const char* {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "missing value for %s\n", a.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--server") server = next();
    else if (a == "--name") name = next();
    else if (a == "--token") token = next();
    else if (a == "--fps") fps = std::atof(next());
    else if (a == "--seconds") seconds = std::atof(next());
    else if (a == "--onboard-ms") onboard_ms = std::atof(next());
    else if (a == "--csv") csv = next();
    else if (a == "--hide-ball") {
      if (std::sscanf(next(), "%lf-%lf", &hide_a, &hide_b) != 2) {
        usage();
        return 2;
      }
    } else {
      usage();
      return a == "--help" || a == "-h" ? 0 : 2;
    }
  }
  if (fps <= 0 || fps > 240) fps = 30;
#ifdef _WIN32
  timeBeginPeriod(1);
#endif

  quanta::sim::World world;
  world.robot = {-1.0, 0.0, 0.0};
  const auto t0 = std::chrono::steady_clock::now();

  // ---- the part a real robot program needs ----
  quanta::RobotConfig cfg;
  cfg.name = name;
  cfg.token = token;
  quanta::WsTransport link(server);
  quanta::Robot robot(cfg, link, quanta::steady_now_us);
  robot.onDrive([&](float lin, float ang) { world.set_drive(lin, ang); });  // your motor driver
  robot.onStop([&] { world.set_drive(0, 0); });
  robot.obstacle([&] { return world.range_m() < 0.25; });                   // your distance sensor
  robot.onLog([&](const char* s) {
    std::printf("[t=%.3f] %s\n", now_s(t0), s);
    std::fflush(stdout);
  });
  // Optional: emulate a slower onboard detector (a small board runs the fallback slower).
  robot.fallback([&](const uint8_t* rgb, int w, int h) {
    const auto start = std::chrono::steady_clock::now();
    const quanta::DriveCommand c =
        quanta::follow_command(quanta::detect_color(rgb, w, h, cfg.target), w, h, cfg.follow);
    while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
               .count() < onboard_ms) {
    }
    return c;
  });
  robot.begin();
  // ---------------------------------------------

  FrameLog log;
  if (!csv.empty() && !log.start(csv)) {
    std::fprintf(stderr, "cannot write %s\n", csv.c_str());
    return 2;
  }
  if (log.f)
    robot.onApply([&](uint32_t seq, bool from_engine, float latency_ms) {
      auto it = log.open.find(seq);
      if (it == log.open.end()) return;
      it->second.answered = true;
      it->second.from_engine = from_engine;
      it->second.latency_ms = latency_ms;
    });

  std::printf("[t=0.000] sim robot -> %s, %.0f fps, onboard %.0f ms\n", server.c_str(), fps,
              onboard_ms);
  std::vector<uint8_t> frame;
  const double frame_s = 1.0 / fps;
  double next_frame = 0, last_step = 0, next_report = 1;
  while (seconds <= 0 || now_s(t0) < seconds) {
    const double t = now_s(t0);
    world.step_robot(t - last_step);
    last_step = t;
    world.step_ball(t);
    world.ball_visible = !(t >= hide_a && t < hide_b);
    if (t >= next_frame) {
      next_frame += frame_s;
      if (next_frame < t) next_frame = t + frame_s;  // fell behind: skip, do not burst
      world.render(frame);                            // your camera
      if (log.f) {  // state at capture; process() may apply this frame's command at once
        FrameLog::Row r;
        r.t = t;
        r.mode = quanta::mode_name(robot.mode());
        r.placement = placement_name(robot.placement());
        r.ball_visible = world.ball_visible;
        r.bearing_deg = world.ball_bearing_deg();
        log.open[robot.lastFrameSeq() + 1] = r;
      }
      robot.process(frame.data(), quanta::sim::World::kW, quanta::sim::World::kH);
      log.flush_older_than(t - 1.0);
    } else {
      robot.update();
    }
    if (t >= next_report) {
      next_report += 1.0;
      const auto& st = robot.stats();
      std::printf(
          "[t=%.3f] status mode=%s placement=%s link=%s offload_ms=%.1f onboard_ms=%.1f "
          "ball=%.2fm obstacle=%d applied=%u expired=%u old=%u\n",
          t, quanta::mode_name(robot.mode()),
          placement_name(robot.placement()),
          robot.linkUp() ? "up" : "down", robot.lastOffloadMs(), robot.localMs(),
          world.ball_distance(), robot.obstacleActive() ? 1 : 0, st.commands_applied,
          st.dropped_expired, st.dropped_old_seq);
      std::fflush(stdout);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  world.set_drive(0, 0);
  return 0;
}
