// Random numbers of the simulator: std::mt19937_64 with explicit arithmetic for each distribution; one seed gives the
// same sequence with every standard library.
#pragma once
#include <cmath>
#include <cstdint>
#include <random>
#include <string>

namespace lhsync {
namespace sim {

class Rng {
 public:
  // One stream per noise source: the seed and the source's name (FNV-1a) seed the generator.
  Rng(uint64_t seed, const std::string &name) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : name) {
      h ^= c;
      h *= 1099511628211ull;
    }
    g_.seed(seed ^ h);
  }
  // Uniform in [0, 1): the top 53 bits of one draw.
  double Uniform() { return (double)(g_() >> 11) * (1.0 / 9007199254740992.0); }
  // Uniform in [a, b).
  double Uniform(double a, double b) { return a + (b - a) * Uniform(); }
  // Normal with mean 0 and standard deviation sd: Box-Muller, one value per two draws.
  double Normal(double sd) {
    double u1 = 1.0 - Uniform(), u2 = Uniform();
    return sd * std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
  }
  // Exponential with the given mean.
  double Exponential(double mean) { return -mean * std::log(1.0 - Uniform()); }
  // Integer in [0, n).
  int Below(int n) { return n <= 0 ? 0 : (int)(Uniform() * n); }

 private:
  std::mt19937_64 g_;
};

}  // namespace sim
}  // namespace lhsync
