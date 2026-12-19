#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace quanta {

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
  std::vector<bool> first_;
  bool after_key_ = false;
};

struct Command {
  std::string cmd;
  std::string policy = "quanta";
  double seconds = 0.0;
  bool on = false;
  double delay_ms = 0.0;
  double jitter_ms = 0.0;
  double drop = 0.0;
  bool cut = false;
  std::string robot_policy;
};

bool parse_command(const std::string& line, Command& out, std::string& err);

}
