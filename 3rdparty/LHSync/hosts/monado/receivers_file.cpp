#include "hosts/monado/receivers_file.h"

#include "core/util/files.h"
#include "core/util/json.h"

namespace lhsync {
namespace monado {

std::map<std::string, std::string> ReadReceiversFile(const std::string &path) {
  std::map<std::string, std::string> out;
  std::string text;
  JVal v;
  if (path.empty() || !ReadFile(path, text) || !JParse(text, v) || v.t != JVal::Obj) return out;
  for (const auto &kv : v.o)
    if (kv.second.t == JVal::Str) out[kv.first] = kv.second.s;
  return out;
}

}  // namespace monado
}  // namespace lhsync
