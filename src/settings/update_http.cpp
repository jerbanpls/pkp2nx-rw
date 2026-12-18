#include "update.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <memory>
#ifdef __SWITCH__
#include <netdb.h>
#include <switch.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace swupd {
static const char *bad = "Invalid or incomplete HTTPS response.";
static unsigned count(const string &s, unsigned base) {
  require(!s.empty() && s.size() <= 10, bad);
  uint64_t n = 0;
  for (unsigned char c : s) {
    auto digit = string("0123456789abcdef").find(std::tolower(c));
    require(digit < base, bad);
    n = n * base + digit;
    require(n <= 16777216, bad);
  }
  return unsigned(n);
}

// Narrow HTTP/1.1 client. Never use a header or redirect to choose a local
// path.
string response(const std::function<string()> &read, size_t limit,
                const Sink &sink) {
  string buf;
  auto more = [&]() {
    require(!cancelled, "Cancelled.");
    auto s = read();
    require(!s.empty(), bad);
    buf += s;
  };
  size_t left = 32768;
  auto line = [&]() {
    size_t n;
    while ((n = buf.find("\r\n")) == string::npos) {
      require(buf.size() < left, bad);
      more();
    }
    require(n + 2 <= left, bad);
    left -= n + 2;
    string s = buf.substr(0, n);
    for (unsigned char ch : s)
      require(ch >= 32 && ch < 127, bad);
    buf.erase(0, n + 2);
    return s;
  };
  auto first = line();
  require((first.compare(0, 9, "HTTP/1.1 ") == 0 ||
           first.compare(0, 9, "HTTP/1.0 ") == 0) &&
              first.size() >= 12 && (first.size() == 12 || first[12] == ' '),
          bad);
  auto code = count(first.substr(9, 3), 10);
  bool fixed = false, chunked = false;
  size_t length = 0;
  string location;
  for (;;) {
    auto s = line();
    if (s.empty())
      break;
    auto colon = s.find(':');
    require(colon > 0 && colon != string::npos && s.find(' ') > colon, bad);
    auto name = s.substr(0, colon);
    for (auto &c : name)
      c = std::tolower(c);
    size_t pos = s.find_first_not_of(' ', colon + 1);
    string v = pos == string::npos ? "" : s.substr(pos);
    if (name == "location") {
      require(location.empty(), bad);
      location = v;
    }
    if (name == "content-length") {
      require(!fixed, bad);
      fixed = true;
      length = count(v, 10);
    }
    if (name == "transfer-encoding") {
      require(!chunked && v == "chunked", bad);
      chunked = true;
    }
    if (name == "content-encoding")
      require(v == "identity", bad);
  }
  require(!(fixed && chunked), bad);
  if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
    require(!location.empty(), bad);
    return location;
  }
  require(code != 404, "No update file at this address. Check the server.");
  require(code == 200, "Update server error. Please retry.");
  require(fixed || chunked, bad);
  for (;;) {
    if (chunked) {
      left = 64;
      length = count(line(), 16);
      if (!length) {
        require(line().empty(), bad);
        break;
      }
    }
    require(length <= limit, bad);
    limit -= length;
    while (length) {
      if (buf.empty())
        more();
      auto n = std::min(length, buf.size());
      sink(buf.data(), n);
      buf.erase(0, n);
      length -= n;
    }
    if (fixed)
      break;
    while (buf.size() < 2)
      more();
    require(buf.compare(0, 2, "\r\n") == 0, bad);
    buf.erase(0, 2);
  }
  require(buf.empty(), bad);
  return {};
}

#ifdef __SWITCH__
namespace {
struct Session {
  int fd = -1;
  SslContext ctx{};
  SslConnection conn{};
  bool initialized = false, context = false, connection = false;
  ~Session() {
    if (connection)
      sslConnectionClose(&conn);
    if (context)
      sslContextClose(&ctx);
    if (initialized)
      sslExit();
    if (fd >= 0)
      close(fd);
  }
  void open(const string &host, const string &port, const string &ca) {
    const auto error =
        "Can't reach " + host + ". Check Wi-Fi and DNS or use the PC.";
    addrinfo hints{}, *raw = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    require(!getaddrinfo(host.c_str(), port.c_str(), &hints, &raw) && raw,
            error);
    std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> list(raw, freeaddrinfo);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    require(fd >= 0, error);
    timeval timeout{12, 0};
    require(
        !setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) &&
            !setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)),
        error);
    require(!cancelled && !connect(fd, raw->ai_addr, raw->ai_addrlen), error);
    const char *tls =
        "Secure connection failed. Check console date, certificate and host.";
    initialized = R_SUCCEEDED(sslInitialize(1));
    require(initialized, tls);
    context = R_SUCCEEDED(sslCreateContext(&ctx, SslVersion_TlsV12));
    require(context, tls);
    if (!ca.empty()) {
      u64 id = 0;
      require(R_SUCCEEDED(sslContextImportServerPki(
                  &ctx, ca.data(), ca.size(), SslCertificateFormat_Der, &id)),
              tls);
    }
    connection = R_SUCCEEDED(sslContextCreateConnection(&ctx, &conn));
    require(connection, tls);
    require(R_SUCCEEDED(sslConnectionSetOption(
                &conn, SslOptionType_DoNotCloseSocket, true)),
            tls);
    errno = 0;
    const int owned = socketSslConnectionSetSocketDescriptor(&conn, fd);
    if (owned >= 0)
      close(owned);
    else
      require(errno == ENOENT, tls);
    require(R_SUCCEEDED(
                sslConnectionSetHostName(&conn, host.c_str(), host.size())) &&
                R_SUCCEEDED(sslConnectionSetVerifyOption(
                    &conn, SslVerifyOption_PeerCa | SslVerifyOption_HostName |
                               SslVerifyOption_DateCheck)) &&
                R_SUCCEEDED(sslConnectionDoHandshake(&conn, nullptr, nullptr,
                                                     nullptr, 0)),
            tls);
  }
};
} // namespace
void get(const Source &src, const string &asset, size_t limit,
         const Sink &sink) {
  string url = src.base + asset;
  const bool local = !src.ca.empty();
  auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(2);
  auto running = [&]() {
    require(!cancelled && std::chrono::steady_clock::now() < deadline,
            "Cancelled or timed out.");
  };
  for (int hop = 0; hop <= 5; ++hop) {
    running();
    require(url.size() <= 8192 && url.compare(0, 8, "https://") == 0, bad);
    for (unsigned char c : url)
      require(c > 32 && c < 127 && c != '\\' && c != '#', bad);
    auto slash = url.find('/', 8);
    require(slash != string::npos, bad);
    auto authority = url.substr(8, slash - 8), host = authority,
         port = string("443");
    if (local) {
      auto colon = authority.find(':');
      require(colon != string::npos && hop == 0, bad);
      host = authority.substr(0, colon);
      port = authority.substr(colon + 1);
      require(digits(host, "0123456789.") && port == "8443" &&
                  (host.rfind("10.", 0) == 0 || host.rfind("192.168.", 0) == 0),
              bad);
    } else
      require(host == "github.com" ||
                  host == "release-assets.githubusercontent.com",
              "Unrecognized release host. Use the PC.");
    Session s;
    s.open(host, port, src.ca);
    string req = "GET " + url.substr(slash) +
                 " HTTP/1.1\r\nHost: " + authority +
                 "\r\nUser-Agent: PKP2NX\r\nAccept-Encoding: "
                 "identity\r\nConnection: close\r\n\r\n";
    for (size_t pos = 0; pos < req.size();) {
      u32 n = 0;
      running();
      require(R_SUCCEEDED(sslConnectionWrite(&s.conn, req.data() + pos,
                                             req.size() - pos, &n)) &&
                  n,
              bad);
      pos += n;
    }
    auto next = response(
        [&]() {
          char buf[4096];
          u32 n = 0;
          running();
          require(R_SUCCEEDED(sslConnectionRead(&s.conn, buf, sizeof(buf), &n)),
                  bad);
          return string(buf, n);
        },
        limit, sink);
    if (next.empty())
      return;
    require(!local && next.rfind("//", 0) != 0, bad);
    if (next.front() == '/')
      url = "https://" + host + next;
    else if (next.find(':') == string::npos)
      url = url.substr(0, url.rfind('/') + 1) + next;
    else
      url = next;
  }
  throw std::runtime_error("Too many redirects.");
}
#endif
} // namespace swupd
