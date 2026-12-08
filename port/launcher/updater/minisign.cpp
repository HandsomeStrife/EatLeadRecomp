// eatlead updater - minisign verification
//
// Format (https://jedisct1.github.io/minisign/):
//   public key:  base64("Ed" | key_id[8] | ed25519_pk[32])
//   .minisig:    untrusted comment: <text>
//                base64("ED" | key_id[8] | sig[64])     ED = BLAKE2b-512 prehash, Ed = raw
//                trusted comment: <text>
//                base64(global_sig[64])                 signs sig[64] | trusted comment text

#include "minisign.h"

#include <cstring>
#include <vector>

#include "monocypher-ed25519.h"
#include "monocypher.h"

namespace eatlead::launcher {

namespace {

constexpr std::string_view kUntrusted = "untrusted comment: ";
constexpr std::string_view kTrusted = "trusted comment: ";

int Base64Value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

std::string_view Trim(std::string_view text) {
  while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) {
    text.remove_suffix(1);
  }
  while (!text.empty() && (text.front() == ' ' || text.front() == '\r' || text.front() == '\n')) {
    text.remove_prefix(1);
  }
  return text;
}

std::vector<std::string_view> Lines(std::string_view text) {
  std::vector<std::string_view> lines;
  while (!text.empty()) {
    const size_t newline = text.find('\n');
    std::string_view line = text.substr(0, newline);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    lines.push_back(line);
    text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
  }
  return lines;
}

}  // namespace

std::expected<std::string, std::string> Base64Decode(std::string_view text) {
  text = Trim(text);
  if (text.size() % 4 != 0) return std::unexpected(std::string("bad base64 length"));
  std::string out;
  out.reserve(text.size() / 4 * 3);
  for (size_t i = 0; i < text.size(); i += 4) {
    int v[4];
    int padding = 0;
    for (int j = 0; j < 4; ++j) {
      const char c = text[i + j];
      if (c == '=') {
        if (i + 4 != text.size() || j < 2) return std::unexpected(std::string("bad base64"));
        v[j] = 0;
        ++padding;
      } else {
        if (padding) return std::unexpected(std::string("bad base64"));
        v[j] = Base64Value(c);
        if (v[j] < 0) return std::unexpected(std::string("bad base64"));
      }
    }
    const uint32_t triple = uint32_t(v[0]) << 18 | uint32_t(v[1]) << 12 | uint32_t(v[2]) << 6 | uint32_t(v[3]);
    out.push_back(static_cast<char>(triple >> 16));
    if (padding < 2) out.push_back(static_cast<char>(triple >> 8 & 0xFF));
    if (padding < 1) out.push_back(static_cast<char>(triple & 0xFF));
  }
  return out;
}

std::expected<MinisignPublicKey, std::string> MinisignPublicKey::Parse(std::string_view text) {
  // Accept a bare key or a .pub file (comment line, then the key).
  std::string_view line = Trim(text);
  for (std::string_view candidate : Lines(text)) {
    candidate = Trim(candidate);
    if (!candidate.empty() && !candidate.starts_with(kUntrusted)) line = candidate;
  }
  auto decoded = Base64Decode(line);
  if (!decoded) return std::unexpected("public key: " + decoded.error());
  if (decoded->size() != 42 || (*decoded)[0] != 'E' || (*decoded)[1] != 'd') {
    return std::unexpected(std::string("public key: not a minisign Ed25519 key"));
  }
  MinisignPublicKey key;
  std::memcpy(key.key_id.data(), decoded->data() + 2, 8);
  std::memcpy(key.key.data(), decoded->data() + 10, 32);
  return key;
}

std::expected<MinisignResult, std::string> MinisignVerify(const MinisignPublicKey& key,
                                                          std::span<const uint8_t> message,
                                                          std::string_view signature_file) {
  const std::vector<std::string_view> lines = Lines(signature_file);
  if (lines.size() < 4 || !lines[0].starts_with(kUntrusted) || !lines[2].starts_with(kTrusted)) {
    return std::unexpected(std::string("signature: not a minisign signature file"));
  }
  auto signature = Base64Decode(lines[1]);
  if (!signature || signature->size() != 74) {
    return std::unexpected(std::string("signature: damaged signature line"));
  }
  const bool prehashed = (*signature)[0] == 'E' && (*signature)[1] == 'D';
  const bool legacy = (*signature)[0] == 'E' && (*signature)[1] == 'd';
  if (!prehashed && !legacy) return std::unexpected(std::string("signature: unknown algorithm"));
  if (std::memcmp(signature->data() + 2, key.key_id.data(), 8) != 0) {
    return std::unexpected(std::string("signature: made with a different key"));
  }
  const auto* sig = reinterpret_cast<const uint8_t*>(signature->data() + 10);

  int bad;
  if (prehashed) {
    uint8_t digest[64];
    crypto_blake2b(digest, sizeof(digest), message.data(), message.size());
    bad = crypto_ed25519_check(sig, key.key.data(), digest, sizeof(digest));
  } else {
    bad = crypto_ed25519_check(sig, key.key.data(), message.data(), message.size());
  }
  if (bad) return std::unexpected(std::string("signature: does not match the file"));

  const std::string_view trusted = lines[2].substr(kTrusted.size());
  auto global = Base64Decode(lines[3]);
  if (!global || global->size() != 64) {
    return std::unexpected(std::string("signature: damaged trusted comment signature"));
  }
  std::vector<uint8_t> signed_comment(sig, sig + 64);
  signed_comment.insert(signed_comment.end(), trusted.begin(), trusted.end());
  if (crypto_ed25519_check(reinterpret_cast<const uint8_t*>(global->data()), key.key.data(),
                           signed_comment.data(), signed_comment.size())) {
    return std::unexpected(std::string("signature: the trusted comment was altered"));
  }
  return MinisignResult{std::string(trusted)};
}

}  // namespace eatlead::launcher
