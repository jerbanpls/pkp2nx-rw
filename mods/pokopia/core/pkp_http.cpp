// SPDX-License-Identifier: GPL-3.0-or-later
// See pkp_http.h. Steps once per game frame (a Feature::game_frame), never blocks: O_NONBLOCK sockets and Poll with timeout 0.
// No newlib on the game thread: fixed buffers, hand-made strings, the arm counter for time.
//
// nn::socket C-style overloads (sdk symbols, checked present): Socket(int,int,int), Connect(int,const sockaddr*,unsigned),
// Send(int,const void*,size_t,int), Recv(int,void*,size_t,int), Close(int), Fcntl(int,int,...) (the flag goes in x2, the
// variadic part is in registers in AAPCS64), Poll(pollfd*,unsigned long,int), GetLastErrno(). The values are the console's BSD ones:
// sockaddr_in = {len 16, family 2, port BE, addr}, F_SETFL 4 / F_GETFL 3, O_NONBLOCK 0x800 (Linux) or 4 (BSD) verified at run time, errno Linux or BSD numbers, POLLIN 1, POLLOUT 4.
#include "core/pkp_http.h"

#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"
#include "nxrt/log.h"
#include "o2n/net_http.h"

namespace nxrt::games::pkp::http {

namespace {

constexpr const char* kTag = "http";
constexpr uint64_t kTimeoutTicks = 3ull * 19200000ull;   // 3 s of the arm counter (19.2 MHz)
// Console bsd replies carry Linux errno numbers (console testing logs: connect EINPROGRESS = 115, ENOBUFS = 105); BSD numbers kept too.
constexpr int kEINTR = 4;
bool err_is(int e, int linux_v, int bsd_v) { return e == linux_v || e == bsd_v; }
bool would_block(int e) { return err_is(e, 11, 35) || e == kEINTR; }                    // EAGAIN
bool connecting(int e) { return err_is(e, 115, 36) || err_is(e, 114, 37) || would_block(e); }   // EINPROGRESS, EALREADY
constexpr size_t kReplyMax = 1024;

struct Fn {
    uint64_t socket = 0, connect = 0, send = 0, recv = 0, close = 0, fcntl = 0, poll = 0, last_errno = 0;
    bool tried = false, ok = false;
};
Fn g_fn;

enum class St : uint8_t { Idle, Connecting, Sending, Receiving };
St g_st = St::Idle;
int g_fd = -1;
uint64_t g_start = 0;
IslandTimeCb g_cb = nullptr;
void* g_user = nullptr;
bool g_put = false;
int64_t g_put_offset = 0;
char g_req[320];
size_t g_req_len = 0, g_sent = 0;
char g_reply[kReplyMax];
size_t g_have = 0;
alignas(8) uint8_t g_addr[16];
struct PollFd { int32_t fd; int16_t events; int16_t revents; };
alignas(8) PollFd g_pfd;
uint64_t g_base = 0;
const char* g_fail_step = "";
int g_fail_err = 0;

uint64_t ticks() {
    uint64_t t;
    // cntpct_el0, as libnx armGetSystemTick: Horizon traps EL0 reads of cntvct_el0 (console testing crash at boot on both consoles).
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t));
    return t;
}

size_t put_str(char* d, size_t n, const char* s) {
    const size_t l = std::strlen(s);
    std::memcpy(d + n, s, l);
    return n + l;
}
size_t put_int(char* d, size_t n, int64_t v) {
    char tmp[24];
    int k = 0;
    uint64_t u = v < 0 ? 0 - static_cast<uint64_t>(v) : static_cast<uint64_t>(v);
    do { tmp[k++] = static_cast<char>('0' + u % 10); u /= 10; } while (u);
    if (v < 0) d[n++] = '-';
    while (k) d[n++] = tmp[--k];
    return n;
}
uint8_t g_connect_ip[4] = {};
uint16_t g_connect_port = 8080;

bool have_host() { return g_host && g_host->cloud_host && g_host->cloud_host[0]; }

bool parse_ipv4(const char* s, uint8_t out[4]) {
    if (!s || !s[0]) return false;
    for (int part = 0; part < 4; ++part) {
        if (*s < '0' || *s > '9') return false;
        unsigned val = 0;
        while (*s >= '0' && *s <= '9') {
            val = val * 10 + static_cast<unsigned>(*s - '0');
            if (val > 255) return false;
            ++s;
        }
        out[part] = static_cast<uint8_t>(val);
        if (part < 3) {
            if (*s != '.') return false;
            ++s;
        }
    }
    return *s == '\0';
}

bool resolve() {
    if (g_fn.tried) return g_fn.ok;
    g_fn.tried = true;
    if (!g_host || !g_host->sdk_symbol) {
        NXLOG_W(kTag, "the runtime cannot look up the game's socket functions");
        return false;
    }
    auto sym = [](const char* n) { return g_host->sdk_symbol(n); };
    g_fn.socket = sym("_ZN2nn6socket6SocketEiii");
    g_fn.connect = sym("_ZN2nn6socket7ConnectEiPK8sockaddrj");
    g_fn.send = sym("_ZN2nn6socket4SendEiPKvmi");
    g_fn.recv = sym("_ZN2nn6socket4RecvEiPvmi");
    g_fn.close = sym("_ZN2nn6socket5CloseEi");
    g_fn.fcntl = sym("_ZN2nn6socket5FcntlEiiz");
    g_fn.poll = sym("_ZN2nn6socket4PollEP6pollfdmi");
    g_fn.last_errno = sym("_ZN2nn6socket12GetLastErrnoEv");
    g_fn.ok = g_fn.socket && g_fn.connect && g_fn.send && g_fn.recv && g_fn.close && g_fn.fcntl && g_fn.poll && g_fn.last_errno;
    if (!g_fn.ok)
        NXLOG_W(kTag, "game socket functions missing (socket %d connect %d send %d recv %d close %d fcntl %d poll %d errno %d)",
                g_fn.socket != 0, g_fn.connect != 0, g_fn.send != 0, g_fn.recv != 0, g_fn.close != 0, g_fn.fcntl != 0, g_fn.poll != 0,
                g_fn.last_errno != 0);
    return g_fn.ok;
}

int32_t ret(uint64_t x0) { return static_cast<int32_t>(static_cast<uint32_t>(x0)); }
int last_errno(::Ctx* c) { return ret(guest::call(c, g_fn.last_errno, 0)); }

void finish(::Ctx* c, bool ok, int64_t now, int64_t off, uint32_t ver, const char* step, int err) {
    if (g_fd >= 0) guest::call(c, g_fn.close, static_cast<uint64_t>(g_fd));
    g_fd = -1;
    g_st = St::Idle;
    if (!ok) {
        g_fail_step = step;
        g_fail_err = err;
        NXLOG_W(kTag, "request failed: %s (%d)", step, err);
    }
    IslandTimeCb cb = g_cb;
    void* u = g_user;
    g_cb = nullptr;
    if (cb) cb(ok, now, off, ver, u);
}

bool begin(IslandTimeCb cb, void* user, bool put, int64_t offset) {
    if (g_st != St::Idle || !cb || !have_host()) return false;
    uint8_t ip[4] = {};
    if (!parse_ipv4(g_host->cloud_host, ip)) {
        NXLOG_W(kTag, "cloud_host = %s is not an IPv4 address such as 192.0.2.10: the island time is not asked for", g_host->cloud_host);
        return false;
    }
    if (!resolve()) return false;
    const uint16_t port = g_host->cloud_time_port ? g_host->cloud_time_port : 8080;
    std::memcpy(g_connect_ip, ip, 4);
    g_connect_port = port;
    char body[48];
    size_t bl = 0;
    if (put) {
        bl = put_str(body, bl, "{\"offset\":");
        bl = put_int(body, bl, offset);
        body[bl++] = '}';
    }
    size_t n = 0;
    n = put_str(g_req, n, put ? "PUT /api/v1/island-time HTTP/1.1\r\n" : "GET /api/v1/island-time HTTP/1.1\r\n");
    n = put_str(g_req, n, "Host: ");
    n = put_str(g_req, n, g_host->cloud_host);
    n = put_str(g_req, n, ":");
    n = put_int(g_req, n, static_cast<int64_t>(port));
    n = put_str(g_req, n, "\r\nConnection: close\r\n");
    if (put) {
        n = put_str(g_req, n, "Content-Type: application/json\r\nContent-Length: ");
        n = put_int(g_req, n, static_cast<int64_t>(bl));
        n = put_str(g_req, n, "\r\n");
    }
    n = put_str(g_req, n, "\r\n");
    std::memcpy(g_req + n, body, bl);
    g_req_len = n + bl;
    g_sent = 0;
    g_have = 0;
    g_cb = cb;
    g_user = user;
    g_put = put;
    g_put_offset = offset;
    g_start = ticks();
    g_st = St::Connecting;
    g_fd = -2;   // not opened yet: the first step opens it (it needs the game thread's context)
    return true;
}

// Poll one fd with timeout 0: the revents, or -1 on a Poll error.
int poll_fd(::Ctx* c, int16_t ev) {
    g_pfd = {g_fd, ev, 0};
    const int r = ret(guest::call(c, g_fn.poll, reinterpret_cast<uint64_t>(&g_pfd), 1, 0));
    return r < 0 ? -1 : (r == 0 ? 0 : g_pfd.revents);
}

void step(::Ctx* c) {
    if (g_st == St::Idle) return;
    if (ticks() - g_start > kTimeoutTicks) {
        finish(c, false, 0, 0, 0, g_st == St::Connecting ? "timeout while connecting" : g_st == St::Sending ? "timeout while sending" : "timeout waiting for the reply", 0);
        return;
    }
    if (g_st == St::Connecting) {
        if (g_fd == -2) {
            const int fd = ret(guest::call(c, g_fn.socket, 2, 1, 0));   // AF_INET, SOCK_STREAM
            if (fd < 0) { g_fd = -1; finish(c, false, 0, 0, 0, "socket", last_errno(c)); return; }
            g_fd = fd;
            // F_SETFL (4) with O_NONBLOCK: Linux 0x800 first, then BSD 4; checked with F_GETFL (3). Never connect blocking (it would
            // stall the game thread), so a socket that will not go non-blocking is closed and the request fails.
            bool nb = false;
            for (uint64_t flag : {0x800ull, 4ull}) {
                guest::call(c, g_fn.fcntl, static_cast<uint64_t>(fd), 4, flag);
                const int fl = ret(guest::call(c, g_fn.fcntl, static_cast<uint64_t>(fd), 3, 0));
                if (fl >= 0 && (static_cast<uint64_t>(fl) & flag)) { nb = true; break; }
            }
            if (!nb) { finish(c, false, 0, 0, 0, "nonblock", last_errno(c)); return; }
            std::memset(g_addr, 0, sizeof g_addr);
            g_addr[0] = 16; g_addr[1] = 2;                    // sa_len, AF_INET
            g_addr[2] = static_cast<uint8_t>(g_connect_port >> 8);
            g_addr[3] = static_cast<uint8_t>(g_connect_port & 0xff);
            std::memcpy(g_addr + 4, g_connect_ip, 4);
            const int r = ret(guest::call(c, g_fn.connect, static_cast<uint64_t>(fd), reinterpret_cast<uint64_t>(g_addr), 16));
            if (r == 0) { g_st = St::Sending; return; }
            const int e = last_errno(c);
            if (!connecting(e)) { finish(c, false, 0, 0, 0, "connect", e); return; }
            return;
        }
        const int rev = poll_fd(c, 4);   // POLLOUT
        if (rev < 0) { finish(c, false, 0, 0, 0, "poll (connect)", last_errno(c)); return; }
        if (rev & 0x38) { finish(c, false, 0, 0, 0, "connect refused or reset", rev); return; }   // POLLERR | POLLHUP | POLLNVAL
        if (rev & 4) g_st = St::Sending;
        return;
    }
    if (g_st == St::Sending) {
        const int r = ret(guest::call(c, g_fn.send, static_cast<uint64_t>(g_fd), reinterpret_cast<uint64_t>(g_req + g_sent), g_req_len - g_sent, 0));
        if (r < 0) {
            const int e = last_errno(c);
            if (!would_block(e)) finish(c, false, 0, 0, 0, "send", e);
            return;
        }
        g_sent += static_cast<size_t>(r);
        if (g_sent >= g_req_len) g_st = St::Receiving;
        return;
    }
    // Receiving
    const int rev = poll_fd(c, 1);   // POLLIN
    if (rev < 0) { finish(c, false, 0, 0, 0, "poll (recv)", last_errno(c)); return; }
    if (rev == 0) return;
    bool eof = false;
    if (g_have < kReplyMax) {
        const int r = ret(guest::call(c, g_fn.recv, static_cast<uint64_t>(g_fd), reinterpret_cast<uint64_t>(g_reply + g_have), kReplyMax - g_have, 0));
        if (r < 0) {
            const int e = last_errno(c);
            if (!would_block(e)) finish(c, false, 0, 0, 0, "recv", e);
            return;
        }
        if (r == 0) eof = true; else g_have += static_cast<size_t>(r);
    }
    int status = 0;
    int64_t now = 0, off = 0;
    uint32_t ver = 0;
    const int pr = o2n_http_parse_reply(g_reply, g_have, &status, &now, &off, &ver);
    if (pr == O2N_HTTP_NEED_MORE && !eof && g_have < kReplyMax) return;
    if (pr == O2N_HTTP_OK) {
        if (g_put && off != g_put_offset) { finish(c, false, 0, 0, 0, "server stored another offset", static_cast<int>(off)); return; }
        finish(c, true, now, off, ver, nullptr, 0);
        return;
    }
    finish(c, false, 0, 0, 0, pr == O2N_HTTP_STATUS ? "server status" : "reply", pr == O2N_HTTP_STATUS ? status : pr);
}

// With Testing on and a cloud_host: one island time GET each time a session goes online (kIsOnline 0 -> 1, sampled once a second), for
// the log. Not for everyone: it takes a socket just when the game opens its own.
bool g_was_online = false, g_diag_pending = false;
uint64_t g_last_sample = 0;

// console testing: V1 got ENOBUFS (105) at socket() while the game's own sockets were tight: the diagnostic (only it) retries, 3 tries, 2 s apart.
constexpr int kDiagTries = 3;
constexpr uint64_t kDiagRetryTicks = 2ull * 19200000ull;
int g_diag_try = 0;
uint64_t g_diag_retry_at = 0;   // 0: no retry waiting

void diag_cb(bool ok, int64_t now, int64_t off, uint32_t ver, void*) {
    if (ok) {
        NXLOG_I(kTag, "island time: server %lld offset %lld version %u", static_cast<long long>(now), static_cast<long long>(off), ver);
        return;
    }
    NXLOG_I(kTag, "island time: unavailable (%s, %d), try %d of %d", g_fail_step, g_fail_err, g_diag_try, kDiagTries);
    if (g_diag_try < kDiagTries) g_diag_retry_at = ticks() + kDiagRetryTicks;
}

void game_frame(::Ctx* c) {
    step(c);
    const uint64_t t = ticks();
    if (g_base && t - g_last_sample >= 19200000ull) {
        g_last_sample = t;
        const bool online = guest::call(c, g_base + layout::kIsOnline, 0) & 1;
        if (online && !g_was_online && have_host() && settings::get_bool(settings::Key::Testing)) { g_diag_pending = true; g_diag_try = 0; g_diag_retry_at = 0; }
        g_was_online = online;
    }
    if (g_diag_retry_at && g_st == St::Idle && t >= g_diag_retry_at) {
        g_diag_retry_at = 0;
        g_diag_pending = true;
    }
    if (g_diag_pending && g_st == St::Idle) {
        g_diag_pending = false;
        ++g_diag_try;
        get_island_time(&diag_cb, nullptr);   // says itself why it cannot start
    }
}

void install(const FeatureInstall& in) { g_base = in.base; }

}  // namespace

bool get_island_time(IslandTimeCb cb, void* user) { return begin(cb, user, false, 0); }

}  // namespace nxrt::games::pkp::http

namespace nxrt::games::pkp {
extern const Feature kHttpFeature;
const Feature kHttpFeature = {.name = "http", .install = &http::install, .game_frame = &http::game_frame};
}  // namespace nxrt::games::pkp
