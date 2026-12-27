// Relay key: the key of this PC for the controller relay, <data folder>/relay.key (64 hex digits and a line feed).
#pragma once
#include <string>

#include "core/link/protocol.h"

namespace lhsync {

extern const char kRelayKeyFile[];  // "relay.key"

// Reads the key of the folder. false when the file is absent or is not 64 hex digits.
bool LoadRelayKey(const std::string &dir, RelayKey &key);

// Reads the key of the folder; without one, writes a new random key. false when no key is read or written.
bool EnsureRelayKey(const std::string &dir, RelayKey &key);

}  // namespace lhsync
