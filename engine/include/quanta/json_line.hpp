#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace quanta {

/// Builds one compact JSON value (engine -> Node event lines, protocol/PROTOCOL.md).
/// Commas are inserted automatically; non-finite numbers are written as null.
class JsonWriter {
 public:
  JsonWriter& begin_object();
  JsonWriter& end_object();
  JsonWriter& begin_array();
  JsonWriter& end_array();
  JsonWriter& key(const char* k);
  JsonWriter& value(double v);
  JsonWriter& value(int64_t v);
  JsonWriter& value(bool v);
  JsonWriter& value(const std::string& v);
  JsonWriter& value(const char* v) { return value(std::string(v)); }
  JsonWriter& null();
  const std::string& str() const { return out_; }

 private:
  void sep();
  void put_string(const std::string& s);
  std::string out_;
  std::vector<bool> first_;  // per open container: no element written yet
  bool after_key_ = false;
};

/// One command from Node on the engine's stdin (protocol/PROTOCOL.md).
struct Command {
  std::string cmd;                 // start | stop | hog | net | policy | quit
  std::string policy = "quanta";   // start: quanta | gpu
  double seconds = 0.0;            // start: 0 = run until stop
  bool on = false;                 // hog
  double delay_ms = 0.0;           // net: added one-way delay, 0..60000
  double jitter_ms = 0.0;          // net: + uniform [0, jitter], 0..60000
  double drop = 0.0;               // net: loss probability, 0..1
  bool cut = false;                // net: link down
  std::string robot_policy;        // policy: quanta | local | offload (robot placement)
};

/// Parses one command line: a flat JSON object with string/number/bool values only and no keys
/// besides those of its command. Returns false with `err` set for anything else.
bool parse_command(const std::string& line, Command& out, std::string& err);

}  // namespace quanta
