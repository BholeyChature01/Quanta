#include "quanta/telemetry/json_line.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

namespace quanta {

void JsonWriter::sep() {
  if (after_key_) {
    after_key_ = false;
    return;
  }
  if (!first_.empty()) {
    if (!first_.back()) out_ += ',';
    first_.back() = false;
  }
}

JsonWriter& JsonWriter::begin_object() {
  sep();
  out_ += '{';
  first_.push_back(true);
  return *this;
}
JsonWriter& JsonWriter::end_object() {
  out_ += '}';
  first_.pop_back();
  return *this;
}
JsonWriter& JsonWriter::begin_array() {
  sep();
  out_ += '[';
  first_.push_back(true);
  return *this;
}
JsonWriter& JsonWriter::end_array() {
  out_ += ']';
  first_.pop_back();
  return *this;
}
JsonWriter& JsonWriter::key(const char* k) {
  sep();
  put_string(k);
  out_ += ':';
  after_key_ = true;
  return *this;
}
JsonWriter& JsonWriter::value(double v) {
  if (!std::isfinite(v)) return null();
  sep();
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.12g", v);  // 12 digits: ms timestamps stay exact for days
  out_ += buf;
  return *this;
}
JsonWriter& JsonWriter::value(int64_t v) {
  sep();
  out_ += std::to_string(v);
  return *this;
}
JsonWriter& JsonWriter::value(bool v) {
  sep();
  out_ += v ? "true" : "false";
  return *this;
}
JsonWriter& JsonWriter::value(const std::string& v) {
  sep();
  put_string(v);
  return *this;
}
JsonWriter& JsonWriter::null() {
  sep();
  out_ += "null";
  return *this;
}

void JsonWriter::put_string(const std::string& s) {
  out_ += '"';
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    if (c == '"') out_ += "\\\"";
    else if (c == '\\') out_ += "\\\\";
    else if (c == '\n') out_ += "\\n";
    else if (c == '\r') out_ += "\\r";
    else if (c == '\t') out_ += "\\t";
    else if (c < 0x20) {
      char buf[8];
      std::snprintf(buf, sizeof buf, "\\u%04x", c);
      out_ += buf;
    } else {
      out_ += ch;
    }
  }
  out_ += '"';
}

namespace {

// A scalar from a flat command object.
struct Scalar {
  enum Kind { Str, Num, Bool } kind = Str;
  std::string s;
  double n = 0.0;
  bool b = false;
};

class Reader {
 public:
  explicit Reader(const std::string& s) : s_(s) {}

  bool object(std::map<std::string, Scalar>& out, std::string& err) {
    ws();
    if (!eat('{')) return fail(err, "expected '{'");
    ws();
    if (eat('}')) return end(err);
    while (true) {
      std::string k;
      ws();
      if (!string(k)) return fail(err, "expected string key");
      ws();
      if (!eat(':')) return fail(err, "expected ':'");
      ws();
      Scalar v;
      if (!scalar(v)) return fail(err, "values must be strings, numbers or booleans");
      if (out.count(k)) return fail(err, "duplicate key '" + k + "'");
      out[k] = v;
      ws();
      if (eat(',')) continue;
      if (eat('}')) return end(err);
      return fail(err, "expected ',' or '}'");
    }
  }

 private:
  bool end(std::string& err) {
    ws();
    return i_ == s_.size() ? true : fail(err, "trailing characters");
  }
  static bool fail(std::string& err, const std::string& m) {
    err = m;
    return false;
  }
  void ws() {
    while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n'))
      ++i_;
  }
  bool eat(char c) {
    if (i_ < s_.size() && s_[i_] == c) {
      ++i_;
      return true;
    }
    return false;
  }
  bool string(std::string& out) {
    if (!eat('"')) return false;
    while (i_ < s_.size()) {
      const char c = s_[i_++];
      if (c == '"') return true;
      if (c == '\\') {
        if (i_ >= s_.size()) return false;
        const char e = s_[i_++];
        switch (e) {
          case '"': out += '"'; break;
          case '\\': out += '\\'; break;
          case '/': out += '/'; break;
          case 'n': out += '\n'; break;
          case 't': out += '\t'; break;
          case 'r': out += '\r'; break;
          default: return false;  // \u and others: never needed by commands
        }
      } else if (static_cast<unsigned char>(c) < 0x20) {
        return false;
      } else {
        out += c;
      }
    }
    return false;
  }
  bool literal(const char* w) {
    size_t j = 0;
    while (w[j] && i_ + j < s_.size() && s_[i_ + j] == w[j]) ++j;
    if (w[j]) return false;
    i_ += j;
    return true;
  }
  bool scalar(Scalar& v) {
    if (i_ >= s_.size()) return false;
    if (s_[i_] == '"') {
      v.kind = Scalar::Str;
      return string(v.s);
    }
    if (literal("true")) {
      v.kind = Scalar::Bool;
      v.b = true;
      return true;
    }
    if (literal("false")) {
      v.kind = Scalar::Bool;
      v.b = false;
      return true;
    }
    const char* begin = s_.c_str() + i_;
    char* endp = nullptr;
    v.n = std::strtod(begin, &endp);
    if (endp == begin || !std::isfinite(v.n)) return false;
    v.kind = Scalar::Num;
    i_ += static_cast<size_t>(endp - begin);
    return true;
  }

  const std::string& s_;
  size_t i_ = 0;
};

}  // namespace

bool parse_command(const std::string& line, Command& out, std::string& err) {
  std::map<std::string, Scalar> kv;
  if (!Reader(line).object(kv, err)) return false;
  auto it = kv.find("cmd");
  if (it == kv.end() || it->second.kind != Scalar::Str) {
    err = "missing string 'cmd'";
    return false;
  }
  Command c;
  c.cmd = it->second.s;
  kv.erase(it);
  auto take = [&kv](const char* k) -> const Scalar* {
    auto f = kv.find(k);
    return f == kv.end() ? nullptr : &f->second;
  };
  if (c.cmd == "start") {
    if (const Scalar* p = take("policy")) {
      if (p->kind != Scalar::Str || (p->s != "quanta" && p->s != "gpu")) {
        err = "policy must be \"quanta\" or \"gpu\"";
        return false;
      }
      c.policy = p->s;
      kv.erase("policy");
    }
    if (const Scalar* s = take("seconds")) {
      if (s->kind != Scalar::Num || s->n < 0.0) {
        err = "seconds must be a number >= 0";
        return false;
      }
      c.seconds = s->n;
      kv.erase("seconds");
    }
  } else if (c.cmd == "hog") {
    const Scalar* o = take("on");
    if (!o || o->kind != Scalar::Bool) {
      err = "hog needs boolean 'on'";
      return false;
    }
    c.on = o->b;
    kv.erase("on");
  } else if (c.cmd == "net") {
    struct Range {
      const char* key;
      double* dst;
      double max;
    };
    for (const Range& r : {Range{"delay_ms", &c.delay_ms, 60000.0},
                           Range{"jitter_ms", &c.jitter_ms, 60000.0}, Range{"drop", &c.drop, 1.0}}) {
      if (const Scalar* v = take(r.key)) {
        if (v->kind != Scalar::Num || !(v->n >= 0.0 && v->n <= r.max)) {
          err = std::string(r.key) + " must be a number in [0, " +
                (r.max == 1.0 ? "1" : "60000") + "]";
          return false;
        }
        *r.dst = v->n;
        kv.erase(r.key);
      }
    }
    if (const Scalar* v = take("cut")) {
      if (v->kind != Scalar::Bool) {
        err = "cut must be a boolean";
        return false;
      }
      c.cut = v->b;
      kv.erase("cut");
    }
  } else if (c.cmd == "policy") {
    const Scalar* v = take("robot");
    if (!v || v->kind != Scalar::Str ||
        (v->s != "quanta" && v->s != "local" && v->s != "offload")) {
      err = "policy needs robot: \"quanta\" | \"local\" | \"offload\"";
      return false;
    }
    c.robot_policy = v->s;
    kv.erase("robot");
  } else if (c.cmd != "stop" && c.cmd != "quit") {
    err = "unknown cmd '" + c.cmd + "'";
    return false;
  }
  if (!kv.empty()) {
    err = "unexpected key '" + kv.begin()->first + "'";
    return false;
  }
  out = c;
  return true;
}

}  // namespace quanta
