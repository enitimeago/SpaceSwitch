#include "core/util/sha256.h"

#include <cstring>

namespace lhsync {

namespace {

const uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

uint32_t Rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

struct State {
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  uint8_t block[64];
  size_t fill = 0;     // bytes in block
  uint64_t total = 0;  // bytes added
};

void Compress(State &s) {
  uint32_t w[64];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)s.block[4 * i] << 24 | (uint32_t)s.block[4 * i + 1] << 16 | (uint32_t)s.block[4 * i + 2] << 8 |
           (uint32_t)s.block[4 * i + 3];
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = s.h[0], b = s.h[1], c = s.h[2], d = s.h[3], e = s.h[4], f = s.h[5], g = s.h[6], h = s.h[7];
  for (int i = 0; i < 64; i++) {
    uint32_t t1 = h + (Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
    uint32_t t2 = (Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  s.h[0] += a;
  s.h[1] += b;
  s.h[2] += c;
  s.h[3] += d;
  s.h[4] += e;
  s.h[5] += f;
  s.h[6] += g;
  s.h[7] += h;
}

void Add(State &s, const void *data, size_t size) {
  const uint8_t *p = (const uint8_t *)data;
  s.total += size;
  while (size > 0) {
    size_t n = 64 - s.fill;
    if (n > size) n = size;
    memcpy(s.block + s.fill, p, n);
    s.fill += n;
    p += n;
    size -= n;
    if (s.fill == 64) {
      Compress(s);
      s.fill = 0;
    }
  }
}

Sha256Digest Finish(State &s) {
  uint64_t bits = s.total * 8;
  const uint8_t one = 0x80, zero = 0;
  Add(s, &one, 1);
  while (s.fill != 56) Add(s, &zero, 1);
  uint8_t len[8];
  for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
  Add(s, len, 8);
  Sha256Digest out;
  for (int i = 0; i < 8; i++) {
    out[4 * i] = (uint8_t)(s.h[i] >> 24);
    out[4 * i + 1] = (uint8_t)(s.h[i] >> 16);
    out[4 * i + 2] = (uint8_t)(s.h[i] >> 8);
    out[4 * i + 3] = (uint8_t)s.h[i];
  }
  return out;
}

int HexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

}  // namespace

Sha256Digest Sha256(const void *data, size_t size) {
  State s;
  Add(s, data, size);
  return Finish(s);
}

Sha256Digest HmacSha256(const void *key, size_t key_size, const void *data, size_t size) {
  uint8_t k[64] = {0};
  if (key_size > 64) {
    Sha256Digest d = Sha256(key, key_size);
    memcpy(k, d.data(), d.size());
  } else if (key_size > 0) {
    memcpy(k, key, key_size);
  }
  uint8_t pad[64];
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
  State inner;
  Add(inner, pad, 64);
  Add(inner, data, size);
  Sha256Digest in = Finish(inner);
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
  State outer;
  Add(outer, pad, 64);
  Add(outer, in.data(), in.size());
  return Finish(outer);
}

std::string ToHex(const void *data, size_t size) {
  static const char kDigits[] = "0123456789abcdef";
  const uint8_t *p = (const uint8_t *)data;
  std::string out(size * 2, '0');
  for (size_t i = 0; i < size; i++) {
    out[2 * i] = kDigits[p[i] >> 4];
    out[2 * i + 1] = kDigits[p[i] & 15];
  }
  return out;
}

bool FromHex(const std::string &text, void *out, size_t size) {
  if (text.size() != size * 2) return false;
  uint8_t *p = (uint8_t *)out;
  for (size_t i = 0; i < size; i++) {
    int hi = HexDigit(text[2 * i]), lo = HexDigit(text[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    p[i] = (uint8_t)(hi << 4 | lo);
  }
  return true;
}

}  // namespace lhsync
