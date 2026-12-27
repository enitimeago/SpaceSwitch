#include "relay.h"

#include <errno.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

namespace lhsync {

namespace {

// Bits of the buttons field of an X line.
constexpr uint32_t kSystem = 1, kA = 2, kB = 4, kStick = 8, kPad = 16, kTrigger = 32, kPadTouch = 64, kCharging = 128;

constexpr double kPi = 3.141592653589793;
constexpr double kRepostS = 1.0;     // s between the pose posts of a released controller
constexpr int kRolePriority = 1000;  // Prop_ControllerHandSelectionPriority_Int32 when live; its negative when released

void Log(const char *fmt, ...) {
  char b[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  if (vr::VRDriverLog()) vr::VRDriverLog()->Log((std::string("lhsync relay: ") + b).c_str());
}

double Now() {
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

struct Q {
  double w = 1, x = 0, y = 0, z = 0;
};

Q Mul(const Q &a, const Q &b) {
  return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

Q Conj(const Q &q) { return {q.w, -q.x, -q.y, -q.z}; }

Q FromArray(const double q[4]) { return {q[0], q[1], q[2], q[3]}; }

// Angle between two unit quaternions (deg).
double AngleDeg(const Q &a, const Q &b) {
  Q d = Mul(Conj(a), b);
  double w = std::max(-1.0, std::min(1.0, std::fabs(d.w)));
  return 2 * std::acos(w) * 180.0 / kPi;
}

// q * v * conj(q) for a unit q.
void Rotate(const Q &q, const double v[3], double out[3]) {
  double cx = q.y * v[2] - q.z * v[1], cy = q.z * v[0] - q.x * v[2], cz = q.x * v[1] - q.y * v[0];
  double dx = q.y * cz - q.z * cy, dy = q.z * cx - q.x * cz, dz = q.x * cy - q.y * cx;
  out[0] = v[0] + 2 * (q.w * cx + dx);
  out[1] = v[1] + 2 * (q.w * cy + dy);
  out[2] = v[2] + 2 * (q.w * cz + dz);
}

Q FromMatrix(const vr::HmdMatrix34_t &m) {
  Q q;
  double tr = m.m[0][0] + m.m[1][1] + m.m[2][2];
  if (tr > 0) {
    double s = std::sqrt(tr + 1.0) * 2;
    q = {0.25 * s, (m.m[2][1] - m.m[1][2]) / s, (m.m[0][2] - m.m[2][0]) / s, (m.m[1][0] - m.m[0][1]) / s};
  } else if (m.m[0][0] > m.m[1][1] && m.m[0][0] > m.m[2][2]) {
    double s = std::sqrt(1.0 + m.m[0][0] - m.m[1][1] - m.m[2][2]) * 2;
    q = {(m.m[2][1] - m.m[1][2]) / s, 0.25 * s, (m.m[0][1] + m.m[1][0]) / s, (m.m[0][2] + m.m[2][0]) / s};
  } else if (m.m[1][1] > m.m[2][2]) {
    double s = std::sqrt(1.0 + m.m[1][1] - m.m[0][0] - m.m[2][2]) * 2;
    q = {(m.m[0][2] - m.m[2][0]) / s, (m.m[0][1] + m.m[1][0]) / s, 0.25 * s, (m.m[1][2] + m.m[2][1]) / s};
  } else {
    double s = std::sqrt(1.0 + m.m[2][2] - m.m[0][0] - m.m[1][1]) * 2;
    q = {(m.m[1][0] - m.m[0][1]) / s, (m.m[0][2] + m.m[2][0]) / s, (m.m[1][2] + m.m[2][1]) / s, 0.25 * s};
  }
  return q;
}

constexpr double kMaxMetres = 100;  // m, largest coordinate of a pose that is taken

// true for a position within kMaxMetres of the origin on each axis and a quaternion of a length within 5 % of 1; q is
// then set to length 1.
bool ValidPose(const double p[3], double q[4]) {
  for (int i = 0; i < 3; i++)
    if (!(std::fabs(p[i]) <= kMaxMetres)) return false;
  double n = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
  if (!std::isfinite(n) || std::fabs(n - 1) > 0.1) return false;
  n = std::sqrt(n);
  for (int i = 0; i < 4; i++) q[i] /= n;
  return true;
}

// Reads count numbers (digits with an optional sign and point, a space before each) into v without the C locale; true
// when the text is exactly those.
bool Numbers(const char *s, double *v, int count) {
  for (int k = 0; k < count; k++) {
    if (*s++ != ' ') return false;
    bool neg = false;
    if (*s == '-' || *s == '+') neg = *s++ == '-';
    double whole = 0, frac = 0, div = 1;
    int digits = 0;
    for (; *s >= '0' && *s <= '9'; s++, digits++) whole = whole * 10 + (*s - '0');
    if (*s == '.')
      for (s++; *s >= '0' && *s <= '9'; s++, digits++) {
        frac = frac * 10 + (*s - '0');
        div *= 10;
      }
    if (digits == 0 || digits > 30) return false;
    v[k] = neg ? -(whole + frac / div) : whole + frac / div;
  }
  return *s == 0;
}

float Clamp(float v, float lo, float hi) { return std::isfinite(v) ? std::max(lo, std::min(hi, v)) : 0; }

// Pose of the pointer against the controller's pose: 40 degrees down, 5 degrees to the hand's side.
vr::HmdMatrix34_t AimOffset(bool right) {
  constexpr double d = kPi / 180.0;
  double side = right ? 1.0 : -1.0;
  double cx = std::cos(-40 * d), sx = std::sin(-40 * d);
  double cy = std::cos(5 * side * d), sy = std::sin(5 * side * d);
  vr::HmdMatrix34_t m{};
  m.m[0][0] = (float)cy;
  m.m[0][1] = 0;
  m.m[0][2] = (float)sy;
  m.m[1][0] = (float)(sx * sy);
  m.m[1][1] = (float)cx;
  m.m[1][2] = (float)(-sx * cy);
  m.m[2][0] = (float)(-cx * sy);
  m.m[2][1] = (float)sx;
  m.m[2][2] = (float)(cx * cy);
  m.m[0][3] = (float)(-0.006 * side);
  m.m[1][3] = -0.015f;
  m.m[2][3] = 0.020f;
  return m;
}

}  // namespace

Relay::Relay() : devices_{Device(0), Device(1)} {
  for (auto &h : held_) h = 0;
}

Relay::~Relay() { Stop(); }

void Relay::Stop() {
  std::lock_guard<std::mutex> g(start_m_);
  run_ = false;
  if (thread_.joinable()) thread_.join();
  int fd = pending_fd_.exchange(-1);
  if (fd >= 0) close(fd);
}

void Relay::Attach(int fd) {
  int old = pending_fd_.exchange(fd);
  if (old >= 0) close(old);
  std::lock_guard<std::mutex> g(start_m_);
  if (run_) return;
  run_ = true;
  thread_ = std::thread(&Relay::Serve, this);
}

void Relay::ReleaseAll() {
  std::lock_guard<std::mutex> g(m_);
  for (int h = 0; h < kHands; h++) {
    hand_[h].have = false;
    held_[h] = 0;
  }
  head_.have = false;
}

void Relay::Serve() {
  int fd = -1;
  std::string in;
  while (run_) {
    int next = pending_fd_.exchange(-1);
    if (next >= 0) {
      if (fd >= 0) close(fd);
      fd = next;
      in.clear();
      ReleaseAll();
      connected_ = true;
      Log("lhsyncd connected");
    }
    if (fd < 0) {
      poll(nullptr, 0, 50);
      continue;
    }
    pollfd pf{fd, POLLIN, 0};
    int r = poll(&pf, 1, 100);
    if (r == 0 || (r < 0 && errno == EINTR)) continue;
    char buf[4096];
    ssize_t n = r > 0 ? recv(fd, buf, sizeof buf, 0) : -1;
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (n <= 0) {
      close(fd);
      fd = -1;
      connected_ = false;
      ReleaseAll();
      Log("lhsyncd left");
      continue;
    }
    double now = Now();
    in.append(buf, (size_t)n);
    size_t pos = 0, end;
    while ((end = in.find('\n', pos)) != std::string::npos) {
      in[end] = 0;
      Line(in.c_str() + pos, now);
      pos = end + 1;
    }
    in.erase(0, pos);
    if (in.size() > sizeof buf) in.clear();
  }
  if (fd >= 0) close(fd);
  int next = pending_fd_.exchange(-1);
  if (next >= 0) close(next);
  connected_ = false;
}

void Relay::Line(const char *line, double now) {
  double v[16];
  if (line[0] == 'M' && line[1] == ' ') {
    Head h;
    if (!Numbers(line + 1, v, 7)) return;
    for (int i = 0; i < 3; i++) h.p[i] = v[i];
    for (int i = 0; i < 4; i++) h.q[i] = v[3 + i];
    if (!ValidPose(h.p, h.q)) return;
    h.have = true;
    h.rx = now;
    std::lock_guard<std::mutex> g(m_);
    head_ = h;
  } else if (line[0] == 'X' && line[1] == ' ') {
    Sample s;
    if (!Numbers(line + 1, v, 16) || (v[0] != 0 && v[0] != 1) || !(v[8] >= 0 && v[8] <= 4294967295.0)) return;
    int hand = (int)v[0];
    for (int i = 0; i < 3; i++) s.p[i] = v[1 + i];
    for (int i = 0; i < 4; i++) s.q[i] = v[4 + i];
    if (!ValidPose(s.p, s.q)) return;
    s.have = true;
    s.rx = now;
    s.buttons = (uint32_t)v[8];
    s.trigger = Clamp((float)v[9], 0, 1);
    s.grip = Clamp((float)v[10], 0, 1);
    s.stick_x = Clamp((float)v[11], -1, 1);
    s.stick_y = Clamp((float)v[12], -1, 1);
    s.pad_x = Clamp((float)v[13], -1, 1);
    s.pad_y = Clamp((float)v[14], -1, 1);
    s.battery = v[15] >= 0 ? (float)std::min(1.0, v[15]) : -1.f;
    held_[hand].fetch_or(s.buttons);
    std::lock_guard<std::mutex> g(m_);
    hand_[hand] = s;
  } else if (line[0] == 'D' && line[1] == ' ') {
    if (!Numbers(line + 1, v, 1) || (v[0] != 0 && v[0] != 1)) return;
    int hand = (int)v[0];
    std::lock_guard<std::mutex> g(m_);
    hand_[hand].have = false;
    held_[hand] = 0;
  } else {
    return;
  }
  if (now - last_line_ >= kGapS) realign_ = true;
  last_line_ = now;
}

void Relay::RunFrame() {
  if (!connected_ && !added_[0] && !added_[1]) return;
  Sample s[kHands];
  Head head;
  {
    std::lock_guard<std::mutex> g(m_);
    for (int h = 0; h < kHands; h++) s[h] = hand_[h];
    head = head_;
  }
  double now = Now();
  bool link = connected_;
  bool fresh[kHands];
  for (int h = 0; h < kHands; h++) {
    fresh[h] = link && s[h].have && now - s[h].rx < kStaleS;
    if (!fresh[h] || added_[h] || now < add_at_[h]) continue;
    added_[h] = vr::VRServerDriverHost()->TrackedDeviceAdded(devices_[h].Serial(), vr::TrackedDeviceClass_Controller,
                                                             &devices_[h]);
    if (added_[h]) continue;
    add_at_[h] = now + kAddRetryS;
    Log("TrackedDeviceAdded failed for %s", devices_[h].Serial());
  }
  if (!added_[0] && !added_[1]) return;
  if (!link || realign_.exchange(false)) {
    xf_valid_ = false;
    wait_since_ = 0;
  }

  vr::TrackedDevicePose_t hmd{};
  vr::VRServerDriverHost()->GetRawTrackedDevicePoses(0.f, &hmd, 1);
  Q fq;
  double fp[3] = {0, 0, 0};
  if (hmd.bPoseIsValid) {
    fq = FromMatrix(hmd.mDeviceToAbsoluteTracking);
    for (int i = 0; i < 3; i++) fp[i] = hmd.mDeviceToAbsoluteTracking.m[i][3];
    // The head's speed between two poses kStillStepS or more apart.
    double dt = hmd_prev_ ? now - hmd_prev_t_ : 0;
    if (hmd_prev_ && dt >= kStillStepS && dt < 0.5) {
      double dx = fp[0] - hmd_prev_p_[0], dy = fp[1] - hmd_prev_p_[1], dz = fp[2] - hmd_prev_p_[2];
      bool still = std::sqrt(dx * dx + dy * dy + dz * dz) / dt < kStillMps &&
                   AngleDeg(FromArray(hmd_prev_q_), fq) / dt < kStillDps;
      if (!still) still_since_ = 0;
      else if (still_since_ == 0) still_since_ = now;
    }
    if (!hmd_prev_ || dt >= kStillStepS) {
      hmd_prev_ = true;
      hmd_prev_t_ = now;
      hmd_prev_q_[0] = fq.w;
      hmd_prev_q_[1] = fq.x;
      hmd_prev_q_[2] = fq.y;
      hmd_prev_q_[3] = fq.z;
      for (int i = 0; i < 3; i++) hmd_prev_p_[i] = fp[i];
    }
  } else {
    hmd_prev_ = false;
    still_since_ = 0;
  }

  // The alignment T (PC space to headset space) from the two poses of the one head: T.q = headset q * conj(PC q),
  // T.p = headset p - T.q * PC p.
  if (hmd.bPoseIsValid && head.have && now - head.rx < kHeadFreshS && (fresh[0] || fresh[1])) {
    Q tq = Mul(fq, Conj(FromArray(head.q)));
    double tp[3];
    Rotate(tq, head.p, tp);
    for (int i = 0; i < 3; i++) tp[i] = fp[i] - tp[i];
    double still_for = still_since_ ? now - still_since_ : 0;
    bool take = false;
    if (xf_valid_) {
      if (still_for >= kStillRealignS) {
        double dx = tp[0] - xf_p_[0], dy = tp[1] - xf_p_[1], dz = tp[2] - xf_p_[2];
        take = std::sqrt(dx * dx + dy * dy + dz * dz) > kRealignM || AngleDeg(FromArray(xf_q_), tq) > kRealignDeg;
        if (take) {
          still_since_ = now;
          Log("alignment to the PC's space changed");
        }
      }
    } else {
      take = still_for >= kStillAlignS;
      if (!take) {
        if (wait_since_ == 0) {
          wait_since_ = now;
          Log("waiting for a still head");
        }
        take = now - wait_since_ >= kForceAlignS;
      }
      if (take) Log("aligned to the PC's space");
    }
    if (take && std::isfinite(tp[0] + tp[1] + tp[2] + tq.w + tq.x + tq.y + tq.z)) {
      xf_q_[0] = tq.w;
      xf_q_[1] = tq.x;
      xf_q_[2] = tq.y;
      xf_q_[3] = tq.z;
      for (int i = 0; i < 3; i++) xf_p_[i] = tp[i];
      xf_valid_ = true;
      wait_since_ = 0;
    }
  }

  for (int h = 0; h < kHands; h++) {
    if (!added_[h]) continue;
    bool live = fresh[h] && xf_valid_;
    double wp[3] = {0, 0, 0}, wq[4] = {1, 0, 0, 0};
    if (live) {
      Q tq = FromArray(xf_q_);
      Rotate(tq, s[h].p, wp);
      for (int i = 0; i < 3; i++) wp[i] += xf_p_[i];
      Q q = Mul(tq, FromArray(s[h].q));
      wq[0] = q.w;
      wq[1] = q.x;
      wq[2] = q.y;
      wq[3] = q.z;
    }
    devices_[h].Tick(s[h], live, wp, wq, held_[h].exchange(0), now);
  }
}

// ---------------------------------------------------------------------------------------------------- Relay::Device

Relay::Device::Device(int hand) : hand_(hand) {
  pose_.qWorldFromDriverRotation.w = 1;
  pose_.qDriverFromHeadRotation.w = 1;
  pose_.qRotation.w = 1;
  pose_.result = vr::TrackingResult_Uninitialized;
}

const char *Relay::Device::Serial() const { return hand_ == 0 ? "LHSYNC-RELAY-LEFT" : "LHSYNC-RELAY-RIGHT"; }

void Relay::Device::Bool(vr::VRInputComponentHandle_t h, bool v) {
  if (h) vr::VRDriverInput()->UpdateBooleanComponent(h, v, 0);
}

void Relay::Device::Scalar(vr::VRInputComponentHandle_t h, float v) {
  if (h) vr::VRDriverInput()->UpdateScalarComponent(h, v, 0);
}

void Relay::Device::SetRole(bool claim) {
  if (container_ == vr::k_ulInvalidPropertyContainer || claim == claiming_) return;
  claiming_ = claim;
  int32_t role = hand_ == 0 ? vr::TrackedControllerRole_LeftHand : vr::TrackedControllerRole_RightHand;
  vr::VRProperties()->SetInt32Property(container_, vr::Prop_ControllerRoleHint_Int32,
                                       claim ? role : (int32_t)vr::TrackedControllerRole_OptOut);
  vr::VRProperties()->SetInt32Property(container_, vr::Prop_ControllerHandSelectionPriority_Int32,
                                       claim ? kRolePriority : -kRolePriority);
}

void Relay::Device::Release() {
  for (vr::VRInputComponentHandle_t h : {system_click_, system_touch_, a_click_, a_touch_, b_click_, b_touch_,
                                         trigger_click_, trigger_touch_, grip_click_, grip_touch_, stick_click_,
                                         stick_touch_, pad_touch_, pad_click_})
    Bool(h, false);
  for (vr::VRInputComponentHandle_t h : {trigger_value_, grip_value_, stick_x_, stick_y_, pad_x_, pad_y_}) Scalar(h, 0);
}

void Relay::Device::Tick(const Sample &s, bool live, const double wp[3], const double wq[4], uint32_t held,
                         double now) {
  if (index_ == vr::k_unTrackedDeviceIndexInvalid) return;
  if (!live) {
    if (live_) {
      live_ = false;
      posted_ = -1e18;
      Release();
      Log("%s released", Serial());
    }
    SetRole(false);
    if (now - posted_ < kRepostS) return;
    posted_ = now;
    vr::DriverPose_t p{};
    p.qWorldFromDriverRotation.w = 1;
    p.qDriverFromHeadRotation.w = 1;
    p.qRotation.w = 1;
    p.deviceIsConnected = false;
    p.poseIsValid = false;
    p.result = vr::TrackingResult_Uninitialized;
    pose_ = p;
    vr::VRServerDriverHost()->TrackedDevicePoseUpdated(index_, p, sizeof p);
    return;
  }
  if (!live_) {
    live_ = true;
    Log("%s live", Serial());
  }
  SetRole(true);

  vr::DriverPose_t p{};
  p.qWorldFromDriverRotation.w = 1;
  p.qDriverFromHeadRotation.w = 1;
  for (int i = 0; i < 3; i++) p.vecPosition[i] = wp[i];
  p.qRotation = {wq[0], wq[1], wq[2], wq[3]};
  p.deviceIsConnected = true;
  p.poseIsValid = true;
  p.result = vr::TrackingResult_Running_OK;
  pose_ = p;
  vr::VRServerDriverHost()->TrackedDevicePoseUpdated(index_, p, sizeof p);
  if (aim_) {
    vr::HmdMatrix34_t offset = AimOffset(hand_ == 1);
    vr::VRDriverInput()->UpdatePoseComponent(aim_, &offset, 0);
  }

  uint32_t b = s.buttons | held;
  bool system = b & kSystem, a = b & kA, bb = b & kB, stick = b & kStick, pad = b & kPad, trigger = b & kTrigger;
  Bool(system_click_, system);
  Bool(system_touch_, system);
  Bool(a_click_, a);
  Bool(a_touch_, a);
  Bool(b_click_, bb);
  Bool(b_touch_, bb);
  Scalar(trigger_value_, s.trigger);
  Bool(trigger_click_, trigger);
  Bool(trigger_touch_, s.trigger > 0.05f || trigger);
  Scalar(grip_value_, s.grip);
  Bool(grip_click_, s.grip >= 0.5f);
  Bool(grip_touch_, s.grip > 0.05f);
  Scalar(stick_x_, s.stick_x);
  Scalar(stick_y_, s.stick_y);
  Bool(stick_click_, stick);
  Bool(stick_touch_, stick || std::hypot(s.stick_x, s.stick_y) > 0.1f);
  Scalar(pad_x_, s.pad_x);
  Scalar(pad_y_, s.pad_y);
  Bool(pad_click_, pad);
  Bool(pad_touch_, pad || (b & kPadTouch));

  auto *props = vr::VRProperties();
  if (s.battery >= 0 && std::fabs(s.battery - battery_) > 0.001f) {
    if (battery_ < -1) props->SetBoolProperty(container_, vr::Prop_DeviceProvidesBatteryStatus_Bool, true);
    props->SetFloatProperty(container_, vr::Prop_DeviceBatteryPercentage_Float, s.battery);
    battery_ = s.battery;
  }
  bool charging = (s.buttons & kCharging) != 0;
  if (s.battery >= 0 && charging != charging_) {
    props->SetBoolProperty(container_, vr::Prop_DeviceIsCharging_Bool, charging);
    charging_ = charging;
  }
}

vr::EVRInitError Relay::Device::Activate(uint32_t id) {
  index_ = id;
  container_ = vr::VRProperties()->TrackedDeviceToPropertyContainer(id);
  if (container_ == vr::k_ulInvalidPropertyContainer) return vr::VRInitError_Driver_Failed;
  auto *props = vr::VRProperties();
  props->SetStringProperty(container_, vr::Prop_SerialNumber_String, Serial());
  props->SetStringProperty(container_, vr::Prop_TrackingSystemName_String, "lhsync");
  props->SetStringProperty(container_, vr::Prop_ModelNumber_String,
                           hand_ == 0 ? "LHSync relay controller, left" : "LHSync relay controller, right");
  props->SetStringProperty(container_, vr::Prop_ManufacturerName_String, "LHSync");
  props->SetStringProperty(container_, vr::Prop_ControllerType_String, "lhsync_controller");
  props->SetStringProperty(container_, vr::Prop_InputProfilePath_String,
                           "{lhsync_frame}/input/lhsync_controller_profile.json");
  props->SetStringProperty(container_, vr::Prop_RenderModelName_String,
                           hand_ == 0 ? "{indexcontroller}valve_controller_knu_1_0_left"
                                      : "{indexcontroller}valve_controller_knu_1_0_right");
  props->SetBoolProperty(container_, vr::Prop_DeviceProvidesBatteryStatus_Bool, false);
  props->SetBoolProperty(container_, vr::Prop_DeviceIsWireless_Bool, true);
  claiming_ = true;
  SetRole(false);

  auto *input = vr::VRDriverInput();
  auto boolean = [&](const char *path) {
    vr::VRInputComponentHandle_t h = 0;
    vr::EVRInputError e = input->CreateBooleanComponent(container_, path, &h);
    if (e != vr::VRInputError_None) Log("CreateBooleanComponent %s: error %d", path, (int)e);
    return h;
  };
  auto scalar = [&](const char *path, bool two_sided) {
    vr::VRInputComponentHandle_t h = 0;
    vr::EVRInputError e = input->CreateScalarComponent(
        container_, path, &h, vr::VRScalarType_Absolute,
        two_sided ? vr::VRScalarUnits_NormalizedTwoSided : vr::VRScalarUnits_NormalizedOneSided);
    if (e != vr::VRInputError_None) Log("CreateScalarComponent %s: error %d", path, (int)e);
    return h;
  };
  system_click_ = boolean("/input/system/click");
  system_touch_ = boolean("/input/system/touch");
  a_click_ = boolean("/input/a/click");
  a_touch_ = boolean("/input/a/touch");
  b_click_ = boolean("/input/b/click");
  b_touch_ = boolean("/input/b/touch");
  trigger_value_ = scalar("/input/trigger/value", false);
  trigger_click_ = boolean("/input/trigger/click");
  trigger_touch_ = boolean("/input/trigger/touch");
  grip_value_ = scalar("/input/grip/value", false);
  grip_click_ = boolean("/input/grip/click");
  grip_touch_ = boolean("/input/grip/touch");
  stick_x_ = scalar("/input/thumbstick/x", true);
  stick_y_ = scalar("/input/thumbstick/y", true);
  stick_click_ = boolean("/input/thumbstick/click");
  stick_touch_ = boolean("/input/thumbstick/touch");
  pad_x_ = scalar("/input/trackpad/x", true);
  pad_y_ = scalar("/input/trackpad/y", true);
  pad_touch_ = boolean("/input/trackpad/touch");
  pad_click_ = boolean("/input/trackpad/click");
  vr::EVRInputError e = input->CreatePoseComponent(container_, "/pose/aim", &aim_);
  if (e != vr::VRInputError_None) Log("CreatePoseComponent /pose/aim: error %d", (int)e);
  if (aim_) {
    vr::HmdMatrix34_t offset = AimOffset(hand_ == 1);
    input->UpdatePoseComponent(aim_, &offset, 0);
  }
  e = input->CreateHapticComponent(container_, "/output/haptic", &haptic_);
  if (e != vr::VRInputError_None) Log("CreateHapticComponent /output/haptic: error %d", (int)e);
  Release();
  Log("%s is device %u", Serial(), id);
  return vr::VRInitError_None;
}

void Relay::Device::Deactivate() {
  index_ = vr::k_unTrackedDeviceIndexInvalid;
  container_ = vr::k_ulInvalidPropertyContainer;
}

void Relay::Device::DebugRequest(const char *, char *response, uint32_t size) {
  if (response && size) snprintf(response, size, "live=%d", live_ ? 1 : 0);
}

}  // namespace lhsync
