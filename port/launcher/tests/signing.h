// eatlead launcher tests - a minisign-format signer and a fake release feed builder
//
// The release script signs with the real minisign tool; tests/vectors/minisign/ holds files it
// produced, so the verifier is checked against both.

#pragma once

#include <array>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "miniz.h"
#include "monocypher-ed25519.h"
#include "monocypher.h"
#include "test.h"
#include "updater/update_manifest.h"

namespace test {

inline std::string Base64(const uint8_t* data, size_t size) {
  static constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  for (size_t i = 0; i < size; i += 3) {
    const uint32_t b0 = data[i], b1 = i + 1 < size ? data[i + 1] : 0, b2 = i + 2 < size ? data[i + 2] : 0;
    const uint32_t triple = b0 << 16 | b1 << 8 | b2;
    out.push_back(kDigits[triple >> 18 & 63]);
    out.push_back(kDigits[triple >> 12 & 63]);
    out.push_back(i + 1 < size ? kDigits[triple >> 6 & 63] : '=');
    out.push_back(i + 2 < size ? kDigits[triple & 63] : '=');
  }
  return out;
}

struct SigningKey {
  std::array<uint8_t, 64> secret{};
  std::array<uint8_t, 32> public_key{};
  std::array<uint8_t, 8> id{};

  static SigningKey Make(uint8_t seed_byte) {
    SigningKey key;
    uint8_t seed[32];
    std::memset(seed, seed_byte, sizeof(seed));
    crypto_ed25519_key_pair(key.secret.data(), key.public_key.data(), seed);
    for (size_t i = 0; i < key.id.size(); ++i) key.id[i] = uint8_t(seed_byte + i);
    return key;
  }

  std::string PublicKeyText() const {
    std::vector<uint8_t> blob = {'E', 'd'};
    blob.insert(blob.end(), id.begin(), id.end());
    blob.insert(blob.end(), public_key.begin(), public_key.end());
    return "untrusted comment: test key\n" + Base64(blob.data(), blob.size()) + "\n";
  }

  /** A prehashed ("ED") minisign signature file. */
  std::string Sign(const std::string& message, const std::string& trusted = "timestamp:0\tfile:update.toml\thashed") const {
    uint8_t digest[64];
    crypto_blake2b(digest, sizeof(digest), reinterpret_cast<const uint8_t*>(message.data()), message.size());
    uint8_t sig[64];
    crypto_ed25519_sign(sig, secret.data(), digest, sizeof(digest));
    std::vector<uint8_t> line = {'E', 'D'};
    line.insert(line.end(), id.begin(), id.end());
    line.insert(line.end(), sig, sig + 64);
    std::vector<uint8_t> global_message(sig, sig + 64);
    global_message.insert(global_message.end(), trusted.begin(), trusted.end());
    uint8_t global[64];
    crypto_ed25519_sign(global, secret.data(), global_message.data(), global_message.size());
    return "untrusted comment: signature from test key\n" + Base64(line.data(), line.size()) +
           "\ntrusted comment: " + trusted + "\n" + Base64(global, 64) + "\n";
  }
};

inline std::vector<uint8_t> BuildZip(const std::map<std::string, std::vector<uint8_t>>& files) {
  mz_zip_archive zip{};
  mz_zip_writer_init_heap(&zip, 0, 0);
  for (const auto& [name, data] : files) {
    mz_zip_writer_add_mem(&zip, name.c_str(), data.data(), data.size(), MZ_DEFAULT_COMPRESSION);
  }
  void* buffer = nullptr;
  size_t size = 0;
  mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size);
  std::vector<uint8_t> out(static_cast<uint8_t*>(buffer), static_cast<uint8_t*>(buffer) + size);
  mz_free(buffer);
  mz_zip_writer_end(&zip);
  return out;
}

}  // namespace test
