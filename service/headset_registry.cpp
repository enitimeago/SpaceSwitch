#include "service/headset_registry.h"

#include <algorithm>
#include <cstdlib>

#include "core/link/protocol.h"
#include "core/util/files.h"
#include "core/util/json.h"
#include "core/util/strings.h"
#include "platform/net.h"

namespace lhsync {

namespace {

bool IsDeviceId(const std::string &s) {
  return s.size() == 8 && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

std::string StorableAddress(const std::string &endpoint) {
  std::string host;
  int port = 0;
  if (!SplitEndpoint(endpoint, 0, &host, &port)) return std::string();
  std::string shown = platform::LogAddress(host);
  if (shown != host) return shown;
  return port ? host + ":" + std::to_string(port) : host;
}

}  // namespace

std::string EndpointText(const std::string &address, int port, int default_port) {
  if (port == default_port || port <= 0) return address;
  return address + ":" + std::to_string(port);
}

bool SplitEndpoint(const std::string &text, int default_port, std::string *host, int *port) {
  std::string t = Trim(text);
  size_t c = t.rfind(':');
  std::string h = c == std::string::npos ? t : t.substr(0, c);
  int p = default_port;
  if (c != std::string::npos) {
    std::string ps = t.substr(c + 1);
    if (ps.empty() || ps.size() > 5 || ps.find_first_not_of("0123456789") != std::string::npos) return false;
    p = atoi(ps.c_str());
    if (p <= 0 || p > 65535) return false;
  }
  if (h.empty()) return false;
  *host = h;
  *port = p;
  return true;
}

bool HeadsetRegistry::Load(const std::string &path, EventSink *events) {
  path_ = path;
  invalid_ = false;
  entries_.clear();
  choice_.clear();
  if (path.empty()) return true;
  std::string text;
  if (!ReadFile(path, text)) return true;
  JVal v;
  int line = 0;
  if (!JParse(text, v, &line) || v.t != JVal::Obj) {
    invalid_ = true;
    if (events) events->OnEvent(Event{0, "file.invalid", {FStr("path", "headsets.json"), FInt("line", line)}});
    return false;
  }
  if (const JVal *hs = v.get("headsets")) {
    if (hs->t == JVal::Arr) {
      for (const JVal &e : hs->a) {
        if (e.t != JVal::Obj || entries_.size() >= kMaxEntries) continue;
        RegistryEntry r;
        if (const JVal *x = e.get("id")) r.id = x->s;
        if (const JVal *x = e.get("model")) r.model = x->s;
        if (const JVal *x = e.get("address")) r.address = x->s;
        if (const JVal *x = e.get("streamer")) r.streamer = x->s;
        if (const JVal *x = e.get("last_used")) r.last_used = (int64_t)x->num(0);
        if (!IsDeviceId(r.id) && r.address.empty()) continue;
        if (!IsDeviceId(r.id)) r.id.clear();
        entries_.push_back(r);
      }
    }
  }
  if (const JVal *c = v.get("choice")) {
    if (c->t == JVal::Obj)
      for (auto &kv : c->o)
        if (kv.second.t == JVal::Str && IsDeviceId(kv.second.s)) choice_.push_back({kv.first, kv.second.s});
  }
  return true;
}

std::string HeadsetRegistry::Text() const {
  JsonWriter w(2);
  w.BeginObject().Key("version").Int(1).Key("headsets").BeginArray();
  for (const RegistryEntry &e : entries_) {
    w.BeginObject();
    w.Key("id").Str(e.id).Key("model").Str(e.model).Key("address").Str(StorableAddress(e.address));
    w.Key("streamer").Str(e.streamer).Key("last_used").Int(e.last_used);
    w.EndObject();
  }
  w.EndArray().Key("choice").BeginObject();
  for (auto &c : choice_) w.Key(c.first).Str(c.second);
  w.EndObject().EndObject();
  return w.str() + "\n";
}

bool HeadsetRegistry::Save() {
  if (path_.empty()) return false;
  if (invalid_) {
    RenameInvalid(path_);
    invalid_ = false;
  }
  return WriteFileAtomic(path_, Text());
}

std::string HeadsetRegistry::Choice(const std::string &streamer) const {
  for (auto &c : choice_)
    if (c.first == streamer) return c.second;
  return std::string();
}

void HeadsetRegistry::SetChoice(const std::string &streamer, const std::string &id) {
  choice_.erase(std::remove_if(choice_.begin(), choice_.end(), [&](const std::pair<std::string, std::string> &c) {
                  return c.first == streamer;
                }),
                choice_.end());
  if (!id.empty() && id != "auto") choice_.push_back({streamer, id});
}

void HeadsetRegistry::Remember(const RegistryEntry &e) {
  RegistryEntry first = e;
  auto same = [&](const RegistryEntry &o) { return !e.id.empty() && !o.id.empty() ? o.id == e.id : o.address == e.address; };
  for (const RegistryEntry &o : entries_) {
    if (!same(o)) continue;
    if (first.streamer.empty()) first.streamer = o.streamer;
    if (first.model.empty()) first.model = o.model;
    if (first.last_used == 0) first.last_used = o.last_used;
    break;
  }
  std::vector<RegistryEntry> v{first};
  for (const RegistryEntry &o : entries_)
    if (!same(o) && o.address != e.address && v.size() < kMaxEntries) v.push_back(o);
  entries_.swap(v);
}

void OrderCandidates(std::vector<HeadsetCandidate> &candidates, const HeadsetRegistry &registry,
                     const CandidateContext &ctx) {
  const std::vector<RegistryEntry> &reg = registry.entries();
  auto entry_of = [&](const HeadsetCandidate &c) -> int {
    for (size_t i = 0; i < reg.size(); i++) {
      if (!c.id.empty() && !reg[i].id.empty()) {
        if (c.id == reg[i].id) return (int)i;
      } else if (reg[i].address == EndpointText(c.address, c.port, kLinkTcpPort)) {
        return (int)i;
      }
    }
    return -1;
  };
  int last_used = -1;
  for (size_t i = 0; i < reg.size(); i++)
    if (!ctx.streamer.empty() && reg[i].streamer == ctx.streamer) {
      last_used = (int)i;
      break;
    }
  std::string want_model = AlnumLower(ctx.hmd_model);
  int model_matches = 0;
  if (!want_model.empty())
    for (const HeadsetCandidate &c : candidates)
      if (AlnumLower(c.model) == want_model) model_matches++;

  struct Ranked {
    int group, sub;
    HeadsetCandidate c;
  };
  std::vector<Ranked> r;
  for (const HeadsetCandidate &c0 : candidates) {
    HeadsetCandidate c = c0;
    int e = entry_of(c);
    bool peer = false;
    for (const std::string &p : c.peers)
      for (const std::string &a : ctx.local_addresses)
        if (p == a) peer = true;
    int group, sub = 0;
    if (!ctx.choice.empty() && c.id == ctx.choice) {
      group = 0;
      c.picked_by = "choice";
    } else if (peer) {
      group = 1;
      c.picked_by = "peers";
    } else if (model_matches == 1 && AlnumLower(c.model) == want_model) {
      group = 2;
      c.picked_by = "model";
    } else if (e >= 0 && e == last_used) {
      group = 3;
      c.picked_by = "last_used";
    } else if (e >= 0) {
      group = 4;
      sub = e;
      c.picked_by = "remembered";
    } else {
      group = 5;
      sub = c.reply_index;
      c.picked_by = "reply";
    }
    if (ctx.quiet.count(c.address + ":" + std::to_string(c.port))) group += 10;
    r.push_back({group, sub, c});
  }
  std::stable_sort(r.begin(), r.end(), [](const Ranked &a, const Ranked &b) {
    return a.group != b.group ? a.group < b.group : a.sub < b.sub;
  });
  candidates.clear();
  for (Ranked &x : r) candidates.push_back(x.c);
}

}  // namespace lhsync
