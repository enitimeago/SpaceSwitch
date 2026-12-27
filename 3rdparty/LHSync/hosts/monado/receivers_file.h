// The receiver each device is on, as LHSync's base station driver notes it while it runs (hosts/lighthouse_shim).
#pragma once
#include <map>
#include <string>

namespace lhsync {
namespace monado {

// The dongle or receiver each device is on, by serial, from a JSON object of strings; empty without the file.
std::map<std::string, std::string> ReadReceiversFile(const std::string &path);

}  // namespace monado
}  // namespace lhsync
