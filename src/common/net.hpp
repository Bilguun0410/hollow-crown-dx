#pragma once
// Minimal portable TCP with newline-delimited JSON messages. Every message is
// one JSON object with a "t" (type) field, e.g. {"t":"move","x":120,...}.
// This replaces socket.io from the web version.
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace net {

using json = nlohmann::json;
using sock_t = intptr_t;
constexpr sock_t BAD_SOCK = -1;

/** Call once before using sockets (WSAStartup on Windows). */
bool init();

/** Milliseconds since the Unix epoch (like JS Date.now()). */
int64_t nowMs();

/** A connected peer: buffered, non-blocking reads and writes. */
class Conn {
 public:
  Conn() = default;
  explicit Conn(sock_t s);
  ~Conn();
  Conn(const Conn&) = delete;
  Conn& operator=(const Conn&) = delete;
  Conn(Conn&& o) noexcept;
  Conn& operator=(Conn&& o) noexcept;

  bool open() const { return sock_ != BAD_SOCK && !closed_; }
  sock_t socket() const { return sock_; }
  void send(const json& msg);
  /** Reads whatever has arrived and appends complete messages to `out`. */
  void pump(std::vector<json>& out);
  /** Writes buffered output; call every frame / tick. */
  void flush();
  void close();

 private:
  sock_t sock_ = BAD_SOCK;
  bool closed_ = false;
  std::string in_, out_;
};

/** Blocking connect with a timeout. Returns BAD_SOCK and sets `err` on failure. */
sock_t connectTo(const std::string& host, int port, int timeoutMs, std::string& err);

/** Listening socket. */
class Listener {
 public:
  ~Listener();
  bool listen(int port, std::string& err);
  /** Accepts one pending connection, or BAD_SOCK if none. */
  sock_t accept();
  sock_t socket() const { return sock_; }
  void close();

 private:
  sock_t sock_ = BAD_SOCK;
};

/** Waits until one of the sockets is readable or the timeout passes. */
void waitReadable(const std::vector<sock_t>& socks, int timeoutMs);

/** "host:port" or "host" (default port) -> parts. */
void splitAddress(const std::string& addr, std::string& host, int& port, int defaultPort);

}  // namespace net
