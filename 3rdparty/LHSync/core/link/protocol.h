// Link protocol version 1 between headset part and service: parsers and formatters of every line kind.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/link/camera_frame.h"
#include "core/math/quat.h"
#include "core/math/vec.h"

namespace lhsync {

constexpr int kLinkVersion = 1;
constexpr int kLinkTcpPort = 47280;
constexpr int kLinkUdpPort = 47281;
extern const char kDiscoveryRequest[];  // "QLHS?"
extern const char kLinkProduct[];       // "QuestLHSync", the product token of the hello line
extern const char kUpdateRequest[];     // "R update": the PC asks a part whose hello says update=1 to update itself

enum class LineKind { Unknown, Hello, Calibration, Frame, Ping, Pong, Text, Info, Warning, Error, Relay, RelayNonce };

// Kind of a session line by its first character and the space after it.
LineKind KindOf(const std::string &line);

// ' ' to '_' (EncodeValue) and back (DecodeValue).
std::string EncodeValue(const std::string &v);
std::string DecodeValue(const std::string &v);

struct DiscoveryReply {
  int version = kLinkVersion;
  std::string serial;
  int tcp_port = kLinkTcpPort;
  std::string model;              // "" when absent
  std::string state;              // "idle", "capturing", or "" when absent
  bool has_peers = false;         // a peers= field is present
  std::vector<std::string> peers; // peers=<ip,ip,...>; "-" gives an empty list
  std::string part;               // part=<version>, "" when absent
};
// false unless the text starts with "QLHS", a version, a serial and a TCP port. A port of 0 reads as 47280.
bool ParseDiscoveryReply(const std::string &text, DiscoveryReply &out);
std::string FormatDiscoveryReply(const DiscoveryReply &r);

struct LinkHello {
  int version = kLinkVersion;
  std::string serial, model, fw, module;  // "" when absent
  std::string part, codename;             // optional additions, "" when absent
  bool update = false;                    // update=1: the part updates itself on kUpdateRequest
  int input = -1;     // input=: -1 absent (the part has no controller relay), 0 it holds no relay key, 1 it holds one
  std::string nonce;  // nonce=: 32 hex digits, the part's first nonce of this connection; "" when absent
};
// false unless the line starts with "H QuestLHSync <version>".
bool ParseHello(const std::string &line, LinkHello &out);
std::string FormatHello(const LinkHello &h);
// Version of the headset part: `part`; without it `module` less its leading 'v' (a QuestLHSync 1.x part sends no part=,
// and its module version is its version).
std::string HelloPartVersion(const LinkHello &h);

struct CalibrationHeader {
  int64_t len = 0;   // bytes, 1 ..< 64 MiB
  std::string name;  // "" when absent
};
bool ParseCalibrationHeader(const std::string &line, CalibrationHeader &out);
std::string FormatCalibrationHeader(const CalibrationHeader &c);

// F line. Spots are read until nblobs are read or one does not parse.
bool ParseFrame(const char *line, CameraFrame &out);
std::string FormatFrame(const CameraFrame &f);

struct ClockPing {
  uint32_t seq = 0;
  int64_t pc_ns = 0;  // ns, PC clock at sending
};
bool ParsePing(const std::string &line, ClockPing &out);
std::string FormatPing(const ClockPing &p);

struct ClockPong {
  uint32_t seq = 0;
  int64_t pc_ns = 0;    // ns, the ping's PC time
  int64_t mono_ns = 0;  // ns, headset CLOCK_MONOTONIC at answering
};
bool ParsePong(const std::string &line, ClockPong &out);
std::string FormatPong(const ClockPong &q);

struct HeadsetMessage {
  LineKind kind = LineKind::Text;  // Text, Info, Warning or Error
  std::string code;  // E lines: a first word of lower-case letters, digits and '_' with at least one '_'; else ""
  std::string text;  // the rest of the line
};
bool ParseMessage(const std::string &line, HeadsetMessage &out);

// Controller relay: a line of the PC is a text, a space and the text's code (RelayCode) under the part's newest nonce
// (the hello's, then that of each "N <nonce>" line) and the count of the PC's relay lines under that nonce before it.
constexpr size_t kRelayKeyBytes = 32;
constexpr size_t kRelayNonceBytes = 16;
constexpr size_t kRelayCodeDigits = 16;
using RelayKey = std::array<uint8_t, kRelayKeyBytes>;

// Bits of RelayHand::buttons.
enum RelayButton : uint32_t {
  kRelaySystem = 1,
  kRelayA = 2,
  kRelayB = 4,
  kRelayThumbstick = 8,     // thumbstick click
  kRelayTrackpad = 16,      // trackpad click
  kRelayTrigger = 32,       // trigger click
  kRelayTrackpadTouch = 64,
  kRelayCharging = 128,
};

struct RelayHand {
  int hand = 0;          // 0 left, 1 right
  V3 p;                  // m, pose of the controller in the space of the PC runtime's HMD poses
  Quat q;
  uint32_t buttons = 0;  // RelayButton bits
  float trigger = 0, grip = 0;     // 0 .. 1
  float stick_x = 0, stick_y = 0;  // -1 .. 1
  float pad_x = 0, pad_y = 0;      // -1 .. 1
  float battery = -1;              // 0 .. 1; -1 unknown
};

// true when nonce is kRelayNonceBytes bytes in hex digits.
bool ValidRelayNonce(const std::string &nonce_hex);
// kRelayCodeDigits hex digits: the first 8 bytes of HMAC-SHA-256(key, nonce bytes + counter in 8 bytes, most
// significant first + text); "" when the nonce is not valid.
std::string RelayCode(const RelayKey &key, const std::string &nonce_hex, uint64_t counter, const std::string &text);
// text + " " + its code.
std::string SignRelayLine(const RelayKey &key, const std::string &nonce_hex, uint64_t counter, const std::string &text);
// true when line is a text, a space and the text's code; *text gets the text.
bool CheckRelayLine(const RelayKey &key, const std::string &nonce_hex, uint64_t counter, const std::string &line,
                    std::string *text);

extern const char kRelayHello[];  // "K": the first relay line of the PC after a hello
// "M <px> <py> <pz> <qw> <qx> <qy> <qz>": the pose of the PC runtime's HMD.
std::string FormatRelayHead(V3 p, const Quat &q);
bool ParseRelayHead(const std::string &text, V3 &p, Quat &q);
// "X <hand> <px> <py> <pz> <qw> <qx> <qy> <qz> <buttons> <trigger> <grip> <stick x> <stick y> <pad x> <pad y>
// <battery>".
std::string FormatRelayHand(const RelayHand &h);
bool ParseRelayHand(const std::string &text, RelayHand &out);
// "D <hand>": the controller of the hand left.
std::string FormatRelayRelease(int hand);
bool ParseRelayRelease(const std::string &text, int &hand);
// The headset part's answer to kRelayHello: "K 1" (the key matches) or "K 0". false for any other line.
bool ParseRelayReply(const std::string &line, bool *accepted);
// "N <nonce>" from the headset part: its new nonce (32 hex digits). false for any other line.
bool ParseRelayNonce(const std::string &line, std::string *nonce_hex);

}  // namespace lhsync
