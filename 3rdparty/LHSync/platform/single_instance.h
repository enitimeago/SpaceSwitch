// One instance per user: the first process holds a name; a later process that tries it signals the first.
#pragma once
#include <functional>
#include <memory>
#include <string>

namespace lhsync {
namespace platform {

// Instance name of the app for the current user: "LHSync-app" (Windows), "lhsync-app-<uid>" (Linux).
std::string AppInstanceName();

class SingleInstance {
 public:
  SingleInstance();
  ~SingleInstance();  // Release()
  SingleInstance(const SingleInstance &) = delete;
  SingleInstance &operator=(const SingleInstance &) = delete;

  // true: this object now holds the name, and on_signal runs on a background thread at each later attempt.
  bool Acquire(const std::string &name, std::function<void()> on_signal, std::string *error = nullptr);
  void Release();
  bool held() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace platform
}  // namespace lhsync
