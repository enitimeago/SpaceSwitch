// SHA-256, HMAC-SHA-256 and hex text.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace lhsync {

using Sha256Digest = std::array<uint8_t, 32>;

Sha256Digest Sha256(const void *data, size_t size);

// HMAC-SHA-256 of data under key.
Sha256Digest HmacSha256(const void *key, size_t key_size, const void *data, size_t size);

// Lower-case hex digits of the bytes.
std::string ToHex(const void *data, size_t size);

// The bytes of hex text (either case) into out. false unless text is exactly 2 * size hex digits.
bool FromHex(const std::string &text, void *out, size_t size);

}  // namespace lhsync
