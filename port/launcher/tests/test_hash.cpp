// eatlead launcher tests - hashes and the manifest format

#include "core/disc_manifest.h"
#include "core/hash.h"
#include "fixtures.h"

using namespace eatlead::launcher;

TEST(sha256_known_vectors) {
  auto hex = [](std::string_view text) {
    return ToHex(HashSha256({reinterpret_cast<const uint8_t*>(text.data()), text.size()}));
  };
  CHECK_EQ(hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
  CHECK_EQ(hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  CHECK_EQ(hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
           std::string("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
  // A million 'a's, fed in uneven pieces to exercise the buffering.
  Sha256 sha;
  const std::string chunk(997, 'a');
  size_t left = 1000000;
  while (left) {
    const size_t n = std::min(left, chunk.size());
    sha.Update(chunk.data(), n);
    left -= n;
  }
  CHECK_EQ(ToHex(sha.Final()),
           std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

TEST(xxh3_128_known_value_and_streaming) {
  CHECK_EQ(HashXxh3({}).Hex(), std::string("99aa06d3014798d86001c324468d497f"));
  const auto data = test::Pattern(100000, 7);
  Xxh3Hasher hasher;
  hasher.Update(data.data(), 12345);
  hasher.Update(data.data() + 12345, data.size() - 12345);
  CHECK(hasher.Final() == HashXxh3(data));
  const auto round = Hash128::FromHex(HashXxh3(data).Hex());
  CHECK(round && *round == HashXxh3(data));
  CHECK(!Hash128::FromHex("xyz"));
}

TEST(manifest_round_trip_and_lookup) {
  const auto manifest = test::ManifestFor(test::FakeGame());
  const std::string text = manifest.Serialize();
  auto parsed = DiscManifest::Parse(text);
  CHECK(parsed.has_value());
  CHECK_EQ(parsed->Serialize(), text);
  CHECK_EQ(parsed->TitleId(), test::kTitle);
  CHECK(parsed->Find("MAPS/a.MAP") != nullptr);  // Case-insensitive, as on the disc.
  CHECK(parsed->Find("$SystemUpdate/su.bin") == nullptr);
  CHECK(parsed->IsSkipped("$systemupdate/su.bin"));
  CHECK(parsed->EntryFile() && parsed->EntryFile()->size == 64 * 1024);
}

TEST(manifest_rejects_bad_input) {
  CHECK(!DiscManifest::Parse("id x\n"));  // No version line.
  const std::string head = "manifest 1\nid x\ntitle 445007EB\nentry default.xex\n";
  CHECK(!DiscManifest::Parse(head));  // Entry not listed.
  CHECK(!DiscManifest::Parse(head + "file 1 00 default.xex\n"));
  const std::string entry = "file 1 99aa06d3014798d86001c324468d497f default.xex\n";
  CHECK(!DiscManifest::Parse(head + entry + "file 1 99aa06d3014798d86001c324468d497f ../evil\n"));
  CHECK(!DiscManifest::Parse(head + entry + "file 1 99aa06d3014798d86001c324468d497f a/../../evil\n"));
  CHECK(!DiscManifest::Parse(head + entry + "file 1 99aa06d3014798d86001c324468d497f C:/evil\n"));
  CHECK(!DiscManifest::Parse(head + entry + "file 1 99aa06d3014798d86001c324468d497f /etc/evil\n"));
  CHECK(DiscManifest::Parse(head + "file 1 99aa06d3014798d86001c324468d497f default.xex\n"));
}

TEST(manifest_accepts_several_hashes_per_file) {
  const std::string text =
      "manifest 1\nid x\ntitle 445007EB\nentry default.xex\n"
      "file 3 99aa06d3014798d86001c324468d497f,00000000000000000000000000000001 default.xex\n"
      "file 3 00000000000000000000000000000002 default.xex\n";
  auto parsed = DiscManifest::Parse(text);
  CHECK(parsed.has_value());
  CHECK_EQ(parsed->EntryFile()->hashes.size(), size_t(3));
  CHECK(parsed->EntryFile()->Accepts(*Hash128::FromHex("00000000000000000000000000000002")));
}

TEST(builtin_manifest_parses) {
  const DiscManifest& manifest = BuiltinManifest();
  CHECK_EQ(manifest.TitleId(), test::kTitle);
  CHECK(manifest.EntryFile() != nullptr);
  CHECK(manifest.Files().size() > 10000);
}
