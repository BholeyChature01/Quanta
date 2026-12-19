#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "quanta/profiler/cpu_monitor.hpp"
#include "quanta/profiler/gpu_monitor.hpp"
#include "quanta/telemetry/json_line.hpp"
#include "quanta/demo/session.hpp"
#include "quanta/telemetry/events.hpp"
#include "quanta/live/live.hpp"
#include <limits>
#include <sstream>
#include "quanta/telemetry/telemetry.hpp"
#include "test_check.hpp"

namespace {

size_t count_type(const std::string& text, const std::string& type);

void test_json_writer() {
  quanta::JsonWriter w;
  w.begin_object();
  w.key("a").value(1.5);
  w.key("b").value(std::nan(""));
  w.key("s").value(std::string("x\"y\\\n"));
  w.key("i").value(static_cast<int64_t>(-3));
  w.key("t").value(true);
  w.key("n").null();
  w.key("arr").begin_array();
  w.begin_object().key("k").value(static_cast<int64_t>(1)).end_object();
  w.begin_object().key("k").value(static_cast<int64_t>(2)).end_object();
  w.end_array();
  w.end_object();
  const std::string expect =
      R"({"a":1.5,"b":null,"s":"x\"y\\\n","i":-3,"t":true,"n":null,"arr":[{"k":1},{"k":2}]})";
  EXPECT_TRUE(w.str() == expect);
  if (w.str() != expect) std::cerr << "  got " << w.str() << "\n";

  // Long uptimes keep 0.001 ms resolution (t_ms ~ 1e6 after 17 min).
  quanta::JsonWriter t;
  t.begin_object().key("t").value(1234567.891).end_object();
  EXPECT_TRUE(t.str() == R"({"t":1234567.891})");
  if (t.str() != R"({"t":1234567.891})") std::cerr << "  got " << t.str() << "\n";

  quanta::JsonWriter c;
  c.begin_object().key("c").value(std::string("\x01")).key("inf").value(INFINITY).end_object();
  EXPECT_TRUE(c.str() == R"({"c":"\u0001","inf":null})");
}

void test_parse_command() {
  quanta::Command c;
  std::string err;
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"start","policy":"gpu","seconds":5})", c, err));
  EXPECT_TRUE(c.cmd == "start" && c.policy == "gpu");
  EXPECT_NEAR(c.seconds, 5.0, 1e-12);
  EXPECT_TRUE(quanta::parse_command(R"( { "cmd" : "start" } )", c, err));
  EXPECT_TRUE(c.policy == "quanta");
  EXPECT_NEAR(c.seconds, 0.0, 1e-12);
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"hog","on":true})", c, err));
  EXPECT_TRUE(c.cmd == "hog" && c.on);
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"hog","on":false})", c, err) && !c.on);
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"stop"})", c, err));
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"quit"})", c, err));

  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"hog"})", c, err));
  EXPECT_TRUE(!err.empty());
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"rm"})", c, err));
  EXPECT_TRUE(!quanta::parse_command("not json", c, err));
  EXPECT_TRUE(!quanta::parse_command("", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"start","x":{}})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"start","policy":"cpu"})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"start","seconds":-1})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"start","seconds":"5"})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"stop"} trailing)", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"stop","bogus":1})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"hog","on":1})", c, err));
  // net: link fault injector (all keys optional, 0 / false by default).
  EXPECT_TRUE(quanta::parse_command(
      R"({"cmd":"net","delay_ms":50,"jitter_ms":10,"drop":0.25,"cut":true})", c, err));
  EXPECT_TRUE(c.cmd == "net" && c.delay_ms == 50 && c.jitter_ms == 10 && c.drop == 0.25 && c.cut);
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"net"})", c, err));
  EXPECT_TRUE(c.delay_ms == 0 && c.jitter_ms == 0 && c.drop == 0 && !c.cut);
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"net","drop":1.5})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"net","delay_ms":-1})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"net","delay_ms":60001})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"net","cut":"yes"})", c, err));
  // policy: robot placement policy (baselines), "robot" required.
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"policy","robot":"local"})", c, err));
  EXPECT_TRUE(c.cmd == "policy" && c.robot_policy == "local");
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"policy","robot":"offload"})", c, err));
  EXPECT_TRUE(quanta::parse_command(R"({"cmd":"policy","robot":"quanta"})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"policy"})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"policy","robot":"gpu"})", c, err));
  EXPECT_TRUE(!quanta::parse_command(R"({"cmd":"policy","robot":1})", c, err));
}

void test_telemetry_aggregator() {
  using quanta::Target;
  using quanta::TaskSample;
  quanta::TelemetryAggregator agg;
  for (double l : {1.0, 2.0, 3.0, 10.0})
    agg.add({"blur", Target::Cpu, l, 2.0, l > 5.0, false, false, false});
  agg.add({"blur", Target::Cpu, 50.0, 2.0, false, true, false, false});  // probe
  agg.add({"blur", Target::Fallback, 0.0, 0.0, false, false, true, false});
  agg.add({"voxel", Target::Gpu, 4.0, 3.0, false, false, false, true});  // error
  const std::vector<TaskSample> w = agg.swap();
  EXPECT_TRUE(w.size() == 7);
  EXPECT_TRUE(agg.swap().empty());
  const auto stats = quanta::summarise(w);
  EXPECT_TRUE(stats.size() == 3);
  bool saw_cpu = false;
  for (const auto& g : stats) {
    if (g.workload == "blur" && g.target == Target::Cpu) {
      saw_cpu = true;
      EXPECT_TRUE(g.count == 4 && g.probes == 1 && g.misses == 1);
      EXPECT_NEAR(g.p50_ms, 2.0, 1e-12);
      EXPECT_NEAR(g.p95_ms, 3.0, 1e-12);  // nearest-rank index int(0.95 * 3) = 2
      EXPECT_NEAR(g.max_ms, 10.0, 1e-12);
      EXPECT_NEAR(g.predicted_mean_ms, 2.0, 1e-12);
    }
    if (g.target == Target::Fallback) EXPECT_TRUE(g.fallbacks == 1 && g.count == 0);
    if (g.workload == "voxel") EXPECT_TRUE(g.errors == 1 && g.count == 0);
  }
  EXPECT_TRUE(saw_cpu);

  std::thread a([&] { for (int i = 0; i < 10000; ++i) agg.add({"m", Target::Cpu, 1, 1, false, false, false, false}); });
  std::thread b([&] { for (int i = 0; i < 10000; ++i) agg.add({"m", Target::Gpu, 1, 1, false, false, false, false}); });
  a.join();
  b.join();
  EXPECT_TRUE(agg.swap().size() == 20000);
}

void test_hw_stats() {
  quanta::CpuMonitor cpu;
  quanta::GpuLoadMonitor gpu;
  std::this_thread::sleep_for(std::chrono::milliseconds(350));
  const double u = cpu.utilisation();
  EXPECT_TRUE(u >= 0.0 && u <= 1.0);
  const quanta::GpuStats g = gpu.stats();
  if (!quanta::cuda_is_available()) {
    EXPECT_TRUE(!g.known && g.load < 0.0 && g.temp_c < 0.0);
    return;
  }
  std::cout << "[INFO] hw: cpu " << u << " gpu load " << g.load << " temp " << g.temp_c
            << " C sm " << g.sm_clock_mhz << " MHz mem " << g.mem_used_mb << "/"
            << g.mem_total_mb << " MB throttle " << g.throttle.size() << "\n";
  EXPECT_TRUE(g.known);
  EXPECT_TRUE(g.load >= 0.0 && g.load <= 1.0);
  EXPECT_TRUE(g.temp_c > 0.0 && g.temp_c < 120.0);
  EXPECT_TRUE(g.sm_clock_mhz > 0.0);
  EXPECT_TRUE(g.mem_total_mb > g.mem_used_mb && g.mem_used_mb > 0.0);
}

// A fit file-free cost model: CPU wins at every size so the CPU-only path is deterministic.
void fill_test_model(quanta::sched::CostModel& m) {
  for (const char* w : {"blur", "voxel", "matmul"}) {
    quanta::sched::LinearFit f;
    f.alpha_ms = 0.1;
    f.beta_ms_per_unit = 1e-6;
    m.set_fit(w, quanta::Target::Cpu, f);
    f.alpha_ms = 0.5;
    m.set_fit(w, quanta::Target::Gpu, f);
  }
}

// Every line is one JSON object starting with {"type": (structure check, not a full parser).
bool all_event_lines(const std::string& text, int& lines) {
  std::istringstream in(text);
  std::string line;
  lines = 0;
  while (std::getline(in, line)) {
    ++lines;
    if (line.rfind("{\"type\":\"", 0) != 0 || line.back() != '}') return false;
    int depth = 0;
    bool in_str = false;
    for (size_t i = 0; i < line.size(); ++i) {
      const char c = line[i];
      if (in_str) {
        if (c == '\\') ++i;
        else if (c == '"') in_str = false;
      } else if (c == '"') in_str = true;
      else if (c == '{' || c == '[') ++depth;
      else if (c == '}' || c == ']') --depth;
      if (depth == 0 && i + 1 != line.size() && !in_str) return false;
    }
  }
  return lines > 0;
}

void test_demo_session() {
  quanta::Config cfg;
  quanta::sched::CostModel model;
  fill_test_model(model);
  quanta::GpuLoadMonitor mon;
  quanta::TelemetryAggregator agg;
  quanta::DemoSession s(cfg, model, "quanta", /*has_gpu=*/false, mon, &agg);
  for (int64_t f = 0; f < 10; ++f) s.step(f);
  EXPECT_TRUE(!s.set_hog(true));  // no GPU: refused
  s.finish();
  const quanta::DemoSummary sum = s.summary();
  EXPECT_TRUE(sum.tasks == 30);
  EXPECT_TRUE(sum.errors == 0 && sum.fallbacks == 0);
  EXPECT_TRUE(s.rows().size() == 30);
  const auto pl = s.latest_placements();
  EXPECT_TRUE(pl.size() == 3);
  for (const auto& p : pl) EXPECT_TRUE(!p.decision.candidates.empty() && p.size > 0);
  EXPECT_TRUE(s.workloads().size() == 3);
  EXPECT_TRUE(agg.swap().size() == 30);

  // Event emitter writes one parseable line per event.
  std::ostringstream out;
  quanta::EventEmitter em(out, cfg);
  em.hello(s.workloads_info(), false, "");
  em.state(true, "quanta", false, 1.5);
  quanta::GpuStats g;  // unknown -> nulls
  em.tick(&s, quanta::summarise({{"blur", quanta::Target::Cpu, 1, 1, false, false, false, false}}),
          66.7, g, 0.25);
  em.mode_changed("hog", true, "command");
  em.demo_summary("quanta", sum);
  em.error("bad \"thing\"\n");
  quanta::RobotSnapshot rs;
  rs.enabled = true;
  rs.connected = true;
  rs.name = "bot \"1\"";
  rs.has_decision = true;
  quanta::sched::TargetEstimate est;
  est.target = quanta::Target::Cpu;
  est.t_send_ms = std::numeric_limits<double>::infinity();  // unmeasured link -> null
  rs.decision.candidates.push_back(est);
  em.robot_stats(rs);
  em.net_stats(rs);
  em.robot_log("robot 'a' connected");
  int lines = 0;
  EXPECT_TRUE(all_event_lines(out.str(), lines));
  // hello, state, hw_stats, placement, task_stats, model, mode, summary, error, robot, net, log
  EXPECT_TRUE(lines == 12);
  EXPECT_TRUE(out.str().find("\"gpu_temp_c\":null") != std::string::npos);
  EXPECT_TRUE(out.str().find("\"protocol\":3") != std::string::npos);
  EXPECT_TRUE(out.str().find("\"policy\":\"quanta\"") != std::string::npos);
  EXPECT_TRUE(out.str().find("\"robot_port\":0") != std::string::npos);
  EXPECT_TRUE(out.str().find("\"t_send_ms\":null") != std::string::npos);
  EXPECT_TRUE(count_type(out.str(), "robot_stats") == 1 && count_type(out.str(), "net_stats") == 1);
  if (lines != 12) std::cerr << out.str();
}

size_t count_type(const std::string& text, const std::string& type) {
  size_t n = 0, pos = 0;
  const std::string needle = "{\"type\":\"" + type + "\"";
  while ((pos = text.find(needle, pos)) != std::string::npos) {
    ++n;
    pos += needle.size();
  }
  return n;
}

void test_live_controller() {
  quanta::Config cfg;
  quanta::sched::CostModel model;
  fill_test_model(model);
  quanta::GpuLoadMonitor mon;
  std::ostringstream out;
  quanta::EventEmitter em(out, cfg);
  {
    quanta::LiveController ctl(cfg, model, /*has_gpu=*/false, mon, em);
    quanta::Command c;
    c.cmd = "stop";
    ctl.handle(c);  // nothing running -> error
    EXPECT_TRUE(count_type(out.str(), "error") == 1);
    c.cmd = "start";
    c.policy = "gpu";
    ctl.handle(c);  // no GPU -> error
    EXPECT_TRUE(count_type(out.str(), "error") == 2 && !ctl.running());
    c.policy = "quanta";
    ctl.handle(c);
    EXPECT_TRUE(ctl.running());
    EXPECT_TRUE(count_type(out.str(), "mode_changed") == 1);
    ctl.handle(c);  // already running -> error
    EXPECT_TRUE(count_type(out.str(), "error") == 3);
    c.cmd = "hog";
    c.on = true;
    ctl.handle(c);  // no GPU -> error
    EXPECT_TRUE(count_type(out.str(), "error") == 4);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    ctl.tick(quanta::GpuStats{}, 0.5);
    EXPECT_TRUE(count_type(out.str(), "placement") == 1);
    c.cmd = "stop";
    ctl.handle(c);
    EXPECT_TRUE(!ctl.running());
    EXPECT_TRUE(count_type(out.str(), "demo_summary") == 1);
    ctl.tick(quanta::GpuStats{}, 0.5);  // idle: hw_stats only
    EXPECT_TRUE(count_type(out.str(), "placement") == 1);
    EXPECT_TRUE(count_type(out.str(), "hw_stats") == 2);

    // seconds > 0 stops on its own (noticed by the next tick).
    c.cmd = "start";
    c.seconds = 0.2;
    ctl.handle(c);
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    ctl.tick(quanta::GpuStats{}, 0.5);
    EXPECT_TRUE(!ctl.running());
    EXPECT_TRUE(count_type(out.str(), "demo_summary") == 2);
    c.seconds = 0.0;
    ctl.handle(c);  // left running: the destructor must stop it cleanly
  }
  int lines = 0;
  EXPECT_TRUE(all_event_lines(out.str(), lines));
  EXPECT_TRUE(count_type(out.str(), "demo_summary") == 3);
}

void test_run_live_pipe() {
  quanta::Config cfg;
  std::istringstream in("{\"cmd\":\"start\"}\r\nnot json\n\n{\"cmd\":\"quit\"}\n");
  std::ostringstream out;
  const int rc = quanta::run_live(cfg, "bench/results/fits.json", in, out);
  if (rc != 0) {
    std::cout << "[INFO] run_live skipped checks: no bench/results/fits.json (rc " << rc << ")\n";
    return;
  }
  int lines = 0;
  EXPECT_TRUE(all_event_lines(out.str(), lines));
  EXPECT_TRUE(out.str().rfind("{\"type\":\"hello\"", 0) == 0);
  EXPECT_TRUE(count_type(out.str(), "error") == 1);  // "not json"
  EXPECT_TRUE(count_type(out.str(), "demo_summary") == 1);  // quit stops the demo

  // Robot link on: hello names the port, `net` is accepted; without it `net` is an error.
  std::istringstream in2("{\"cmd\":\"net\",\"delay_ms\":40}\n{\"cmd\":\"quit\"}\n");
  std::ostringstream out2;
  quanta::LiveOptions opt;
  opt.robot_port = 17881;
  opt.robot_host = "127.0.0.1";
  EXPECT_TRUE(quanta::run_live(cfg, "bench/results/fits.json", in2, out2, opt) == 0);
  EXPECT_TRUE(out2.str().find("\"robot_port\":17881") != std::string::npos);
  EXPECT_TRUE(count_type(out2.str(), "error") == 0);
  EXPECT_TRUE(out2.str().find("\"what\":\"net\"") != std::string::npos);
  std::istringstream in3("{\"cmd\":\"net\",\"cut\":true}\n");
  std::ostringstream out3;
  quanta::run_live(cfg, "bench/results/fits.json", in3, out3);
  EXPECT_TRUE(count_type(out3.str(), "error") == 1);
}

}  // namespace

void run_dashboard_tests() {
  test_live_controller();
  test_run_live_pipe();
  test_demo_session();
  test_hw_stats();
  test_telemetry_aggregator();
  test_json_writer();
  test_parse_command();
}
