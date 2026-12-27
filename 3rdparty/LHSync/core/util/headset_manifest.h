// The headset modules' manifests: the text of each headsets/<id>/headset.json, written into the build by
// headsets/CMakeLists.txt (library lhsync_manifests).
#pragma once
#include <cstddef>

namespace lhsync {

struct HeadsetManifest {
  const char *id;    // the directory name
  const char *json;  // the text of headset.json
};

// The manifests in directory-name order; *count entries, then {nullptr, nullptr}.
const HeadsetManifest *HeadsetManifests(size_t *count);

}  // namespace lhsync
