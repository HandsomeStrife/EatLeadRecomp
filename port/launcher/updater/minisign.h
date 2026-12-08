// eatlead updater - minisign signature verification (Ed25519), compatible with the minisign tool

#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace eatlead::launcher {

struct MinisignPublicKey {
  std::array<uint8_t, 8> key_id{};
  std::array<uint8_t, 32> key{};

  /** Parses the base64 line of a minisign .pub file ("RW..."), or the whole file. */
  static std::expected<MinisignPublicKey, std::string> Parse(std::string_view text);
};

struct MinisignResult {
  std::string trusted_comment;
};

/**
 * Verifies a .minisig file against a message: the key id must match, the Ed25519 signature must
 * hold over the message (BLAKE2b-512 prehashed for "ED", raw for legacy "Ed"), and the global
 * signature must hold over the signature and the trusted comment. Anything else is an error.
 */
std::expected<MinisignResult, std::string> MinisignVerify(const MinisignPublicKey& key,
                                                          std::span<const uint8_t> message,
                                                          std::string_view signature_file);

std::expected<std::string, std::string> Base64Decode(std::string_view text);

}  // namespace eatlead::launcher
