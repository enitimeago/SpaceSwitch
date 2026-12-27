#include "app/update_check.h"

#include "core/util/json.h"
#include "core/util/strings.h"
#include "platform/http.h"

namespace lhsync {

bool ParseVersion(const std::string &text, std::vector<int> &parts) {
  std::string t = text;
  if (!t.empty() && (t[0] == 'v' || t[0] == 'V')) t = t.substr(1);
  if (t.empty()) return false;
  std::vector<int> out;
  int cur = 0, digits = 0;
  for (size_t i = 0; i <= t.size(); i++) {
    if (i == t.size() || t[i] == '.') {
      if (digits == 0) return false;
      out.push_back(cur);
      cur = digits = 0;
      continue;
    }
    char ch = t[i];
    if (ch < '0' || ch > '9' || digits >= 9) return false;
    cur = cur * 10 + (ch - '0');
    digits++;
  }
  parts = out;
  return true;
}

int CompareVersions(const std::string &a, const std::string &b, bool *ok) {
  std::vector<int> pa, pb;
  bool good = ParseVersion(a, pa) && ParseVersion(b, pb);
  if (ok) *ok = good;
  if (!good) return 0;
  size_t n = pa.size() > pb.size() ? pa.size() : pb.size();
  for (size_t i = 0; i < n; i++) {
    int x = i < pa.size() ? pa[i] : 0, y = i < pb.size() ? pb[i] : 0;
    if (x != y) return x < y ? -1 : 1;
  }
  return 0;
}

std::string ReleasesLatestApiUrl(const std::string &api_base, const std::string &repository) {
  std::string base = api_base;
  while (!base.empty() && base.back() == '/') base.pop_back();
  return base + "/repos/" + repository + "/releases/latest";
}

std::string ReleasePageUrl(const std::string &repository) {
  return "https://github.com/" + repository + "/releases/latest";
}

UpdateResult UpdateFromBody(int status, const std::string &body, const std::string &current) {
  UpdateResult r;
  if (status != 200) {
    r.error = Fmt("http status %d", status);
    return r;
  }
  JVal v;
  if (!JParse(body, v) || v.t != JVal::Obj) {
    r.error = "response is no JSON object";
    return r;
  }
  const JVal *tag = v.get("tag_name");
  if (!tag || tag->t != JVal::Str) {
    r.error = "no tag_name";
    return r;
  }
  bool ok = false;
  int c = CompareVersions(tag->s, current, &ok);
  if (!ok) {
    r.error = "tag_name is no version";
    return r;
  }
  r.ok = true;
  r.version = tag->s;
  if (!r.version.empty() && (r.version[0] == 'v' || r.version[0] == 'V')) r.version = r.version.substr(1);
  r.newer = c > 0;
  return r;
}

UpdateResult CheckForUpdate(const std::string &api_base, const std::string &repository, const std::string &current) {
  platform::HttpResponse h =
      platform::HttpGet(ReleasesLatestApiUrl(api_base, repository), "LHSync/" + current, kGitHubAccept, 15.0);
  if (h.status == 0) {
    UpdateResult r;
    r.error = h.error;
    return r;
  }
  return UpdateFromBody(h.status, h.body, current);
}

}  // namespace lhsync
