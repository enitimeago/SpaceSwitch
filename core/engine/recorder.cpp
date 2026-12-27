#include "core/engine/recorder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>

#include "core/util/files.h"

namespace lhsync {

namespace {

const char kHeader[] = "LHSYNC-RECORDING 2\n";
constexpr size_t kDumpBlock = 256 << 10;  // bytes Dump copies under the lock at a time

std::string Stamp(double t) {
  char b[32];
  snprintf(b, sizeof b, "%lld ", (long long)std::llround(t * 1e9));
  return b;
}

std::string MetaRecord(double t, const std::string &json) { return Stamp(t) + "M " + json + "\n"; }

std::string RigRecord(double t, const std::string &rig) {
  return Stamp(t) + "C " + std::to_string(rig.size()) + " lhsync_rig\n" + rig + "\n";
}

bool Put(FILE *f, const std::string &s) { return fwrite(s.data(), 1, s.size(), f) == s.size(); }

}  // namespace

struct Recorder::Impl {
  double keep_s;
  size_t max_bytes;
  mutable std::mutex m;
  struct Line {
    double t;
    std::string text;  // with time stamp and line break
    std::string key;   // the state the line sets; "" for an input line
  };
  std::deque<Line> kept;
  uint64_t trimmed = 0;  // lines taken off the front of kept so far
  size_t bytes = 0;
  bool has_meta = false, has_rig = false;
  double meta_t = 0, rig_t = 0;
  std::string meta, rig;
  std::map<std::string, std::string> state_now;   // key -> its newest line (without time stamp and line break)
  std::map<std::string, std::string> state_lead;  // key -> its newest line trimmed off the kept lines
  FILE *file = nullptr;
  std::string path;

  void Add(double t, const std::string &line, const std::string &key) {
    std::string text = Stamp(t) + line + "\n";
    if (file) Put(file, text);
    bytes += text.size();
    kept.push_back({t, std::move(text), key});
    Trim();
  }

  void Trim() {
    while (!kept.empty() && (kept.front().t < kept.back().t - keep_s || bytes > max_bytes)) {
      Line &l = kept.front();
      bytes -= l.text.size();
      if (!l.key.empty()) {
        size_t sp = l.text.find(' ') + 1;
        state_lead[l.key] = l.text.substr(sp, l.text.size() - sp - 1);
      }
      kept.pop_front();
      trimmed++;
    }
  }

  // The lines of states, stamped t.
  static std::string States(const std::map<std::string, std::string> &states, double t) {
    std::string out;
    for (const auto &kv : states) out += Stamp(t) + kv.second + "\n";
    return out;
  }
};

Recorder::Recorder(double keep_s, size_t max_bytes) : impl_(new Impl) {
  impl_->keep_s = keep_s;
  impl_->max_bytes = max_bytes;
}

Recorder::~Recorder() { Close(); }

void Recorder::SetMeta(double t, const std::string &json) {
  std::lock_guard<std::mutex> g(impl_->m);
  impl_->has_meta = true;
  impl_->meta_t = t;
  impl_->meta = json;
  if (impl_->file) Put(impl_->file, MetaRecord(t, json));
}

void Recorder::SetRig(double t, const std::string &lhsync_rig) {
  std::lock_guard<std::mutex> g(impl_->m);
  impl_->has_rig = true;
  impl_->rig_t = t;
  impl_->rig = lhsync_rig;
  if (impl_->file) Put(impl_->file, RigRecord(t, lhsync_rig));
}

void Recorder::Write(double t, const std::string &line) {
  std::lock_guard<std::mutex> g(impl_->m);
  impl_->Add(t, line, std::string());
}

void Recorder::WriteState(double t, const std::string &key, const std::string &line) {
  std::lock_guard<std::mutex> g(impl_->m);
  impl_->state_now[key] = line;
  impl_->Add(t, line, key);
}

bool Recorder::Open(const std::string &path, std::string *error) {
  std::lock_guard<std::mutex> g(impl_->m);
  if (impl_->file) fclose(impl_->file);
  impl_->file = OpenForWriting(path);
  if (!impl_->file) {
    impl_->path.clear();
    if (error) *error = "cannot open " + path;
    return false;
  }
  impl_->path = path;
  Put(impl_->file, kHeader);
  if (impl_->has_meta) Put(impl_->file, MetaRecord(impl_->meta_t, impl_->meta));
  if (impl_->has_rig) Put(impl_->file, RigRecord(impl_->rig_t, impl_->rig));
  if (!impl_->kept.empty()) Put(impl_->file, Impl::States(impl_->state_now, impl_->kept.back().t));
  return true;
}

void Recorder::Close() {
  std::lock_guard<std::mutex> g(impl_->m);
  if (impl_->file) fclose(impl_->file);
  impl_->file = nullptr;
  impl_->path.clear();
}

bool Recorder::recording() const {
  std::lock_guard<std::mutex> g(impl_->m);
  return impl_->file != nullptr;
}

std::string Recorder::path() const {
  std::lock_guard<std::mutex> g(impl_->m);
  return impl_->path;
}

bool Recorder::Dump(const std::string &path, std::string *error) const {
  FILE *f = OpenForWriting(path);
  if (!f) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  // The file is written outside the lock, which the pose threads take: a block of lines at a time is copied under it.
  std::string block = kHeader;
  uint64_t next, end;
  {
    std::lock_guard<std::mutex> g(impl_->m);
    if (impl_->has_meta) block += MetaRecord(impl_->meta_t, impl_->meta);
    if (impl_->has_rig) block += RigRecord(impl_->rig_t, impl_->rig);
    if (!impl_->kept.empty()) block += Impl::States(impl_->state_lead, impl_->kept.front().t);
    next = impl_->trimmed;
    end = next + impl_->kept.size();
  }
  bool ok = Put(f, block);
  while (ok && next < end) {
    block.clear();
    {
      std::lock_guard<std::mutex> g(impl_->m);
      next = std::max(next, impl_->trimmed);
      for (; next < end && block.size() < kDumpBlock; next++) block += impl_->kept[(size_t)(next - impl_->trimmed)].text;
    }
    ok = Put(f, block);
  }
  ok = fclose(f) == 0 && ok;
  if (!ok && error) *error = "write failed: " + path;
  return ok;
}

}  // namespace lhsync
