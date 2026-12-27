#include "core/util/json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lhsync {

bool JParser::Parse(JVal &v) {
  if (!Value(v, 0)) return false;
  Ws();
  return p_ == e_;
}

void JParser::Ws() {
  while (p_ < e_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) p_++;
}

bool JParser::Lit(const char *w) {
  size_t n = strlen(w);
  if ((size_t)(e_ - p_) < n || memcmp(p_, w, n)) return false;
  p_ += n;
  return true;
}

bool JParser::String(std::string &s) {
  if (p_ >= e_ || *p_ != '"') return false;
  p_++;
  while (p_ < e_ && *p_ != '"') {
    char c = *p_++;
    if (c != '\\') { s += c; continue; }
    if (p_ >= e_) return false;
    c = *p_++;
    switch (c) {
      case 'n': s += '\n'; break;
      case 't': s += '\t'; break;
      case 'r': s += '\r'; break;
      case 'b': s += '\b'; break;
      case 'f': s += '\f'; break;
      case 'u': {
        if (e_ - p_ < 4) return false;
        unsigned u = (unsigned)strtoul(std::string(p_, 4).c_str(), nullptr, 16);
        p_ += 4;
        if (u < 0x80) s += (char)u;
        else if (u < 0x800) { s += (char)(0xC0 | (u >> 6)); s += (char)(0x80 | (u & 63)); }
        else { s += (char)(0xE0 | (u >> 12)); s += (char)(0x80 | ((u >> 6) & 63)); s += (char)(0x80 | (u & 63)); }
        break;
      }
      default: s += c;
    }
  }
  if (p_ >= e_) return false;
  p_++;
  return true;
}

bool JParser::Value(JVal &v, int depth) {
  if (depth > 64) return false;
  Ws();
  if (p_ >= e_) return false;
  char c = *p_;
  if (c == '{') {
    v.t = JVal::Obj;
    p_++;
    Ws();
    if (p_ < e_ && *p_ == '}') { p_++; return true; }
    for (;;) {
      Ws();
      std::string k;
      if (!String(k)) return false;
      Ws();
      if (p_ >= e_ || *p_++ != ':') return false;
      v.o.emplace_back(std::move(k), JVal());
      if (!Value(v.o.back().second, depth + 1)) return false;
      Ws();
      if (p_ < e_ && *p_ == ',') { p_++; continue; }
      if (p_ < e_ && *p_ == '}') { p_++; return true; }
      return false;
    }
  }
  if (c == '[') {
    v.t = JVal::Arr;
    p_++;
    Ws();
    if (p_ < e_ && *p_ == ']') { p_++; return true; }
    for (;;) {
      v.a.emplace_back();
      if (!Value(v.a.back(), depth + 1)) return false;
      Ws();
      if (p_ < e_ && *p_ == ',') { p_++; continue; }
      if (p_ < e_ && *p_ == ']') { p_++; return true; }
      return false;
    }
  }
  if (c == '"') { v.t = JVal::Str; return String(v.s); }
  if (Lit("true")) { v.t = JVal::Bool; v.b = true; return true; }
  if (Lit("false")) { v.t = JVal::Bool; return true; }
  if (Lit("null")) return true;
  // strchr also matches the terminating NUL: a NUL byte joins the run and ends the text strtod reads.
  char tmp[64];
  size_t n = 0;
  while (p_ < e_ && n < sizeof tmp - 1 && strchr("+-0123456789.eE", *p_)) tmp[n++] = *p_++;
  if (!n) return false;
  tmp[n] = 0;
  v.t = JVal::Num;
  v.n = strtod(tmp, nullptr);
  return true;
}

bool JParse(const std::string &text, JVal &v) { return JParser(text.data(), text.size()).Parse(v); }

bool JParse(const std::string &text, JVal &v, int *error_line) {
  JParser p(text.data(), text.size());
  if (p.Parse(v)) return true;
  if (error_line) {
    size_t end = p.Offset();
    int line = 1;
    for (size_t i = 0; i < end && i < text.size(); i++)
      if (text[i] == '\n') line++;
    *error_line = line;
  }
  return false;
}

std::string JNumber(double v) {
  if (!std::isfinite(v)) return "null";
  char buf[64];
  for (const char *fmt : {"%.15g", "%.16g"}) {
    snprintf(buf, sizeof buf, fmt, v);
    if (strtod(buf, nullptr) == v) return buf;
  }
  snprintf(buf, sizeof buf, "%.17g", v);
  return buf;
}

std::string JQuote(const std::string &v) {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(v.size() + 2);
  out += '"';
  for (char ch : v) {
    unsigned char c = (unsigned char)ch;
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': out += "\\r"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      default:
        if (c < 0x20) {
          out += "\\u00";
          out += kHex[c >> 4];
          out += kHex[c & 15];
        } else {
          out += ch;
        }
    }
  }
  out += '"';
  return out;
}

void JsonWriter::Newline(size_t depth) {
  if (indent_ <= 0) return;
  out_ += '\n';
  out_.append(depth * (size_t)indent_, ' ');
}

void JsonWriter::BeforeValue() {
  if (after_key_) {
    after_key_ = false;
    return;
  }
  if (stack_.empty()) return;
  Level &l = stack_.back();
  if (!l.empty) out_ += ',';
  l.empty = false;
  Newline(stack_.size());
}

void JsonWriter::Close(char c) {
  if (stack_.empty()) return;
  bool empty = stack_.back().empty;
  stack_.pop_back();
  if (!empty) Newline(stack_.size());
  out_ += c;
}

JsonWriter &JsonWriter::BeginObject() {
  BeforeValue();
  out_ += '{';
  stack_.push_back({true, true});
  return *this;
}

JsonWriter &JsonWriter::EndObject() {
  Close('}');
  return *this;
}

JsonWriter &JsonWriter::BeginArray() {
  BeforeValue();
  out_ += '[';
  stack_.push_back({false, true});
  return *this;
}

JsonWriter &JsonWriter::EndArray() {
  Close(']');
  return *this;
}

JsonWriter &JsonWriter::Key(const std::string &k) {
  BeforeValue();
  out_ += JQuote(k);
  out_ += indent_ > 0 ? ": " : ":";
  after_key_ = true;
  return *this;
}

JsonWriter &JsonWriter::Num(double v) {
  BeforeValue();
  out_ += JNumber(v);
  return *this;
}

JsonWriter &JsonWriter::Int(int64_t v) {
  BeforeValue();
  char buf[32];
  auto r = std::to_chars(buf, buf + sizeof buf, v);
  out_.append(buf, r.ptr);
  return *this;
}

JsonWriter &JsonWriter::Bool(bool v) {
  BeforeValue();
  out_ += v ? "true" : "false";
  return *this;
}

JsonWriter &JsonWriter::Null() {
  BeforeValue();
  out_ += "null";
  return *this;
}

JsonWriter &JsonWriter::Str(const std::string &v) {
  BeforeValue();
  out_ += JQuote(v);
  return *this;
}

JsonWriter &JsonWriter::Value(const JVal &v) {
  switch (v.t) {
    case JVal::Null: return Null();
    case JVal::Bool: return Bool(v.b);
    case JVal::Num: return Num(v.n);
    case JVal::Str: return Str(v.s);
    case JVal::Arr:
      BeginArray();
      for (auto &e : v.a) Value(e);
      return EndArray();
    case JVal::Obj:
      BeginObject();
      for (auto &kv : v.o) {
        Key(kv.first);
        Value(kv.second);
      }
      return EndObject();
  }
  return *this;
}

std::string JWrite(const JVal &v, int indent) {
  JsonWriter w(indent);
  w.Value(v);
  return w.str();
}

}  // namespace lhsync
