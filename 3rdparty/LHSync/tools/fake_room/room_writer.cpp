#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "tools/fake_room/room_writer.h"

#include <atomic>
#include <cstring>

#include "core/util/json.h"

namespace lhsync {
namespace fake_room {

namespace {

void StoreSeq(openhouse_room *r, uint32_t v) {
  std::atomic_thread_fence(std::memory_order_release);
  *reinterpret_cast<volatile uint32_t *>(&r->seq) = v;
  std::atomic_thread_fence(std::memory_order_seq_cst);
}

void SetError(std::string *error, const std::string &text) {
  if (error) *error = text;
}

bool Bool(const JVal *v, bool def) {
  if (!v) return def;
  if (v->t == JVal::Bool) return v->b;
  if (v->t == JVal::Num) return v->n != 0;
  return def;
}

bool Array(const JVal *v, double *out, size_t n) {
  if (!v) return true;
  auto a = v->nums();
  if (a.size() != n) return false;
  for (size_t i = 0; i < n; i++) out[i] = a[i];
  return true;
}

}  // namespace

RoomWriter::~RoomWriter() { Close(); }

bool RoomWriter::Create(const std::string &name, std::string *error) {
  Close();
  const size_t size = sizeof(openhouse_room);
#ifdef _WIN32
  std::wstring full = L"Local\\";
  for (char c : name) full += (wchar_t)(unsigned char)c;
  HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, (DWORD)size, full.c_str());
  if (!m) {
    SetError(error, "CreateFileMapping error " + std::to_string((unsigned long)GetLastError()));
    return false;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    CloseHandle(m);
    SetError(error, "mapping exists");
    return false;
  }
  void *view = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, size);
  if (!view) {
    SetError(error, "MapViewOfFile error " + std::to_string((unsigned long)GetLastError()));
    CloseHandle(m);
    return false;
  }
  handle_ = m;
#else
  std::string full = "/" + name;
  int fd = shm_open(full.c_str(), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
  if (fd < 0) {
    SetError(error, "shm_open failed");
    return false;
  }
  if (ftruncate(fd, (off_t)size) != 0) {
    close(fd);
    shm_unlink(full.c_str());
    SetError(error, "ftruncate failed");
    return false;
  }
  void *view = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if (view == MAP_FAILED) {
    shm_unlink(full.c_str());
    SetError(error, "mmap failed");
    return false;
  }
#endif
  std::memset(view, 0, size);
  room_ = static_cast<openhouse_room *>(view);
  name_ = name;
  return true;
}

void RoomWriter::Close() {
  if (!room_) return;
#ifdef _WIN32
  UnmapViewOfFile(room_);
  if (handle_) CloseHandle((HANDLE)handle_);
#else
  munmap(room_, sizeof(openhouse_room));
  shm_unlink(("/" + name_).c_str());
#endif
  room_ = nullptr;
  handle_ = nullptr;
  name_.clear();
}

void RoomWriter::Write(const openhouse_room &room) {
  if (!room_) return;
  uint32_t s = room_->seq;
  StoreSeq(room_, s | 1u);
  // Every field except seq.
  const size_t seq_end = offsetof(openhouse_room, seq) + sizeof(uint32_t);
  std::memcpy(room_, &room, offsetof(openhouse_room, seq));
  std::memcpy(reinterpret_cast<char *>(room_) + seq_end, reinterpret_cast<const char *>(&room) + seq_end,
              sizeof(openhouse_room) - seq_end);
  StoreSeq(room_, (s | 1u) + 1u);
}

bool ParseScript(const std::string &json, Script *out, std::string *error) {
  JVal root;
  int line = 0;
  if (!JParse(json, root, &line)) {
    SetError(error, "invalid JSON at line " + std::to_string(line));
    return false;
  }
  const JVal *steps = root.get("steps");
  if (!steps || steps->t != JVal::Arr || steps->a.empty()) {
    SetError(error, "no steps");
    return false;
  }
  Script sc;
  ScriptStep prev;
  for (size_t i = 0; i < steps->a.size(); i++) {
    const JVal &j = steps->a[i];
    if (j.t != JVal::Obj) {
      SetError(error, "step " + std::to_string(i) + " is not an object");
      return false;
    }
    ScriptStep s = prev;
    s.t = j.get("t") ? j.get("t")->num(prev.t) : prev.t;
    if (!sc.steps.empty() && s.t < sc.steps.back().t) {
      SetError(error, "step " + std::to_string(i) + " is earlier than the step before it");
      return false;
    }
    if (const JVal *v = j.get("room")) s.room = v->s;
    s.beat = Bool(j.get("beat"), prev.beat);
    if (const JVal *v = j.get("pid")) s.pid = (int64_t)v->num((double)prev.pid);
    if (const JVal *v = j.get("settled")) s.settled = (int)v->num(prev.settled);
    if (const JVal *v = j.get("epoch")) s.epoch = (uint64_t)v->num((double)prev.epoch);
    if (const JVal *v = j.get("magic")) s.magic = (uint32_t)v->num(prev.magic);
    if (const JVal *v = j.get("version")) s.version = (uint32_t)v->num(prev.version);
    if (const JVal *st = j.get("stations")) {
      if (st->t != JVal::Arr || st->a.size() > OPENHOUSE_ROOM_MAX_BASES) {
        SetError(error, "step " + std::to_string(i) + ": stations is not an array of up to 16");
        return false;
      }
      s.stations.clear();
      for (const JVal &b : st->a) {
        ScriptStation x;
        if (const JVal *v = b.get("serial")) x.serial = v->s;
        if (!Array(b.get("p"), x.p, 3) || !Array(b.get("q"), x.q, 4)) {
          SetError(error, "step " + std::to_string(i) + ": p needs 3 numbers, q needs 4");
          return false;
        }
        x.visible = Bool(b.get("visible"), true);
        x.placed = Bool(b.get("placed"), true);
        x.origin = Bool(b.get("origin"), false);
        if (const JVal *v = b.get("sigma")) x.sigma = v->num(x.sigma);
        s.stations.push_back(x);
      }
    }
    sc.steps.push_back(s);
    prev = s;
  }
  sc.end = root.get("end") ? root.get("end")->num(0) : sc.steps.back().t + 1;
  *out = sc;
  return true;
}

openhouse_room RoomOf(const ScriptStep &s, double beat, int64_t pid) {
  openhouse_room r;
  std::memset(&r, 0, sizeof r);
  r.magic = s.magic;
  r.version = s.version;
  r.pid = (int32_t)pid;
  r.beat = beat;
  r.epoch = s.epoch;
  r.settled = s.settled;
  r.count = (int32_t)s.stations.size();
  std::strncpy(r.room, s.room.c_str(), sizeof r.room - 1);
  for (size_t i = 0; i < s.stations.size() && i < OPENHOUSE_ROOM_MAX_BASES; i++) {
    const ScriptStation &x = s.stations[i];
    openhouse_room_base &b = r.bases[i];
    std::strncpy(b.serial, x.serial.c_str(), sizeof b.serial - 1);
    b.visible = x.visible;
    b.placed = x.placed;
    b.origin = x.origin;
    for (int k = 0; k < 3; k++) b.p[k] = x.p[k];
    for (int k = 0; k < 4; k++) b.q[k] = x.q[k];
    b.sigma = x.sigma;
  }
  return r;
}

}  // namespace fake_room
}  // namespace lhsync
