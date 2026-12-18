#include "update.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <chrono>
#include <cstring>
#include <thread>
#ifdef __SWITCH__
#include <fcntl.h>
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

string testHost(const Source &src) {
  const string suffix = ":8443/";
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
    require(!cancelled, "Cancelled.");
    require(Clock::now() < end,
            phase + " timed out. Check Wi-Fi and the certificate.");
    bool done = progress();
    require(!cancelled, "Cancelled.");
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
  void open(const Source &src, const string &host) {
    const char *error =
        "Cannot connect. Check the private test server and Wi-Fi.";
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(8443);
    require(inet_pton(AF_INET, host.c_str(), &address.sin_addr) == 1, error);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    require(fd >= 0 && fcntl(fd, F_SETFL, O_NONBLOCK) == 0, error);
    if (connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) <
        0) {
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
    {
      const auto &ca = src.ca;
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
} // namespace

void get(const Source &src, const string &asset, size_t limit,
         const Sink &sink) {
  auto host = testHost(src);
  require(
      digits(
          asset,
          "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.-"),
      bad);
  Session s;
  s.open(src, host);
  string request = "GET /" + asset + " HTTP/1.1\r\nHost: " + host +
                   ":8443\r\nUser-Agent: PKP2NX\r\nAccept-Encoding: "
                   "identity\r\nConnection: close\r\n\r\n";
  for (size_t offset = 0; offset < request.size();) {
    u32 n = 0;
    waitNetwork(src, "Send", [&] {
      return R_SUCCEEDED(sslConnectionWrite(&s.conn, request.data() + offset,
                                            request.size() - offset, &n));
    });
    require(n && n <= request.size() - offset, bad);
    offset += n;
  }
  auto location = response(
      [&] {
        char buf[16384];
        u32 n = 0;
        waitNetwork(src, "Receive", [&] {
          return R_SUCCEEDED(sslConnectionRead(&s.conn, buf, sizeof(buf), &n));
        });
        require(n <= sizeof(buf), bad);
        return string(buf, n);
      },
      limit, sink);
  require(location.empty(), "Test server redirects are not allowed.");
}
#endif
} // namespace swupd
