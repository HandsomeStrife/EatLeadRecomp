// eatlead launcher - disc manifest

#include "disc_manifest.h"

#include <charconv>
#include <format>

#include "file_io.h"

namespace eatlead::launcher {

namespace {

std::string_view NextToken(std::string_view& rest) {
  while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
  const size_t end = rest.find(' ');
  std::string_view token = rest.substr(0, end);
  rest.remove_prefix(end == std::string_view::npos ? rest.size() : end);
  while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
  return token;
}

template <typename T>
bool ParseNumber(std::string_view text, T& out, int base = 10) {
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), out, base);
  return ec == std::errc() && end == text.data() + text.size();
}

}  // namespace

bool ManifestFile::Accepts(const Hash128& hash) const {
  for (const Hash128& known : hashes) {
    if (known == hash) return true;
  }
  return false;
}

void DiscManifest::SetHeader(std::string id, uint32_t title_id, std::string name,
                             std::string entry) {
  id_ = std::move(id);
  title_id_ = title_id;
  name_ = std::move(name);
  entry_ = std::move(entry);
}

void DiscManifest::AddFile(ManifestFile file) {
  const std::string key = ToLowerAscii(file.path);
  if (auto it = index_.find(key); it != index_.end()) {
    // A second record for a path adds accepted hashes.
    ManifestFile& existing = files_[it->second];
    for (const Hash128& hash : file.hashes) {
      if (!existing.Accepts(hash)) existing.hashes.push_back(hash);
    }
    return;
  }
  total_bytes_ += file.size;
  index_.emplace(key, files_.size());
  files_.push_back(std::move(file));
}

const ManifestFile* DiscManifest::Find(std::string_view path) const {
  const auto it = index_.find(ToLowerAscii(path));
  return it == index_.end() ? nullptr : &files_[it->second];
}

bool DiscManifest::IsSkipped(std::string_view path) const {
  for (const std::string& prefix : skip_) {
    if (path.size() >= prefix.size() && EqualsNoCase(path.substr(0, prefix.size()), prefix)) {
      return true;
    }
  }
  return false;
}

std::expected<DiscManifest, std::string> DiscManifest::Parse(std::string_view text) {
  DiscManifest manifest;
  bool have_version = false;
  size_t line_number = 0;
  while (!text.empty()) {
    const size_t newline = text.find('\n');
    std::string_view line = text.substr(0, newline);
    text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
    ++line_number;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty() || line.front() == '#') continue;
    const auto fail = [&](std::string_view why) {
      return std::unexpected(std::format("manifest line {}: {}", line_number, why));
    };
    std::string_view rest = line;
    const std::string_view keyword = NextToken(rest);
    if (keyword == "manifest") {
      if (rest != "1") return fail("unsupported manifest version");
      have_version = true;
    } else if (keyword == "id") {
      manifest.id_ = std::string(rest);
    } else if (keyword == "title") {
      if (!ParseNumber(rest, manifest.title_id_, 16)) return fail("bad title id");
    } else if (keyword == "name") {
      manifest.name_ = std::string(rest);
    } else if (keyword == "entry") {
      manifest.entry_ = std::string(rest);
    } else if (keyword == "skip") {
      manifest.skip_.emplace_back(rest);
    } else if (keyword == "file") {
      ManifestFile file;
      if (!ParseNumber(NextToken(rest), file.size)) return fail("bad size");
      std::string_view hashes = NextToken(rest);
      while (!hashes.empty()) {
        const size_t comma = hashes.find(',');
        const auto hash = Hash128::FromHex(hashes.substr(0, comma));
        if (!hash) return fail("bad hash");
        file.hashes.push_back(*hash);
        hashes.remove_prefix(comma == std::string_view::npos ? hashes.size() : comma + 1);
      }
      if (file.hashes.empty() || rest.empty()) return fail("missing hash or path");
      if (rest.find("..") != std::string_view::npos || rest.front() == '/' ||
          rest.find('\\') != std::string_view::npos || rest.find(':') != std::string_view::npos) {
        return fail("path must be relative");
      }
      file.path = std::string(rest);
      manifest.AddFile(std::move(file));
    } else {
      return fail(std::format("unknown keyword '{}'", keyword));
    }
  }
  if (!have_version) return std::unexpected(std::string("not a disc manifest"));
  if (manifest.id_.empty() || manifest.title_id_ == 0) {
    return std::unexpected(std::string("manifest has no id or title"));
  }
  if (!manifest.EntryFile()) {
    return std::unexpected(std::format("manifest does not list its entry '{}'", manifest.entry_));
  }
  return manifest;
}

std::string DiscManifest::Serialize() const {
  std::string out;
  out += "# EatLeadRecomp disc manifest: file names, sizes and XXH3-128 hashes. No game data.\n";
  out += "manifest 1\n";
  out += std::format("id {}\ntitle {:08X}\nname {}\nentry {}\n", id_, title_id_, name_, entry_);
  for (const std::string& prefix : skip_) out += std::format("skip {}\n", prefix);
  for (const ManifestFile& file : files_) {
    std::string hashes;
    for (const Hash128& hash : file.hashes) {
      if (!hashes.empty()) hashes += ',';
      hashes += hash.Hex();
    }
    out += std::format("file {} {} {}\n", file.size, hashes, file.path);
  }
  return out;
}

}  // namespace eatlead::launcher
