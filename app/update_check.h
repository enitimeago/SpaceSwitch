// Update check: one GET of <api base>/repos/<repository>/releases/latest; tag_name compared with this version.
#pragma once
#include <string>
#include <vector>

namespace lhsync {

#ifndef LHSYNC_REPOSITORY
#define LHSYNC_REPOSITORY "LHSync/LHSync"
#endif

constexpr const char *kGitHubApi = "https://api.github.com";
constexpr const char *kGitHubAccept = "application/vnd.github+json";

// Dotted numbers with an optional leading 'v' or 'V' ("2.0.1", "v10.0"). false for any other text.
bool ParseVersion(const std::string &text, std::vector<int> &parts);
// -1, 0, 1 as a < b, a == b, a > b; missing parts count as 0. false in *ok when either is malformed.
int CompareVersions(const std::string &a, const std::string &b, bool *ok = nullptr);

// <api_base>/repos/<repository>/releases/latest
std::string ReleasesLatestApiUrl(const std::string &api_base, const std::string &repository);
// https://github.com/<repository>/releases/latest
std::string ReleasePageUrl(const std::string &repository);

struct UpdateResult {
  bool ok = false;           // a release was read
  bool newer = false;        // its tag is newer than the current version
  std::string version;       // tag_name without a leading 'v'
  std::string error;
};

// GET with User-Agent LHSync/<current> and Accept kGitHubAccept; timeout 15 s.
UpdateResult CheckForUpdate(const std::string &api_base, const std::string &repository, const std::string &current);

// The result of a response body (exposed for tests).
UpdateResult UpdateFromBody(int status, const std::string &body, const std::string &current);

}  // namespace lhsync
