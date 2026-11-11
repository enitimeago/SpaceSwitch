#include "ExternalLoadFence.h"
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstdlib>
void check(bool b) { if (!b) std::exit(1); }
int main() {
  qlhs::ExternalLoadFence fence;
  std::atomic<bool> copying{false}, release{false}, stopped{false};
  int sequence = 0, status = 0;
  bool relations = true;
  std::thread writer([&] {
    fence.CommitIfRunning([&] {
      ++sequence; copying = true;
      while (!release.load()) std::this_thread::yield(); // Deliberate test pause inside commit.
      status = 1; ++sequence;
    });
  });
  while (!copying.load()) std::this_thread::yield();
  std::thread loader([&] {
    fence.Stop([&] { relations = false; });
    // Standalone Init may start only after notification returns.
    check(sequence == 2); sequence = 0; status = 99; stopped = true;
  });
  release = true; writer.join(); loader.join();
  check(stopped && !relations);
  // Worker that prepared status before the load cannot commit or re-enable afterwards.
  check(!fence.CommitIfRunning([&] { status = 2; relations = true; ++sequence; }));
  check(status == 99 && sequence == 0 && !relations);
  std::puts("late-load publication and enable fence passed");
}
