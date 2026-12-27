/* Controller relay lines of the link. */
#include "relay_lines.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct sha256 {
  uint32_t h[8];
  unsigned char block[64];
  size_t fill;    /* bytes in block */
  uint64_t total; /* bytes added */
};

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void sha_init(struct sha256 *s) {
  static const uint32_t h0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(s->h, h0, sizeof h0);
  s->fill = 0;
  s->total = 0;
}

static void sha_compress(struct sha256 *s) {
  uint32_t w[64];
  for (int i = 0; i < 16; i++)
    w[i] = (uint32_t)s->block[4 * i] << 24 | (uint32_t)s->block[4 * i + 1] << 16 |
           (uint32_t)s->block[4 * i + 2] << 8 | (uint32_t)s->block[4 * i + 3];
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
  for (int i = 0; i < 64; i++) {
    uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
    uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  s->h[0] += a;
  s->h[1] += b;
  s->h[2] += c;
  s->h[3] += d;
  s->h[4] += e;
  s->h[5] += f;
  s->h[6] += g;
  s->h[7] += h;
}

static void sha_add(struct sha256 *s, const void *data, size_t len) {
  const unsigned char *p = data;
  s->total += len;
  while (len > 0) {
    size_t n = 64 - s->fill;
    if (n > len) n = len;
    memcpy(s->block + s->fill, p, n);
    s->fill += n;
    p += n;
    len -= n;
    if (s->fill == 64) {
      sha_compress(s);
      s->fill = 0;
    }
  }
}

static void sha_finish(struct sha256 *s, unsigned char out[32]) {
  uint64_t bits = s->total * 8;
  const unsigned char one = 0x80, zero = 0;
  unsigned char len[8];
  sha_add(s, &one, 1);
  while (s->fill != 56) sha_add(s, &zero, 1);
  for (int i = 0; i < 8; i++) len[i] = (unsigned char)(bits >> (56 - 8 * i));
  sha_add(s, len, 8);
  for (int i = 0; i < 8; i++) {
    out[4 * i] = (unsigned char)(s->h[i] >> 24);
    out[4 * i + 1] = (unsigned char)(s->h[i] >> 16);
    out[4 * i + 2] = (unsigned char)(s->h[i] >> 8);
    out[4 * i + 3] = (unsigned char)s->h[i];
  }
}

void rl_sha256(const void *data, size_t len, unsigned char out[32]) {
  struct sha256 s;
  sha_init(&s);
  sha_add(&s, data, len);
  sha_finish(&s, out);
}

void rl_hmac(const unsigned char *key, size_t key_len, const void *const *parts, const size_t *lens, int n,
             unsigned char out[32]) {
  unsigned char k[64] = {0}, pad[64], inner[32];
  struct sha256 s;
  if (key_len > 64) rl_sha256(key, key_len, k);
  else if (key_len > 0) memcpy(k, key, key_len);
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
  sha_init(&s);
  sha_add(&s, pad, 64);
  for (int i = 0; i < n; i++) sha_add(&s, parts[i], lens[i]);
  sha_finish(&s, inner);
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
  sha_init(&s);
  sha_add(&s, pad, 64);
  sha_add(&s, inner, 32);
  sha_finish(&s, out);
}

void rl_hex(const unsigned char *in, size_t n, char *out) {
  static const char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = digits[in[i] >> 4];
    out[2 * i + 1] = digits[in[i] & 15];
  }
  out[2 * n] = 0;
}

static int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

int rl_unhex(const char *text, size_t text_len, unsigned char *out, size_t n) {
  if (text_len != 2 * n) return 0;
  for (size_t i = 0; i < n; i++) {
    int hi = hex_digit(text[2 * i]), lo = hex_digit(text[2 * i + 1]);
    if (hi < 0 || lo < 0) return 0;
    out[i] = (unsigned char)(hi << 4 | lo);
  }
  return 1;
}

void rl_code(const unsigned char key[RL_KEY_BYTES], const unsigned char nonce[RL_NONCE_BYTES],
             unsigned long long counter, const char *text, size_t len, char out[RL_CODE_DIGITS + 1]) {
  unsigned char ctr[8], mac[32];
  for (int i = 0; i < 8; i++) ctr[i] = (unsigned char)(counter >> (56 - 8 * i));
  const void *parts[3] = {nonce, ctr, text};
  size_t lens[3] = {RL_NONCE_BYTES, sizeof ctr, len};
  rl_hmac(key, RL_KEY_BYTES, parts, lens, 3, mac);
  rl_hex(mac, RL_CODE_DIGITS / 2, out);
}

int rl_check(const unsigned char key[RL_KEY_BYTES], const unsigned char nonce[RL_NONCE_BYTES],
             unsigned long long counter, const char *line, size_t len) {
  char want[RL_CODE_DIGITS + 1];
  unsigned diff = 0;
  if (len < RL_CODE_DIGITS + 2) return -1;
  size_t text = len - RL_CODE_DIGITS - 1;
  if (line[text] != ' ') return -1;
  rl_code(key, nonce, counter, line, text, want);
  for (size_t i = 0; i < RL_CODE_DIGITS; i++) diff |= (unsigned)(want[i] ^ line[text + 1 + i]);
  return diff ? -1 : (int)text;
}

void rl_session_reset(struct rl_session *s) { memset(s, 0, sizeof *s); }

void rl_session_nonce(struct rl_session *s, const unsigned char nonce[RL_NONCE_BYTES]) {
  memcpy(s->nonce[1], s->nonce[0], RL_NONCE_BYTES);
  s->n[1] = s->n[0];
  memcpy(s->nonce[0], nonce, RL_NONCE_BYTES);
  s->n[0] = 0;
  if (s->nonces < 2) s->nonces++;
}

int rl_session_line(struct rl_session *s, const unsigned char key[RL_KEY_BYTES], const char *line, size_t len) {
  int text = -1, which = 0;
  int hello = len > 0 && line[0] == 'K';
  for (; which < s->nonces && text < 0; which++) text = rl_check(key, s->nonce[which], s->n[which], line, len);
  if (text < 0) return hello ? RL_REFUSED : RL_DROPPED;
  s->n[which - 1]++;
  if (hello) {
    if (s->proven) return RL_NOTHING;
    s->proven = 1;
    return RL_PROVEN;
  }
  return s->proven ? text : RL_NOTHING;
}

int rl_read_key(const char *path, unsigned char key[RL_KEY_BYTES]) {
  char b[2 * RL_KEY_BYTES + 8];
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  size_t n = fread(b, 1, sizeof b, f);
  fclose(f);
  if (n < 2 * RL_KEY_BYTES) return 0;
  for (size_t i = 2 * RL_KEY_BYTES; i < n; i++)
    if (b[i] != '\n' && b[i] != '\r' && b[i] != ' ' && b[i] != '\t') return 0;
  return rl_unhex(b, 2 * RL_KEY_BYTES, key, RL_KEY_BYTES);
}

int rl_random(unsigned char *out, size_t n) {
  FILE *f = fopen("/dev/urandom", "rb");
  if (!f) return 0;
  size_t got = fread(out, 1, n, f);
  fclose(f);
  return got == n;
}

int rl_is_relay_line(const char *line) {
  return (line[0] == 'K' || line[0] == 'M' || line[0] == 'X' || line[0] == 'D') && line[1] == ' ';
}
