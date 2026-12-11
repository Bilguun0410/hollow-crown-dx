#include "common/net.hpp"

#include <chrono>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using socklen_t = int;
using native_t = SOCKET;
#define SOCK_ERR WSAGetLastError()
#define WOULD_BLOCK(e) ((e) == WSAEWOULDBLOCK)
#define IN_PROGRESS(e) ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS)
static void closeSock(net::sock_t s) { closesocket((SOCKET)s); }
#else
#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using native_t = int;
#define SOCK_ERR errno
#define WOULD_BLOCK(e) ((e) == EAGAIN || (e) == EWOULDBLOCK)
#define IN_PROGRESS(e) ((e) == EINPROGRESS)
static void closeSock(net::sock_t s) { ::close((int)s); }
#endif

namespace net {

namespace {
constexpr size_t MAX_LINE = 1 << 20;  // drop peers that send absurd lines

void setNonBlocking(sock_t s) {
#ifdef _WIN32
  u_long mode = 1;
  ioctlsocket((SOCKET)s, FIONBIO, &mode);
#else
  int flags = fcntl((int)s, F_GETFL, 0);
  fcntl((int)s, F_SETFL, flags | O_NONBLOCK);
#endif
}

void setNoDelay(sock_t s) {
  int one = 1;
  setsockopt((native_t)s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
}
}  // namespace

bool init() {
#ifdef _WIN32
  static bool done = false;
  if (done) return true;
  WSADATA d;
  done = WSAStartup(MAKEWORD(2, 2), &d) == 0;
  return done;
#else
  signal(SIGPIPE, SIG_IGN);
  return true;
#endif
}

int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

// ------------------------------------------------------------------ Conn

Conn::Conn(sock_t s) : sock_(s) {
  if (s != BAD_SOCK) {
    setNonBlocking(s);
    setNoDelay(s);
  }
}

Conn::~Conn() { close(); }

Conn::Conn(Conn&& o) noexcept : sock_(o.sock_), closed_(o.closed_), in_(std::move(o.in_)), out_(std::move(o.out_)) {
  o.sock_ = BAD_SOCK;
}

Conn& Conn::operator=(Conn&& o) noexcept {
  if (this != &o) {
    close();
    sock_ = o.sock_;
    closed_ = o.closed_;
    in_ = std::move(o.in_);
    out_ = std::move(o.out_);
    o.sock_ = BAD_SOCK;
  }
  return *this;
}

void Conn::close() {
  if (sock_ != BAD_SOCK) closeSock(sock_);
  sock_ = BAD_SOCK;
  closed_ = true;
}

void Conn::send(const json& msg) {
  if (!open()) return;
  out_ += msg.dump();
  out_ += '\n';
  if (out_.size() > 8 * MAX_LINE) close();  // peer isn't reading
}

void Conn::flush() {
  while (open() && !out_.empty()) {
    int n = ::send((native_t)sock_, out_.data(), (int)out_.size(), 0);
    if (n > 0) {
      out_.erase(0, (size_t)n);
      continue;
    }
    int e = SOCK_ERR;
    if (n < 0 && WOULD_BLOCK(e)) return;
    close();
  }
}

void Conn::pump(std::vector<json>& out) {
  char buf[16384];
  while (open()) {
    int n = ::recv((native_t)sock_, buf, sizeof buf, 0);
    if (n > 0) {
      in_.append(buf, (size_t)n);
      if (in_.size() > MAX_LINE) {
        close();
        return;
      }
      continue;
    }
    if (n == 0) {
      close();
      break;
    }
    int e = SOCK_ERR;
    if (!WOULD_BLOCK(e)) close();
    break;
  }
  size_t start = 0;
  for (size_t nl; (nl = in_.find('\n', start)) != std::string::npos; start = nl + 1) {
    if (nl == start) continue;
    json msg = json::parse(in_.begin() + (long)start, in_.begin() + (long)nl, nullptr, false);
    if (!msg.is_discarded() && msg.is_object()) out.push_back(std::move(msg));
  }
  in_.erase(0, start);
}

// ------------------------------------------------------------------ connect / listen

sock_t connectTo(const std::string& host, int port, int timeoutMs, std::string& err) {
  init();
  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  std::string portStr = std::to_string(port);
  if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
    err = "Unknown host " + host;
    return BAD_SOCK;
  }
  sock_t result = BAD_SOCK;
  err = "Could not reach " + host + ":" + portStr;
  for (addrinfo* ai = res; ai && result == BAD_SOCK; ai = ai->ai_next) {
    auto s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if ((sock_t)s == BAD_SOCK) continue;
    setNonBlocking((sock_t)s);
    int rc = ::connect(s, ai->ai_addr, (socklen_t)ai->ai_addrlen);
    bool ok = rc == 0;
    if (!ok && IN_PROGRESS(SOCK_ERR)) {
      fd_set wfds;
      FD_ZERO(&wfds);
      FD_SET(s, &wfds);
      timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
      if (select((int)s + 1, nullptr, &wfds, nullptr, &tv) > 0) {
        int soErr = 0;
        socklen_t len = sizeof soErr;
        getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&soErr, &len);
        ok = soErr == 0;
      }
    }
    if (ok)
      result = (sock_t)s;
    else
      closeSock((sock_t)s);
  }
  freeaddrinfo(res);
  if (result != BAD_SOCK) err.clear();
  return result;
}

Listener::~Listener() { close(); }

void Listener::close() {
  if (sock_ != BAD_SOCK) closeSock(sock_);
  sock_ = BAD_SOCK;
}

bool Listener::listen(int port, std::string& err) {
  init();
  auto s = ::socket(AF_INET, SOCK_STREAM, 0);
  if ((sock_t)s == BAD_SOCK) {
    err = "socket() failed";
    return false;
  }
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons((uint16_t)port);
  if (::bind(s, (sockaddr*)&addr, sizeof addr) != 0 || ::listen(s, 16) != 0) {
    err = "Port " + std::to_string(port) + " is busy";
    closeSock((sock_t)s);
    return false;
  }
  setNonBlocking((sock_t)s);
  sock_ = (sock_t)s;
  return true;
}

sock_t Listener::accept() {
  if (sock_ == BAD_SOCK) return BAD_SOCK;
  auto s = ::accept((native_t)sock_, nullptr, nullptr);
  return (sock_t)s;
}

void waitReadable(const std::vector<sock_t>& socks, int timeoutMs) {
  fd_set rfds;
  FD_ZERO(&rfds);
  sock_t maxFd = 0;
  for (sock_t s : socks) {
    if (s == BAD_SOCK) continue;
    FD_SET((native_t)s, &rfds);
    if (s > maxFd) maxFd = s;
  }
  timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
  select((int)maxFd + 1, &rfds, nullptr, nullptr, &tv);
}

void splitAddress(const std::string& addr, std::string& host, int& port, int defaultPort) {
  port = defaultPort;
  host = addr;
  auto colon = addr.rfind(':');
  if (colon != std::string::npos && addr.find(':') == colon) {
    host = addr.substr(0, colon);
    try {
      port = std::stoi(addr.substr(colon + 1));
    } catch (...) {
      port = defaultPort;
    }
  }
  if (host.empty()) host = "127.0.0.1";
}

}  // namespace net
