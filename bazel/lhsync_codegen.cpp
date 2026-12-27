// SPDX-License-Identifier: AGPL-3.0-only
// Writes the files LHSync's CMake build generates (cmake/version.h.in, headsets/CMakeLists.txt and
// tests/unit/core_rig/CMakeLists.txt), for the lhsync_generated rule in lhsync.bzl.
//
//   lhsync_codegen version <out> <VERSION>
//   lhsync_codegen manifests <out> <headsets/<id>/headset.json>...
//   lhsync_codegen rigs <out> <headsets/<id>/rig.cpp>...
//   lhsync_codegen payloads <out> <headsets/<id>/tests/payload.json>...
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

[[noreturn]] void Fail(const std::string& why) {
  std::cerr << "lhsync_codegen: " << why << "\n";
  std::exit(1);
}

std::string Read(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) Fail("cannot read " + path);
  std::ostringstream text;
  text << file.rdbuf();
  return text.str();
}

// The path from "headsets/" on.
std::string FromHeadsets(const std::string& path) {
  const auto at = path.rfind("headsets/");
  if (at == std::string::npos) Fail("not under headsets/: " + path);
  return path.substr(at);
}

// "frame" for .../headsets/frame/rig.cpp.
std::string Id(const std::string& path) {
  const std::string rest = FromHeadsets(path).substr(9);
  return rest.substr(0, rest.find('/'));
}

std::string Version(const std::string& path) {
  std::string version = Read(path);
  version.erase(version.find_last_not_of(" \t\r\n") + 1);
  int major = 0, minor = 0, patch = 0;
  if (std::sscanf(version.c_str(), "%d.%d.%d", &major, &minor, &patch) != 3) Fail("bad version in " + path);
  std::ostringstream out;
  out << "#pragma once\n\n#define LHSYNC_VERSION \"" << version << "\"\n#define LHSYNC_VERSION_MAJOR " << major
      << "\n#define LHSYNC_VERSION_MINOR " << minor << "\n#define LHSYNC_VERSION_PATCH " << patch << "\n";
  return out.str();
}

std::string Manifests(const std::vector<std::string>& paths) {
  std::ostringstream out;
  out << "#include <cstddef>\n\n#include \"core/rig/registry.h\"\n\nnamespace lhsync {\nnamespace {\n\n"
         "const HeadsetManifest kManifests[] = {\n";
  for (const auto& path : paths) {
    const std::string json = Read(path);
    if (json.find(")lhsync_json\"") != std::string::npos) Fail(path + " holds the raw string delimiter");
    out << "    {\"" << Id(path) << "\", R\"lhsync_json(" << json << ")lhsync_json\"},\n";
  }
  out << "    {nullptr, nullptr},\n};\n\n}  // namespace\n\n"
         "const HeadsetManifest *HeadsetManifests(size_t *count) {\n  *count = "
      << paths.size() << ";\n  return kManifests;\n}\n\n}  // namespace lhsync\n";
  return out.str();
}

std::string Rigs(const std::vector<std::string>& paths) {
  std::ostringstream out;
  out << "#include <cstddef>\n\n#include \"core/rig/registry.h\"\n\n";
  for (const auto& path : paths) out << "extern const lhsync::RigParser kRig_" << Id(path) << ";\n";
  out << "\nnamespace lhsync {\nnamespace {\n\nconst RigParser *const kParsers[] = {\n";
  for (const auto& path : paths) out << "    &kRig_" << Id(path) << ",\n";
  out << "    nullptr,\n};\n\n}  // namespace\n\nconst RigParser *const *RigParsers(size_t *count) {\n  *count = "
      << paths.size() << ";\n  return kParsers;\n}\n\n}  // namespace lhsync\n";
  return out.str();
}

// Relative paths: the tests run in LHSync's root (lhsync_test_main.cpp).
std::string Payloads(const std::vector<std::string>& paths) {
  std::ostringstream out;
  for (const auto& path : paths) out << "{\"" << Id(path) << "\", \"" << FromHeadsets(path) << "\"},\n";
  return out.str();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 4) Fail("usage: lhsync_codegen <version|manifests|rigs|payloads> <out> <file>...");
  const std::string kind = argv[1];
  const std::vector<std::string> files(argv + 3, argv + argc);
  std::string text;
  if (kind == "version") text = Version(files.front());
  else if (kind == "manifests") text = Manifests(files);
  else if (kind == "rigs") text = Rigs(files);
  else if (kind == "payloads") text = Payloads(files);
  else Fail("unknown kind " + kind);
  std::ofstream out(argv[2], std::ios::binary);
  out << text;
  out.close();
  if (!out) Fail(std::string("cannot write ") + argv[2]);
  return 0;
}
