// eatlead launcher - file helpers

#include "file_io.h"

#include <cerrno>
#include <cstring>
#include <format>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace eatlead::launcher {

namespace {

std::FILE* OpenFile(const fs::path& path, const char* mode) {
#ifdef _WIN32
  std::wstring wide_mode(mode, mode + std::strlen(mode));
  return _wfopen(path.c_str(), wide_mode.c_str());
#else
  return std::fopen(path.c_str(), mode);
#endif
}

bool Seek(std::FILE* file, uint64_t offset) {
#ifdef _WIN32
  return _fseeki64(file, static_cast<long long>(offset), SEEK_SET) == 0;
#else
  return fseeko(file, static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
}

}  // namespace

std::string PathToUtf8(const fs::path& path) {
  const std::u8string text = path.u8string();
  return std::string(text.begin(), text.end());
}

fs::path PathFromUtf8(std::string_view text) {
  return fs::path(std::u8string(text.begin(), text.end()));
}

std::string LastErrorText() {
#ifdef _WIN32
  const DWORD code = GetLastError();
  if (code != 0) {
    return std::system_category().message(static_cast<int>(code));
  }
#endif
  return std::strerror(errno);
}

bool EqualsNoCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
    if (x != y) {
      return false;
    }
  }
  return true;
}

std::string ToLowerAscii(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

// FileReader --------------------------------------------------------------------------------------

FileReader::~FileReader() { Close(); }

FileReader::FileReader(FileReader&& other) noexcept
    : file_(other.file_), size_(other.size_), position_(other.position_) {
  other.file_ = nullptr;
}

FileReader& FileReader::operator=(FileReader&& other) noexcept {
  if (this != &other) {
    Close();
    file_ = other.file_;
    size_ = other.size_;
    position_ = other.position_;
    other.file_ = nullptr;
  }
  return *this;
}

std::expected<void, std::string> FileReader::Open(const fs::path& path) {
  Close();
  std::error_code ec;
  const uint64_t size = fs::file_size(path, ec);
  if (ec) {
    return std::unexpected(std::format("can't read '{}': {}", PathToUtf8(path), ec.message()));
  }
  file_ = OpenFile(path, "rb");
  if (!file_) {
    return std::unexpected(std::format("can't open '{}': {}", PathToUtf8(path), LastErrorText()));
  }
  size_ = size;
  position_ = 0;
  return {};
}

void FileReader::Close() {
  if (file_) {
    std::fclose(file_);
    file_ = nullptr;
  }
  size_ = 0;
  position_ = UINT64_MAX;
}

bool FileReader::ReadAt(uint64_t offset, void* buffer, size_t size) {
  if (!file_ || offset > size_ || size > size_ - offset) {
    return false;
  }
  if (position_ != offset) {
    if (!Seek(file_, offset)) {
      position_ = UINT64_MAX;
      return false;
    }
    position_ = offset;
  }
  const size_t read = std::fread(buffer, 1, size, file_);
  position_ += read;
  return read == size;
}

// FileWriter --------------------------------------------------------------------------------------

FileWriter::~FileWriter() {
  if (file_) {
    std::fclose(file_);
  }
}

std::expected<void, std::string> FileWriter::Create(const fs::path& path) {
  Close();
  file_ = OpenFile(path, "wb");
  if (!file_) {
    return std::unexpected(std::format("can't create '{}': {}", PathToUtf8(path), LastErrorText()));
  }
  return {};
}

std::expected<void, std::string> FileWriter::OpenAppend(const fs::path& path) {
  Close();
  file_ = OpenFile(path, "ab");
  if (!file_) {
    return std::unexpected(std::format("can't open '{}': {}", PathToUtf8(path), LastErrorText()));
  }
  return {};
}

bool FileWriter::Write(const void* data, size_t size) {
  return file_ && std::fwrite(data, 1, size, file_) == size;
}

bool FileWriter::Sync() {
  if (!file_ || std::fflush(file_) != 0) {
    return false;
  }
#ifdef _WIN32
  return FlushFileBuffers(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(file_)))) != 0;
#else
  return fsync(fileno(file_)) == 0;
#endif
}

bool FileWriter::Close() {
  if (!file_) {
    return true;
  }
  const bool ok = std::fclose(file_) == 0;
  file_ = nullptr;
  return ok;
}

// Whole files -------------------------------------------------------------------------------------

std::expected<std::vector<uint8_t>, std::string> ReadWholeFile(const fs::path& path,
                                                               uint64_t max_size) {
  FileReader reader;
  if (auto opened = reader.Open(path); !opened) {
    return std::unexpected(opened.error());
  }
  if (reader.Size() > max_size) {
    return std::unexpected(std::format("'{}' is too large", PathToUtf8(path)));
  }
  std::vector<uint8_t> data(static_cast<size_t>(reader.Size()));
  if (!data.empty() && !reader.ReadAt(0, data.data(), data.size())) {
    return std::unexpected(std::format("can't read '{}'", PathToUtf8(path)));
  }
  return data;
}

std::expected<std::string, std::string> ReadTextFile(const fs::path& path, uint64_t max_size) {
  auto data = ReadWholeFile(path, max_size);
  if (!data) {
    return std::unexpected(data.error());
  }
  return std::string(data->begin(), data->end());
}

std::expected<void, std::string> WriteFileAtomic(const fs::path& path, std::string_view contents) {
  std::error_code ec;
  if (path.has_parent_path()) {
    fs::create_directories(path.parent_path(), ec);
  }
  fs::path temp = path;
  temp += ".tmp";
  {
    FileWriter writer;
    if (auto created = writer.Create(temp); !created) {
      return created;
    }
    if (!writer.Write(contents.data(), contents.size()) || !writer.Sync() || !writer.Close()) {
      fs::remove(temp, ec);
      return std::unexpected(std::format("can't write '{}': {}", PathToUtf8(temp), LastErrorText()));
    }
  }
  fs::rename(temp, path, ec);
  if (ec) {
    fs::remove(temp, ec);
    return std::unexpected(std::format("can't replace '{}': {}", PathToUtf8(path), ec.message()));
  }
  return {};
}

}  // namespace eatlead::launcher
