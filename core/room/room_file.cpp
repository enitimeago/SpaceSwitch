#include "core/room/room_file.h"

#include <set>
#include <vector>

#include "core/math/quat.h"
#include "core/util/files.h"
#include "core/util/json.h"

namespace lhsync {

namespace {

Quat QuatOf(const JVal *v) {
  auto q = v ? v->nums() : std::vector<double>();
  if (q.size() < 4) return {};
  return {q[0], q[1], q[2], q[3]};
}

void WriteQuat(JsonWriter &w, const Quat &q) { w.BeginArray().Num(q.w).Num(q.x).Num(q.y).Num(q.z).EndArray(); }
void WriteV3(JsonWriter &w, V3 v) { w.BeginArray().Num(v.x).Num(v.y).Num(v.z).EndArray(); }

}  // namespace

RoomFile::LoadResult RoomFile::Load(const std::string &path, int *error_line) {
  *this = RoomFile();
  std::string text;
  if (!ReadFile(path, text)) {
    if (!FileExists(path)) return LoadResult::Missing;
    invalid_ = true;  // the file exists and cannot be read; the next save keeps it as <path>.invalid
    if (error_line) *error_line = 0;
    return LoadResult::Invalid;
  }
  JVal d;
  int line = 1;
  if (!JParse(text, d, &line)) {
    invalid_ = true;
    if (error_line) *error_line = line;
    return LoadResult::Invalid;
  }
  const JVal *a = d.get("anchor"), *ap = d.get("anchor_p"), *aq = d.get("anchor_q");
  auto p = ap ? ap->nums() : std::vector<double>();
  if (!a || a->t != JVal::Str || p.size() < 3 || !aq || aq->nums().size() < 4) {
    invalid_ = true;
    if (error_line) *error_line = 1;
    return LoadResult::Invalid;
  }
  if (const JVal *o = d.get("origin"); o && o->t == JVal::Str) origin = o->s;
  if (const JVal *r = d.get("room"); r && r->t == JVal::Str) room = r->s;
  anchor = a->s;
  anchor_p = {p[0], p[1], p[2]};
  anchor_R = ToM3(QuatOf(aq));
  if (const JVal *lq = d.get("level")) level = ToM3(QuatOf(lq));
  if (const JVal *ln = d.get("level_n")) level_n = (int)ln->num();
  else level_n = RotDeg(level) > 0 ? 1 : 0;
  if (const JVal *st = d.get("stations"))
    for (auto &kv : st->o) {
      if (const JVal *rp = kv.second.get("ref")) {
        auto v = rp->nums();
        if (v.size() >= 3) ref[kv.first] = {V3{v[0], v[1], v[2]}, ToM3(QuatOf(kv.second.get("ref_q")))};
      }
      const JVal *pl = kv.second.get("place"), *ps = kv.second.get("place_sd");
      if (pl && ps) {
        auto v = pl->nums(), s = ps->nums();
        if (v.size() >= 2 && s.size() >= 2 && s[0] > 0 && s[1] > 0) place[kv.first] = {v[0], v[1], s[0], s[1]};
      }
    }
  loaded = true;
  return LoadResult::Ok;
}

std::string RoomFile::Text() const {
  JsonWriter w(1);
  w.BeginObject().Key("version").Int(1).Key("origin").Str(origin).Key("room").Str(room);
  w.Key("anchor").Str(anchor).Key("anchor_p");
  WriteV3(w, anchor_p);
  w.Key("anchor_q");
  WriteQuat(w, ToQuat(anchor_R));
  w.Key("level");
  WriteQuat(w, ToQuat(level));
  w.Key("level_n").Int(level_n).Key("stations").BeginObject();
  std::set<std::string> keys;
  for (auto &kv : ref) keys.insert(kv.first);
  for (auto &kv : place) keys.insert(kv.first);
  for (const std::string &k : keys) {
    w.Key(k).BeginObject();
    auto r = ref.find(k);
    if (r != ref.end()) {
      w.Key("ref");
      WriteV3(w, r->second.first);
      w.Key("ref_q");
      WriteQuat(w, ToQuat(r->second.second));
    }
    auto pl = place.find(k);
    if (pl != place.end()) {
      w.Key("place").BeginArray().Num(pl->second.d).Num(pl->second.h).EndArray();
      w.Key("place_sd").BeginArray().Num(pl->second.sd_d).Num(pl->second.sd_h).EndArray();
    }
    w.EndObject();
  }
  w.EndObject().EndObject();
  return w.str() + "\n";
}

bool RoomFile::Save(const std::string &path) {
  if (path.empty()) return false;
  if (invalid_) {
    RenameInvalid(path);
    invalid_ = false;
  }
  return WriteFileAtomic(path, Text());
}

}  // namespace lhsync
