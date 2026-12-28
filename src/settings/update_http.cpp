#include "update.hpp"
#include "swupd_key.h"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <chrono>
#include <cstring>
#include <thread>
#ifdef __SWITCH__
#include "update_roots.h"
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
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
    require(!cancelled, "Canceled.");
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

void parseUrl(const Source &src, string &host, uint16_t &port, string &basePath) {
  if (!src.ca.empty()) {
    host = testHost(src);
    port = 8443;
    basePath = "/";
    return;
  }
  require(src.base.compare(0, 8, "https://") == 0, bad);
  auto slash = src.base.find('/', 8);
  require(slash != string::npos && slash > 8, bad);
  host = src.base.substr(8, slash - 8);
  basePath = src.base.substr(slash);
  port = 443;
  string repoPrefix = "/" + string(updateRepo) + "/releases/";
  bool allowed = (host == "github.com" && !string(updateRepo).empty() &&
                  basePath.rfind(repoPrefix, 0) == 0) ||
                 host == "objects.githubusercontent.com" ||
                 host == "release-assets.githubusercontent.com" ||
                 host == "github-releases.githubusercontent.com";
  require(allowed, "Unsupported update host.");
}

string testHost(const Source &src, uint16_t port) {
  const string suffix = ":" + std::to_string(port) + "/";
  require(!src.ca.empty() && src.base.compare(0, 8, "https://") == 0 &&
              src.base.size() > 8 + suffix.size() &&
              src.base.compare(src.base.size() - suffix.size(), suffix.size(),
                               suffix) == 0,
          bad);
  auto host = src.base.substr(8, src.base.size() - 8 - suffix.size());
  in_addr ip{};
  require(digits(host, "0123456789.") &&
              inet_pton(AF_INET, host.c_str(), &ip) == 1 &&
              (host == "127.0.0.1" || host.rfind("10.", 0) == 0 ||
               host.rfind("192.168.", 0) == 0),
          "Only the numeric local test address is supported.");
  return host;
}

void waitNetwork(const Source &src, const string &phase,
                 const std::function<bool()> &progress) {
  auto end = std::min(src.deadline, Clock::now() + std::chrono::seconds(10));
  for (;;) {
    require(!cancelled, "Canceled.");
    require(Clock::now() < end,
            phase + " timed out. Check Wi-Fi and the certificate.");
    bool done = progress();
    require(!cancelled, "Canceled.");
    require(Clock::now() < end, phase + " timed out.");
    if (done)
      return;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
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
  void open(const Source &src, const string &host, uint16_t port) {
    const char *error =
        "Cannot connect. Check Wi-Fi and the update server.";
    struct addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char portStr[8];
    snprintf(portStr, sizeof(portStr), "%u", port);
    require(getaddrinfo(host.c_str(), portStr, &hints, &res) == 0 && res, error);
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) != 0) {
      freeaddrinfo(res);
      require(false, error);
    }
    int crc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (crc < 0) {
      require(errno == EINPROGRESS || errno == EWOULDBLOCK, error);
      waitNetwork(src, "Connect", [&] {
        pollfd event{fd, POLLOUT, 0};
        int rc = poll(&event, 1, 50);
        if (rc < 0 && errno == EINTR)
          return false;
        require(rc >= 0, error);
        if (!rc)
          return false;
        int code = 0;
        socklen_t len = sizeof(code);
        require((event.revents & POLLOUT) &&
                    !getsockopt(fd, SOL_SOCKET, SO_ERROR, &code, &len) && !code,
                error);
        return true;
      });
    }
    const char *tls =
        "Secure connection failed. Check console date, certificate and host.";
    initialized = R_SUCCEEDED(sslInitialize(1));
    require(initialized, tls);
    context = R_SUCCEEDED(sslCreateContext(&ctx, SslVersion_TlsV12));
    require(context, tls);
    if (!src.ca.empty()) {
      const auto &ca = src.ca;
      u64 id = 0;
      require(R_SUCCEEDED(sslContextImportServerPki(
                  &ctx, ca.data(), ca.size(), SslCertificateFormat_Der, &id)),
              tls);
    } else {
      // GitHub: trust the pinned public roots as well as the built-in list.
      // Best effort: a root the console refuses (or already has) is skipped.
      for (const auto &root : updateRoots) {
        u64 id = 0;
        (void)sslContextImportServerPki(&ctx, root.der, root.size,
                                        SslCertificateFormat_Der, &id);
      }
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
    require(
        R_SUCCEEDED(
            sslConnectionSetHostName(&conn, host.c_str(), host.size())) &&
            R_SUCCEEDED(sslConnectionSetVerifyOption(
                &conn, SslVerifyOption_PeerCa | SslVerifyOption_HostName |
                           SslVerifyOption_DateCheck)) &&

            R_SUCCEEDED(sslConnectionSetIoMode(&conn, SslIoMode_NonBlocking)),
        tls);
    waitNetwork(src, "Secure connection", [&] {
      return R_SUCCEEDED(
          sslConnectionDoHandshake(&conn, nullptr, nullptr, nullptr, 0));
    });
  }
};
void writeAll(Session &s, const Source &cur, const string &request,
              bool upload) {
  for (size_t offset = 0; offset < request.size();) {
    u32 n = 0;
    waitNetwork(cur, "Send", [&] {
      return R_SUCCEEDED(sslConnectionWrite(
          &s.conn, request.data() + offset,
          std::min<size_t>(16384, request.size() - offset), &n));
    });
    require(n && n <= request.size() - offset, bad);
    offset += n;
    if (upload)
      progressBytes = offset;
  }
}

string receive(Session &s, const Source &cur, size_t limit, const Sink &sink) {
  return response(
      [&] {
        char buf[16384];
        u32 n = 0;
        waitNetwork(cur, "Receive", [&] {
          return R_SUCCEEDED(sslConnectionRead(&s.conn, buf, sizeof(buf), &n));
        });
        require(n <= sizeof(buf), bad);
        return string(buf, n);
      },
      limit, sink);
}
} // namespace

string postLogs(const Source &src, const string &token, const string &body) {
  auto host = testHost(src, 8444);
  require(host == "127.0.0.1" || host.rfind("10.", 0) == 0,
          "Check log server address.");
  require(token.size() == 48 && digits(token, "0123456789abcdef"),
          "Check logs.ini token.");
  Session s;
  s.open(src, host, 8444);
  string headers =
      "POST /v1/logs HTTP/1.1\r\nHost: " + host +
      ":8444\r\nContent-Type: application/octet-stream\r\nX-PKP-Token: " +
      token + "\r\nContent-Length: " + std::to_string(body.size()) +
      "\r\nConnection: close\r\n\r\n";
  writeAll(s, src, headers, false);
  progressTotal = body.size();
  writeAll(s, src, body, true);
  string reply;
  auto redirect = receive(s, src, 256,
                          [&](const char *p, size_t n) { reply.append(p, n); });
  require(redirect.empty() && reply.rfind("ok ", 0) == 0 &&
              reply.back() == '\n',
          "Log server did not confirm receipt.");
  return reply.substr(3, reply.size() - 4);
}

void get(const Source &src, const string &asset, size_t limit,
         const Sink &sink) {
  require(
      digits(
          asset,
          "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.-"),
      bad);
  Source cur = src;
  bool appendAsset = true;
  for (int hop = 0; hop < 4; ++hop) {
    string host, basePath;
    uint16_t port = 443;
    parseUrl(cur, host, port, basePath);
    string path = appendAsset ? (basePath + asset) : basePath;
    Session s;
    s.open(cur, host, port);
    string hostHdr = port == 443 ? host : (host + ":" + std::to_string(port));
    string request = "GET " + path + " HTTP/1.1\r\nHost: " + hostHdr +
                     "\r\nUser-Agent: PKP2NX\r\nAccept-Encoding: "
                     "identity\r\nConnection: close\r\n\r\n";
    writeAll(s, cur, request, false);
    auto location = receive(s, cur, limit, sink);
    if (location.empty())
      return;
    require(src.ca.empty(), "Test server redirects are not allowed.");
    cur.base = location;
    appendAsset = false;
  }
  require(false, "Too many update redirects.");
}

void getLinkPlay(string &program) {
  program.clear();
  Source src{feedBase("https://github.com/" + string(updateRepo) + "/releases/", false), ""};
  get(src, "ldn-mitm.nsp", 1024 * 1024, [&](const char *data, size_t n) { program.append(data, n); });
}
#endif
} // namespace swupd
