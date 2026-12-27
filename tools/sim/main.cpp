// lhsync_sim: runs a simulator scenario through the engine.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "tools/sim/scenario.h"
#include "tools/sim/sim.h"

namespace {

int Usage() {
  fprintf(stderr,
          "usage: lhsync_sim --scenario <s.json> [--out <r.lhrec>] [--truth <t.json>] [--metrics <m.json>]"
          " [--seed <n>] [--xf <file>] [--digest <file>]\n");
  return 2;
}

bool ReadFile(const std::string &path, std::string &text) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  text = ss.str();
  return true;
}

std::string Folder(const std::string &path) {
  size_t i = path.find_last_of("/\\");
  return i == std::string::npos ? std::string() : path.substr(0, i + 1);
}

bool Absolute(const std::string &p) {
  return (!p.empty() && (p[0] == '/' || p[0] == '\\')) || (p.size() > 1 && p[1] == ':');
}

}  // namespace

int main(int argc, char **argv) {
  std::string scenario_path, out, truth, metrics, xf, digest;
  bool has_seed = false;
  unsigned long long seed = 0;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if (i + 1 >= argc) return Usage();
    if (a == "--scenario") scenario_path = argv[++i];
    else if (a == "--out") out = argv[++i];
    else if (a == "--truth") truth = argv[++i];
    else if (a == "--xf") xf = argv[++i];
    else if (a == "--metrics") metrics = argv[++i];
    else if (a == "--digest") digest = argv[++i];
    else if (a == "--seed") {
      char *e = nullptr;
      seed = std::strtoull(argv[++i], &e, 10);
      if (!e || *e) return Usage();
      has_seed = true;
    } else return Usage();
  }
  if (scenario_path.empty()) return Usage();
  std::string text, error;
  if (!ReadFile(scenario_path, text)) {
    fprintf(stderr, "cannot read %s\n", scenario_path.c_str());
    return 1;
  }
  lhsync::sim::Scenario sc;
  if (!lhsync::sim::ParseScenario(text, sc, &error)) {
    fprintf(stderr, "%s: %s\n", scenario_path.c_str(), error.c_str());
    return 1;
  }
  if (has_seed) sc.seed = seed;
  std::string rig_path = Absolute(sc.rig_path) ? sc.rig_path : Folder(scenario_path) + sc.rig_path;
  std::string rig_text;
  if (!ReadFile(rig_path, rig_text)) {
    fprintf(stderr, "cannot read %s\n", rig_path.c_str());
    return 1;
  }
  lhsync::sim::Simulator sim;
  if (!sim.Init(sc, rig_text, &error)) {
    fprintf(stderr, "%s: %s\n", scenario_path.c_str(), error.c_str());
    return 1;
  }
  lhsync::sim::RunOptions opt;
  opt.out_path = out;
  opt.truth_path = truth;
  opt.xf_path = xf;
  opt.digest_path = digest;
  lhsync::sim::Metrics m;
  if (!sim.Run(opt, m, &error)) {
    fprintf(stderr, "%s: %s\n", scenario_path.c_str(), error.c_str());
    return 1;
  }
  std::string json = lhsync::sim::MetricsJson(sc.name, sc.seed, m) + "\n";
  if (metrics.empty()) {
    fputs(json.c_str(), stdout);
  } else {
    FILE *f = fopen(metrics.c_str(), "wb");
    if (!f) {
      fprintf(stderr, "cannot write %s\n", metrics.c_str());
      return 1;
    }
    fwrite(json.data(), 1, json.size(), f);
    fclose(f);
  }
  return 0;
}
