#include "service/headset_link.h"

#include <algorithm>

#include "core/util/device_id.h"
#include "core/util/strings.h"
#include "platform/clock.h"
#include "platform/net.h"

namespace lhsync {

namespace {

constexpr size_t kReadBytes = 65536;
constexpr size_t kMaxPending = 64u << 20;  // bytes, unparsed input of a session
const char kReaderStarted[] = "lhsyncd:";  // start of the info line of a headset part whose camera reader started

std::string EndpointKey(const std::string &address, int port) { return address + ":" + std::to_string(port); }

}  // namespace

const char *LinkStateName(LinkState s) {
  switch (s) {
    case LinkState::Searching: return "searching";
    case LinkState::Connecting: return "connecting";
    case LinkState::Connected: return "connected";
    default: return "idle";
  }
}

const char *LinkRelayName(LinkRelay r) {
  switch (r) {
    case LinkRelay::NoKey: return "no_key";
    case LinkRelay::Offered: return "offered";
    case LinkRelay::Refused: return "refused";
    case LinkRelay::Ready: return "ready";
    default: return "none";
  }
}

HeadsetLink::HeadsetLink(LinkConfig config, Engine &engine, EventSink &events)
    : cfg_(std::move(config)), engine_(engine), events_(events) {
  registry_.Load(cfg_.registry_path, &events_);
}

HeadsetLink::~HeadsetLink() { Stop(); }

void HeadsetLink::Start() {
  if (run_) return;
  run_ = true;
  th_ = std::thread(&HeadsetLink::Loop, this);
}

void HeadsetLink::Stop() {
  run_ = false;
  if (th_.joinable()) th_.join();
}

void HeadsetLink::SetWanted(bool wanted) { wanted_ = wanted; }

void HeadsetLink::SetHosts(const std::vector<std::string> &hosts) {
  std::lock_guard<std::mutex> g(m_);
  hosts_ = hosts;
}

void HeadsetLink::SetStreamer(const std::string &streamer) {
  std::lock_guard<std::mutex> g(m_);
  streamer_ = streamer;
}

void HeadsetLink::SetHmdModel(const std::string &model) {
  std::lock_guard<std::mutex> g(m_);
  hmd_model_ = model;
}

void HeadsetLink::Choose(const std::string &id) {
  std::lock_guard<std::mutex> g(m_);
  std::string want = id == "auto" ? std::string() : id;
  registry_.SetChoice(streamer_, want);
  registry_.Save();
  if (!want.empty() && st_.hello && st_.id != want) drop_ = true;
}

bool HeadsetLink::RequestUpdate(std::string *error) {
  std::lock_guard<std::mutex> g(m_);
  if (!st_.hello) {
    *error = "no headset part is connected";
    return false;
  }
  if (!st_.can_update) {
    *error = "the headset part does not update itself";
    return false;
  }
  update_from_ = st_.part;
  st_.update.clear();
  update_wanted_ = true;
  return true;
}

void HeadsetLink::SetRelay(bool wanted, const RelayKey *key) {
  std::lock_guard<std::mutex> g(write_m_);
  relay_wanted_ = wanted && key;
  if (key) relay_key_ = *key;
}

bool HeadsetLink::SendRelay(const std::string &text) {
  std::lock_guard<std::mutex> g(write_m_);
  if (!stream_ || !relay_ready_) return false;
  std::string line = SignRelayLine(relay_key_, relay_nonce_, relay_counter_++, text);
  line += '\n';
  if (stream_->WriteAll(line, 1.0)) return true;
  relay_ready_ = false;
  write_failed_ = true;
  return false;
}

bool HeadsetLink::Write(const std::string &data) {
  std::lock_guard<std::mutex> g(write_m_);
  return stream_ && stream_->WriteAll(data, 1.0);
}

LinkStatus HeadsetLink::Status() const {
  std::lock_guard<std::mutex> g(m_);
  LinkStatus st = st_;
  st.choice = registry_.Choice(streamer_);
  return st;
}

void HeadsetLink::Remembered(bool *any, bool *with_streamer) const {
  std::lock_guard<std::mutex> g(m_);
  *any = !registry_.entries().empty();
  *with_streamer = false;
  for (const RegistryEntry &e : registry_.entries())
    if (!streamer_.empty() && e.streamer == streamer_) *with_streamer = true;
}

void HeadsetLink::Emit(const char *code, std::vector<Field> fields) {
  events_.OnEvent(Event{platform::MonotonicSeconds(), code, std::move(fields)});
}

void HeadsetLink::SetState(LinkState s) {
  std::lock_guard<std::mutex> g(m_);
  st_.state = s;
}

bool HeadsetLink::Sleep(double s) {
  double until = platform::MonotonicSeconds() + s;
  while (run_ && wanted_ && platform::MonotonicSeconds() < until) platform::SleepMs(20);
  return run_ && wanted_;
}

void HeadsetLink::Loop() {
  while (run_) {
    if (!wanted_) {
      {
        std::lock_guard<std::mutex> g(m_);
        st_.state = LinkState::Idle;
        st_.search_since = -1;
      }
      platform::SleepMs(50);
      continue;
    }
    double now = platform::MonotonicSeconds();
    {
      std::lock_guard<std::mutex> g(m_);
      if (st_.search_since < 0) st_.search_since = now;
      st_.state = LinkState::Searching;
    }
    Round();
    double since;
    {
      std::lock_guard<std::mutex> g(m_);
      since = st_.search_since;
      st_.state = wanted_ ? LinkState::Searching : LinkState::Idle;
    }
    double fast = platform::MonotonicSeconds() - since < cfg_.fast_for_s;
    Sleep(fast ? cfg_.fast_every_s : cfg_.slow_every_s);
  }
}

void HeadsetLink::Round() {
  std::vector<std::string> hosts;
  std::vector<RegistryEntry> reg;
  {
    std::lock_guard<std::mutex> g(m_);
    hosts = hosts_;
    reg = registry_.entries();
  }
  // Targets of the discovery request.
  std::vector<DiscoveryTarget> targets;
  auto add_target = [&](uint32_t addr, int port) {
    for (const DiscoveryTarget &t : targets)
      if (t.addr == addr && t.port == port) return;
    targets.push_back({addr, (uint16_t)port});
  };
  if (cfg_.targets.empty()) {
    for (uint32_t a : BroadcastAddresses()) add_target(a, cfg_.udp_port);
  } else {
    for (const std::string &t : cfg_.targets) {
      std::string host;
      int port = 0;
      uint32_t addr = 0;
      if (SplitEndpoint(t, cfg_.udp_port, &host, &port) && platform::ResolveIpv4(host, addr)) add_target(addr, port);
    }
  }
  struct Direct {
    std::string address;
    int port;
    bool explicit_port;
    const RegistryEntry *entry;
  };
  std::vector<Direct> direct;
  for (const std::string &h : hosts) {
    std::string host;
    int port = 0;
    uint32_t addr = 0;
    if (!SplitEndpoint(h, cfg_.tcp_port, &host, &port) || !platform::ResolveIpv4(host, addr)) continue;
    add_target(addr, cfg_.udp_port);
    direct.push_back({platform::Ipv4ToString(addr), port, h.find(':') != std::string::npos, nullptr});
  }
  for (const RegistryEntry &e : reg) {
    std::string host;
    int port = 0;
    uint32_t addr = 0;
    if (!SplitEndpoint(e.address, cfg_.tcp_port, &host, &port) || !platform::ParseIpv4(host, addr)) continue;
    add_target(addr, cfg_.udp_port);
    direct.push_back({host, port, e.address.find(':') != std::string::npos, &e});
  }

  std::vector<DiscoveryResult> replies = Discover(targets, cfg_.reply_window_s);
  if (!run_ || !wanted_) return;

  std::vector<HeadsetCandidate> cands;
  for (const DiscoveryResult &r : replies) {
    HeadsetCandidate c;
    c.address = platform::Ipv4ToString(r.from);
    c.port = r.reply.tcp_port;
    c.serial = r.reply.serial;
    c.id = DeviceId(r.reply.serial);
    c.model = r.reply.model;
    c.replied = true;
    c.reply_index = (int)cands.size();
    c.peers = r.reply.peers;
    c.part = r.reply.part;
    cands.push_back(c);
  }
  for (const Direct &d : direct) {
    bool listed = false;
    for (const HeadsetCandidate &c : cands) {
      if (c.address != d.address) continue;
      if (!d.explicit_port || c.port == d.port) listed = true;
      if (d.entry && !d.entry->id.empty() && c.id == d.entry->id) listed = true;
    }
    if (listed) continue;
    HeadsetCandidate c;
    c.address = d.address;
    c.port = d.port;
    if (d.entry) {
      c.id = d.entry->id;
      c.model = d.entry->model;
    }
    c.reply_index = (int)cands.size();
    cands.push_back(c);
  }

  CandidateContext ctx;
  for (const platform::Ipv4Interface &i : platform::ListIpv4Interfaces())
    ctx.local_addresses.push_back(platform::Ipv4ToString(i.address));
  {
    std::lock_guard<std::mutex> g(m_);
    ctx.choice = registry_.Choice(streamer_);
    ctx.hmd_model = hmd_model_;
    ctx.streamer = streamer_;
    ctx.quiet = quiet_;
    OrderCandidates(cands, registry_, ctx);
    st_.candidates = cands;
  }
  for (const HeadsetCandidate &c : cands) {
    if (!run_ || !wanted_) return;
    if (Session(c, cands.size() - 1)) return;
  }
}

bool HeadsetLink::Session(const HeadsetCandidate &c, size_t others) {
  const std::string key = EndpointKey(c.address, c.port);
  const std::string shown = EndpointText(c.address, c.port, cfg_.tcp_port);
  SetState(LinkState::Connecting);
  {
    std::lock_guard<std::mutex> g(m_);
    st_.address = shown;
    st_.model = c.model;
    st_.id = c.id;
    st_.serial = c.serial;
    st_.picked_by = c.picked_by;
    st_.firmware.clear();
    st_.part = c.part;
    st_.module.clear();
    st_.codename.clear();
    st_.error_code.clear();
    st_.error_text.clear();
    st_.hello = false;
    st_.can_update = false;
    st_.relay = LinkRelay::None;
    st_.last_frame = -1;
  }
  update_wanted_ = false;
  uint32_t addr = 0;
  platform::TcpStream s;
  std::string err;
  if (!platform::ParseIpv4(c.address, addr) || !s.Connect(addr, (uint16_t)c.port, cfg_.connect_timeout_s, &err)) {
    bool say;
    {
      std::lock_guard<std::mutex> g(m_);
      say = said_fail_.insert(key).second;
      st_.address.clear();
      st_.state = LinkState::Searching;
    }
    if (say)
      Emit("link.connect_failed", {FStr("address", platform::LogAddress(c.address)), FInt("port", c.port),
                                   FStr("id", c.id), FStr("error", err)});
    return false;
  }
  {
    std::lock_guard<std::mutex> g(m_);
    said_fail_.erase(key);
  }
  engine_.OnLinkReset();
  {
    std::lock_guard<std::mutex> g(write_m_);
    stream_ = &s;
    relay_nonce_.clear();
    relay_counter_ = 0;
    relay_tries_ = 0;
    relay_retry_at_ = 0;
    relay_asked_ = relay_ready_ = false;
  }
  write_failed_ = false;
  double start = platform::MonotonicSeconds();
  double quiet_after;
  {
    std::lock_guard<std::mutex> g(m_);
    quiet_after = quiet_.count(key) ? cfg_.quiet_again_s : cfg_.quiet_s;
    st_.connected_at = start;
  }
  Emit("link.connected", {FStr("address", platform::LogAddress(c.address)), FInt("port", c.port), FStr("id", c.id),
                          FStr("picked_by", c.picked_by)});

  std::string in;
  size_t calib_need = 0;
  bool have_rig = false, hello = false, framed = false, quiet_checked = false;
  bool fault = false;     // the status error is the part's fault: its last E line with a code
  std::string rig_error;  // the reason the last calibration payload was not used; "" when it was used
  uint32_t seq = 0;
  std::string cur_id = c.id;
  double next_ping = 0, last_rx = start, last_stats = -1e18;
  const char *end_reason = "stopped";
  std::vector<char> buf(kReadBytes);
  // The part's fault ended; the status error is again a calibration payload not used, or none.
  auto end_fault = [&] {
    std::string code;
    {
      std::lock_guard<std::mutex> g(m_);
      code = st_.error_code;
      st_.error_code = rig_error.empty() ? "" : "rig_rejected";
      st_.error_text = rig_error;
    }
    fault = false;
    Emit("headset.error_ended", {FStr("code", code)});
  };
  drop_ = false;
  while (run_ && wanted_) {
    double now = platform::MonotonicSeconds();
    if (drop_) {
      end_reason = "choice";
      break;
    }
    if (!framed && !quiet_checked && now - start > quiet_after) {
      quiet_checked = true;
      if (others > 0) {
        {
          std::lock_guard<std::mutex> g(m_);
          quiet_.insert(key);
        }
        Emit("link.no_frames", {FStr("id", cur_id), FNum("waited_s", quiet_after, 0)});
        end_reason = "no_frames";
        break;
      }
    }
    if (now >= next_ping) {
      next_ping = now + cfg_.ping_every_s;
      ClockPing p;
      p.seq = ++seq;
      p.pc_ns = platform::MonotonicNanoseconds();
      if (!Write(FormatPing(p) + "\n")) {
        end_reason = "write_failed";
        break;
      }
    }
    if (update_wanted_.exchange(false) && !Write(std::string(kUpdateRequest) + "\n")) {
      end_reason = "write_failed";
      break;
    }
    {
      // The relay hello to a part whose hello says input=1, while relay lines are wanted.
      std::lock_guard<std::mutex> g(write_m_);
      if (relay_wanted_ && !relay_asked_ && !relay_nonce_.empty() && relay_tries_ < kRelayTries &&
          now >= relay_retry_at_) {
        relay_asked_ = true;
        relay_tries_++;
        std::string line = SignRelayLine(relay_key_, relay_nonce_, relay_counter_++, kRelayHello);
        line += '\n';
        if (!s.WriteAll(line, 1.0)) write_failed_ = true;
      }
    }
    if (write_failed_.exchange(false)) {
      end_reason = "write_failed";
      break;
    }
    if (now - last_rx > cfg_.silent_s) {
      Emit("link.silent", {FNum("silent_s", now - last_rx, 1)});
      end_reason = "silent";
      break;
    }
    int n = s.Read(buf.data(), buf.size(), 0.05);
    if (n == 0) continue;
    if (n < 0) {
      end_reason = "closed";
      break;
    }
    double rx = platform::MonotonicSeconds();
    last_rx = rx;
    in.append(buf.data(), (size_t)n);
    size_t pos = 0;
    bool stop = false;
    while (!stop) {
      if (calib_need) {
        if (in.size() - pos < calib_need) break;
        std::string payload = in.substr(pos, calib_need);
        pos += calib_need;
        calib_need = 0;
        std::string rig_err;
        if (engine_.SetRig(payload, &rig_err)) {
          have_rig = true;
          rig_error.clear();
          std::lock_guard<std::mutex> g(m_);
          if (!fault) {
            st_.error_code.clear();
            st_.error_text.clear();
          }
        } else {
          have_rig = false;
          rig_error = rig_err;
          fault = false;
          {
            std::lock_guard<std::mutex> g(m_);
            st_.error_code = "rig_rejected";
            st_.error_text = rig_err;
          }
          Emit("link.rig_rejected", {FStr("error", rig_err)});
        }
        continue;
      }
      size_t e = in.find('\n', pos);
      if (e == std::string::npos) break;
      std::string line = in.substr(pos, e - pos);
      pos = e + 1;
      if (!line.empty() && line.back() == '\r') line.pop_back();
      switch (KindOf(line)) {
        case LineKind::Frame: {
          if (fault) end_fault();
          if (!framed) {
            framed = true;
            std::lock_guard<std::mutex> g(m_);
            quiet_.erase(key);
            if (hello) {
              RegistryEntry r;
              r.id = st_.id;
              r.model = st_.model;
              r.address = EndpointText(c.address, c.port, kLinkTcpPort);
              r.streamer = streamer_;
              r.last_used = platform::WallSeconds();
              registry_.Remember(r);
              registry_.Save();
            }
          }
          {
            std::lock_guard<std::mutex> g(m_);
            st_.last_frame = rx;
          }
          CameraFrame f;
          if (have_rig && ParseFrame(line.c_str(), f)) engine_.OnCameraFrame(rx, f);
          break;
        }
        case LineKind::Pong: {
          ClockPong q;
          if (ParsePong(line, q)) engine_.OnClockSample(q.pc_ns / 1e9, rx, q.mono_ns / 1e9);
          break;
        }
        case LineKind::Hello: {
          LinkHello h;
          if (!ParseHello(line, h)) break;
          hello = true;
          HeadsetIdentity ident;
          {
            std::lock_guard<std::mutex> g(m_);
            if (!h.serial.empty()) {
              st_.serial = h.serial;
              st_.id = DeviceId(h.serial);
            }
            if (!h.model.empty()) st_.model = h.model;
            st_.firmware = h.fw;
            st_.module = h.module;
            if (!h.part.empty() || st_.part.empty()) st_.part = HelloPartVersion(h);
            st_.codename = h.codename;
            st_.can_update = h.update;
            st_.relay = h.input < 0 ? LinkRelay::None
                                    : h.input == 1 && ValidRelayNonce(h.nonce) ? LinkRelay::Offered : LinkRelay::NoKey;
            if (!st_.update.empty() && st_.part != update_from_) st_.update.clear();
            st_.hello = true;
            st_.sessions++;
            st_.state = LinkState::Connected;
            ident.id = st_.id;
            cur_id = st_.id;
            ident.model = st_.model;
            ident.firmware = st_.firmware;
            ident.part = st_.part;
            RegistryEntry r;
            r.id = st_.id;
            r.model = st_.model;
            r.address = EndpointText(c.address, c.port, kLinkTcpPort);
            r.last_used = platform::WallSeconds();
            registry_.Remember(r);
            registry_.Save();
          }
          {
            std::lock_guard<std::mutex> g(write_m_);
            relay_nonce_ = h.input == 1 && ValidRelayNonce(h.nonce) ? h.nonce : std::string();
            relay_counter_ = 0;
            relay_tries_ = 0;
            relay_retry_at_ = 0;
            relay_asked_ = relay_ready_ = false;
          }
          engine_.SetHeadset(ident);
          Emit("link.hello", {FStr("id", ident.id), FStr("model", ident.model), FStr("firmware", ident.firmware),
                              FStr("module", h.module), FStr("part", ident.part), FStr("codename", h.codename)});
          break;
        }
        case LineKind::Calibration: {
          CalibrationHeader ch;
          if (ParseCalibrationHeader(line, ch)) calib_need = (size_t)ch.len;
          break;
        }
        case LineKind::Relay: {
          // "K 0" to a relay hello: the next hello goes out kRelayRetryS later, kRelayTries hellos in all.
          bool accepted = false, again = false;
          if (!ParseRelayReply(line, &accepted)) break;
          {
            std::lock_guard<std::mutex> g(write_m_);
            if (!relay_asked_ || relay_ready_) break;
            relay_ready_ = accepted;
            again = !accepted && relay_tries_ < kRelayTries;
            if (again) {
              relay_asked_ = false;
              relay_retry_at_ = rx + kRelayRetryS;
            }
          }
          if (again) break;
          {
            std::lock_guard<std::mutex> g(m_);
            st_.relay = accepted ? LinkRelay::Ready : LinkRelay::Refused;
          }
          Emit("link.relay", {FStr("id", cur_id), FBool("accepted", accepted)});
          break;
        }
        case LineKind::RelayNonce: {
          std::string nonce;
          if (!ParseRelayNonce(line, &nonce)) break;
          std::lock_guard<std::mutex> g(write_m_);
          if (relay_nonce_.empty()) break;
          relay_nonce_ = nonce;
          relay_counter_ = 0;
          break;
        }
        case LineKind::Text:
        case LineKind::Info:
        case LineKind::Warning:
        case LineKind::Error: {
          HeadsetMessage m;
          if (!ParseMessage(line, m)) break;
          if (m.kind == LineKind::Text) {
            if (rx - last_stats < cfg_.stats_every_s) break;
            last_stats = rx;
            Emit("headset.stats", {FStr("text", m.text)});
          } else if (m.kind == LineKind::Info) {
            if (StartsWith(m.text, "update: ")) {
              std::lock_guard<std::mutex> g(m_);
              st_.update = m.text.substr(8);
            }
            Emit("headset.info", {FStr("text", m.text)});
            if (fault && StartsWith(m.text, kReaderStarted)) end_fault();
          } else if (m.kind == LineKind::Warning) {
            if (StartsWith(m.text, "update failed: ")) {
              std::lock_guard<std::mutex> g(m_);
              st_.update = m.text;
            }
            Emit("headset.warning", {FStr("text", m.text)});
          } else {
            if (!m.code.empty()) {
              std::lock_guard<std::mutex> g(m_);
              st_.error_code = m.code;
              st_.error_text = m.text;
              fault = true;
            }
            if (m.code.empty())
              Emit("headset.error", {FStr("text", m.text)});
            else
              Emit("headset.error", {FStr("code", m.code), FStr("text", m.text)});
          }
          break;
        }
        default:
          break;
      }
    }
    in.erase(0, pos);
    if (in.size() > kMaxPending) {
      end_reason = "overflow";
      break;
    }
  }
  {
    std::lock_guard<std::mutex> g(write_m_);
    stream_ = nullptr;
    relay_ready_ = false;
  }
  s.Close();
  std::string id;
  {
    std::lock_guard<std::mutex> g(m_);
    id = st_.id;
    st_.hello = false;
    st_.relay = LinkRelay::None;
    st_.address.clear();
    st_.connected_at = -1;
    st_.state = wanted_ ? LinkState::Searching : LinkState::Idle;
    st_.search_since = platform::MonotonicSeconds();
  }
  Emit("link.ended", {FStr("id", id), FStr("reason", end_reason), FBool("hello", hello), FBool("frames", framed)});
  return true;
}

}  // namespace lhsync
