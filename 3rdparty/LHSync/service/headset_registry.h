// Headset registry (headsets.json) and the order in which headset candidates are tried.
#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/util/event.h"

namespace lhsync {

struct RegistryEntry {
  std::string id;
  std::string model;
  std::string address;
  std::string streamer;
  int64_t last_used = 0;
};

class HeadsetRegistry {
 public:
  static constexpr size_t kMaxEntries = 8;

  // Reads path. Absent file: empty registry, true.
  bool Load(const std::string &path, EventSink *events);
  // Writes the file through headsets.json.tmp. false when the write fails or there is no path.
  bool Save();

  const std::vector<RegistryEntry> &entries() const { return entries_; }
  // The headset chosen for a streamer id; "" for automatic.
  std::string Choice(const std::string &streamer) const;
  // id "" or "auto": automatic.
  void SetChoice(const std::string &streamer, const std::string &id);
  // Puts the headset first.
  void Remember(const RegistryEntry &e);
  // The JSON text of the file.
  std::string Text() const;

 private:
  std::string path_;
  bool invalid_ = false;
  std::vector<RegistryEntry> entries_;
  std::vector<std::pair<std::string, std::string>> choice_;  // streamer id, headset id
};

// A headset the search can try.
struct HeadsetCandidate {
  std::string address;  // "a.b.c.d"
  int port = 0;         // TCP port of the session
  std::string id;       // device id; "" when unknown
  std::string serial;   // from the discovery reply; "" when unknown. Kept in memory only.
  std::string model;    // "" when unknown
  bool replied = false; // answered the discovery request
  int reply_index = 0;  // order of the reply (or of the entry for candidates that did not reply)
  std::vector<std::string> peers;  // the reply's peers= list
  std::string part;     // the reply's part= field
  std::string picked_by;  // rule that placed it: choice, peers, model, last_used, remembered, reply
};

// "a.b.c.d" when port is default_port, else "a.b.c.d:port".
std::string EndpointText(const std::string &address, int port, int default_port);
// Splits "host" or "host:port"; port is default_port when absent. false for an empty host or a bad port.
bool SplitEndpoint(const std::string &text, int default_port, std::string *host, int *port);

struct CandidateContext {
  std::string choice;                        // headset id chosen for the streamer; "" automatic
  std::vector<std::string> local_addresses;  // this PC's IPv4 addresses
  std::string hmd_model;                     // model name the manifests find in the host's HMD strings; "" none
  std::string streamer;                      // streamer id
  std::set<std::string> quiet;               // endpoints ("a.b.c.d:port") that gave way for sending no camera frame
};

// Orders the candidates and sets picked_by.
void OrderCandidates(std::vector<HeadsetCandidate> &candidates, const HeadsetRegistry &registry,
                     const CandidateContext &ctx);

}  // namespace lhsync
