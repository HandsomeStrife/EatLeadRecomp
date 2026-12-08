// eatlead updater - transports

#include "feed.h"

#include <algorithm>
#include <format>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#endif

namespace eatlead::launcher {

namespace {

constexpr std::string_view kFileScheme = "file://";

std::string PercentDecode(std::string_view text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const auto hex = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                            : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      };
      const int high = hex(text[i + 1]), low = hex(text[i + 2]);
      if (high >= 0 && low >= 0) {
        out.push_back(static_cast<char>(high << 4 | low));
        i += 2;
        continue;
      }
    }
    out.push_back(text[i]);
  }
  return out;
}

fs::path FileUrlToPath(std::string_view url) {
  std::string path = PercentDecode(url.substr(kFileScheme.size()));
#ifdef _WIN32
  if (path.size() > 2 && path[0] == '/' && path[2] == ':') path.erase(0, 1);  // file:///C:/...
#endif
  return PathFromUtf8(path);
}

#ifdef _WIN32
std::wstring Widen(std::string_view text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), length);
  return wide;
}

std::string WinHttpError(const char* what) {
  return std::format("{} failed (error {})", what, GetLastError());
}

/** One https GET, streamed to a sink. Redirects (GitHub's CDN) are followed by WinHTTP. */
std::expected<void, std::string> HttpsGet(const std::string& url, uint64_t max_size,
                                          const std::function<bool(const char*, size_t)>& sink) {
  if (!url.starts_with("https://")) return std::unexpected(std::string("only https is allowed"));
  const std::wstring wide_url = Widen(url);
  URL_COMPONENTS parts{};
  parts.dwStructSize = sizeof(parts);
  wchar_t host[256] = {};
  wchar_t path[2048] = {};
  parts.lpszHostName = host;
  parts.dwHostNameLength = std::size(host);
  parts.lpszUrlPath = path;
  parts.dwUrlPathLength = std::size(path);
  if (!WinHttpCrackUrl(wide_url.c_str(), 0, 0, &parts)) return std::unexpected(WinHttpError("WinHttpCrackUrl"));

  struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
  };
  const std::wstring agent = Widen(std::string("EatLeadRecomp/") + EATLEAD_VERSION);
  Handle session{WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
  if (!session.h) return std::unexpected(WinHttpError("WinHttpOpen"));
  WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
  Handle connection{WinHttpConnect(session.h, host, parts.nPort, 0)};
  if (!connection.h) return std::unexpected(WinHttpError("WinHttpConnect"));
  Handle request{WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                    WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
  if (!request.h) return std::unexpected(WinHttpError("WinHttpOpenRequest"));
  // Never follow a redirect from https down to http.
  DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
  WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
  if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !WinHttpReceiveResponse(request.h, nullptr)) {
    return std::unexpected(WinHttpError("The request"));
  }
  DWORD status = 0;
  DWORD status_size = sizeof(status);
  WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX);
  if (status != 200) return std::unexpected(std::format("the server answered {}", status));
  uint64_t total = 0;
  std::vector<char> buffer(64 * 1024);
  for (;;) {
    DWORD read = 0;
    if (!WinHttpReadData(request.h, buffer.data(), DWORD(buffer.size()), &read)) {
      return std::unexpected(WinHttpError("Reading the response"));
    }
    if (read == 0) break;
    total += read;
    if (total > max_size) return std::unexpected(std::string("the download is larger than expected"));
    if (!sink(buffer.data(), read)) return std::unexpected(std::string("cancelled"));
  }
  return {};
}
#endif

class DefaultTransport final : public Transport {
 public:
  std::expected<std::string, std::string> Fetch(const std::string& url, uint64_t max_size) override {
    if (url.starts_with(kFileScheme)) {
      auto text = ReadTextFile(FileUrlToPath(url), max_size);
      if (!text) return std::unexpected(text.error());
      return std::move(*text);
    }
#ifdef _WIN32
    std::string body;
    auto got = HttpsGet(url, max_size, [&](const char* data, size_t size) {
      body.append(data, size);
      return true;
    });
    if (!got) return std::unexpected(got.error());
    return body;
#else
    return std::unexpected(std::string("https updates are only built into the Windows version"));
#endif
  }

  std::expected<void, std::string> Download(const std::string& url, const fs::path& file,
                                            uint64_t max_size,
                                            const std::function<bool(uint64_t)>& progress) override {
    FileWriter writer;
    if (auto created = writer.Create(file); !created) return created;
    uint64_t done = 0;
    const auto sink = [&](const char* data, size_t size) {
      if (!writer.Write(data, size)) return false;
      done += size;
      return progress ? progress(done) : true;
    };
    std::expected<void, std::string> result;
    if (url.starts_with(kFileScheme)) {
      FileReader reader;
      if (auto opened = reader.Open(FileUrlToPath(url)); !opened) {
        result = std::unexpected(opened.error());
      } else if (reader.Size() > max_size) {
        result = std::unexpected(std::string("the download is larger than expected"));
      } else {
        std::vector<char> buffer(1 << 20);
        for (uint64_t pos = 0; pos < reader.Size() && result;) {
          const size_t chunk = static_cast<size_t>(std::min<uint64_t>(buffer.size(), reader.Size() - pos));
          if (!reader.ReadAt(pos, buffer.data(), chunk)) {
            result = std::unexpected(std::string("read error"));
          } else if (!sink(buffer.data(), chunk)) {
            result = std::unexpected(std::string("cancelled or write error"));
          }
          pos += chunk;
        }
      }
    } else {
#ifdef _WIN32
      result = HttpsGet(url, max_size, sink);
#else
      result = std::unexpected(std::string("https updates are only built into the Windows version"));
#endif
    }
    if (!writer.Sync() || !writer.Close()) {
      if (result) result = std::unexpected(std::format("can't write '{}'", PathToUtf8(file)));
    }
    return result;
  }
};

}  // namespace

std::unique_ptr<Transport> MakeTransport() { return std::make_unique<DefaultTransport>(); }

std::string ResolveUrl(const std::string& base, const std::string& name) {
  if (name.starts_with("https://") || name.starts_with(kFileScheme)) return name;
  if (base.empty() || base.back() == '/') return base + name;
  return base + "/" + name;
}

}  // namespace eatlead::launcher
