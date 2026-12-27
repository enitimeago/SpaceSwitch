#include "hosts/monado/runtime_manifest.h"

#include <limits.h>
#include <stdlib.h>

#include <cctype>

#include "core/util/json.h"
#include "core/util/strings.h"

namespace lhsync {
namespace monado {

namespace {

std::string RealPath(const std::string &p) {
  char buf[PATH_MAX];
  if (realpath(p.c_str(), buf)) return buf;
  return "";
}

const JVal *RuntimeObject(const std::string &text, JVal &root) {
  if (!JParse(text, root)) return nullptr;
  const JVal *r = root.get("runtime");
  return r && r->t == JVal::Obj ? r : nullptr;
}

}  // namespace

std::vector<std::string> RuntimeManifestCandidates(const EnvFn &env) {
  std::vector<std::string> out;
  const char *e = env("XR_RUNTIME_JSON");
  if (e && *e) out.push_back(e);
  const char *x = env("XDG_CONFIG_HOME");
  const char *h = env("HOME");
  if (x && *x) out.push_back(std::string(x) + "/openxr/1/active_runtime.json");
  else if (h && *h) out.push_back(std::string(h) + "/.config/openxr/1/active_runtime.json");
  const char *d = env("XDG_CONFIG_DIRS");
  for (const std::string &dir : Split(d && *d ? d : "/etc/xdg", ':'))
    if (!dir.empty()) out.push_back(dir + "/openxr/1/active_runtime.json");
  out.push_back("/etc/openxr/1/active_runtime.json");
  return out;
}

std::string FindRuntimeManifest(const EnvFn &env, const std::function<bool(const std::string &)> &readable) {
  for (const std::string &p : RuntimeManifestCandidates(env))
    if (readable(p)) return p;
  return "";
}

std::string LibMonadoPath(const std::string &manifest_path, const std::string &manifest_text) {
  JVal root;
  const JVal *r = RuntimeObject(manifest_text, root);
  if (!r) return "";
  const JVal *p = r->get("MND_libmonado_path");
  if (!p || p->t != JVal::Str || p->s.empty()) return "";
  std::string s = p->s;
  if (s[0] == '/') return s;
  std::string real = RealPath(manifest_path);
  std::string m = real.empty() ? manifest_path : real;
  size_t slash = m.rfind('/');
  std::string joined = (slash == std::string::npos ? std::string() : m.substr(0, slash + 1)) + s;
  std::string resolved = RealPath(joined);
  return resolved.empty() ? joined : resolved;
}

std::string RuntimeName(const std::string &manifest_text) {
  JVal root;
  const JVal *r = RuntimeObject(manifest_text, root);
  if (!r) return "";
  const JVal *n = r->get("name");
  return n && n->t == JVal::Str ? n->s : "";
}

std::string StreamerId(const std::vector<std::string> &texts) {
  for (const std::string &t : texts) {
    std::string low;
    for (char c : t) low += (char)std::tolower((unsigned char)c);
    if (low.find("wivrn") != std::string::npos) return "wivrn";
  }
  return "monado";
}

}  // namespace monado
}  // namespace lhsync
