// JSON reader (JVal, JParse) and writer (JsonWriter, JWrite).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace lhsync {

// A parsed JSON value. Object members keep their file order; get() returns the first member of a name.
struct JVal {
  enum Type { Null, Bool, Num, Str, Arr, Obj } t = Null;
  double n = 0;
  bool b = false;
  std::string s;
  std::vector<JVal> a;
  std::vector<std::pair<std::string, JVal>> o;

  const JVal *get(const char *k) const {
    if (t != Obj) return nullptr;
    for (auto &kv : o)
      if (kv.first == k) return &kv.second;
    return nullptr;
  }
  double num(double def = 0) const { return t == Num ? n : def; }
  // Elements of an array as numbers (non-numbers give 0); empty for a non-array.
  std::vector<double> nums() const {
    std::vector<double> v;
    if (t == Arr)
      for (auto &e : a) v.push_back(e.num());
    return v;
  }
};

// Reader. Accepts nesting up to depth 64.
class JParser {
 public:
  JParser(const char *p, size_t n) : b_(p), p_(p), e_(p + n) {}
  bool Parse(JVal &v);
  // Bytes consumed when Parse returned; on failure the offset where reading stopped.
  size_t Offset() const { return (size_t)(p_ - b_); }

 private:
  const char *b_, *p_, *e_;
  void Ws();
  bool Lit(const char *w);
  bool String(std::string &s);
  bool Value(JVal &v, int depth);
};

bool JParse(const std::string &text, JVal &v);
// As JParse; on failure *error_line is the 1-based line where reading stopped.
bool JParse(const std::string &text, JVal &v, int *error_line);

// Writer. Doubles are written as JNumber writes them; non-finite doubles as null.
class JsonWriter {
 public:
  explicit JsonWriter(int indent = 0) : indent_(indent) {}

  JsonWriter &BeginObject();
  JsonWriter &EndObject();
  JsonWriter &BeginArray();
  JsonWriter &EndArray();
  JsonWriter &Key(const std::string &k);
  JsonWriter &Num(double v);
  JsonWriter &Int(int64_t v);
  JsonWriter &Bool(bool v);
  JsonWriter &Null();
  JsonWriter &Str(const std::string &v);
  JsonWriter &Value(const JVal &v);

  const std::string &str() const { return out_; }

 private:
  struct Level {
    bool object;
    bool empty;
  };
  void BeforeValue();
  void Newline(size_t depth);
  void Close(char c);
  int indent_;
  std::string out_;
  std::vector<Level> stack_;
  bool after_key_ = false;
};

// Text of v; indent as in JsonWriter.
std::string JWrite(const JVal &v, int indent = 0);
// Text of a double: the first of printf %.15g, %.16g, %.17g that strtod reads back to the same value ("null" for a
// non-finite value).
std::string JNumber(double v);
// v as a JSON string literal with quotes; ", \ and bytes below 0x20 escaped.
std::string JQuote(const std::string &v);

}  // namespace lhsync
