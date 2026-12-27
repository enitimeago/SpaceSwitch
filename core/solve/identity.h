// Station identity by rotor period.
#pragma once
#include <vector>

namespace lhsync {

// A short frame a station was in view of: camera, frame time on the headset's clock (s), whether it was seen.
struct InView { int cam; double g; bool seen; };

// Scores the frames s (sorted by camera, then time) against each rotor period of tau with the frame period P (s): sc[i]
// for tau[i].
bool SeenScores(const std::vector<InView> &s, const std::vector<double> &tau, double P, std::vector<double> &sc);

}  // namespace lhsync
