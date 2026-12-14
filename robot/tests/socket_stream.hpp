// Desktop TCP socket as a quanta::ByteStream, to run WsClient against a real server in tests.
#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;
#define QUANTA_BAD_SOCK INVALID_SOCKET
#define QUANTA_CLOSE closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t = int;
#define QUANTA_BAD_SOCK (-1)
#define QUANTA_CLOSE ::close
#endif

#include "quanta/ws_client.h"

class SocketStream : public quanta::ByteStream {
 public:
  ~SocketStream() override { close(); }
  bool open(const char* host, uint16_t port) override {
    close();
    s_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s_ == QUANTA_BAD_SOCK) return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1 ||
        ::connect(s_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
      close();
      return false;
    }
    int one = 1;
    setsockopt(s_, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
    return true;
  }
  bool isOpen() override {
    if (s_ == QUANTA_BAD_SOCK) return false;
    // Readable with nothing to read = peer closed.
    fd_set r;
    FD_ZERO(&r);
    FD_SET(s_, &r);
    timeval tv{0, 0};
    if (select(static_cast<int>(s_) + 1, &r, nullptr, nullptr, &tv) > 0 && pending() == 0) {
      char c;
      if (::recv(s_, &c, 1, MSG_PEEK) <= 0) close();
    }
    return s_ != QUANTA_BAD_SOCK;
  }
  int available() override { return s_ == QUANTA_BAD_SOCK ? 0 : pending(); }
  int read(uint8_t* b, size_t n) override {
    const int r = ::recv(s_, reinterpret_cast<char*>(b), static_cast<int>(n), 0);
    return r > 0 ? r : 0;
  }
  bool write(const uint8_t* b, size_t n) override {
    while (n > 0 && s_ != QUANTA_BAD_SOCK) {
      const int w = ::send(s_, reinterpret_cast<const char*>(b), static_cast<int>(n), 0);
      if (w <= 0) return false;
      b += w;
      n -= static_cast<size_t>(w);
    }
    return n == 0;
  }
  void close() override {
    if (s_ != QUANTA_BAD_SOCK) QUANTA_CLOSE(s_);
    s_ = QUANTA_BAD_SOCK;
  }

 private:
  int pending() {
#ifdef _WIN32
    u_long n = 0;
    ioctlsocket(s_, FIONREAD, &n);
#else
    int n = 0;
    ioctl(s_, FIONREAD, &n);
#endif
    return static_cast<int>(n);
  }
  sock_t s_ = QUANTA_BAD_SOCK;
};
