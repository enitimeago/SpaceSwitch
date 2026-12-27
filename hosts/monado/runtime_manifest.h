// The active OpenXR runtime manifest and the libmonado path it names.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace lhsync {
namespace monado {

// Reads an environment variable; nullptr when unset.
using EnvFn = std::function<const char *(const char *)>;

// Manifest paths in lookup order: $XR_RUNTIME_JSON when set and not empty;
// $XDG_CONFIG_HOME/openxr/1/active_runtime.json, else $HOME/.config/openxr/1/active_runtime.json;
// openxr/1/active_runtime.json in each folder of $XDG_CONFIG_DIRS (default /etc/xdg), then in /etc.
std::vector<std::string> RuntimeManifestCandidates(const EnvFn &env);

// The first candidate that readable() accepts; "" when none.
std::string FindRuntimeManifest(const EnvFn &env, const std::function<bool(const std::string &)> &readable);

// runtime.MND_libmonado_path of the manifest text.
std::string LibMonadoPath(const std::string &manifest_path, const std::string &manifest_text);

// runtime.name of the manifest text; "" when absent.
std::string RuntimeName(const std::string &manifest_text);

// Streamer id: "wivrn" when any of the texts holds "wivrn" (any case), else "monado".
std::string StreamerId(const std::vector<std::string> &texts);

}  // namespace monado
}  // namespace lhsync
