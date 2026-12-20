// HSML core, Linux: SHA-256 (FIPS 180-4), for BCryptHash.
#pragma once
#include <cstddef>
#include <cstdint>

namespace pe {
void sha256(const uint8_t* data, size_t n, uint8_t out[32]);
}
