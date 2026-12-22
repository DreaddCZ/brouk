#include "core/local_net.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
// afunix.h needs the winsock types above.
#include <afunix.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#endif

#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "core/crypto.h"
#include "core/utf8_path.h"

namespace brouk {

namespace {

#if defined(_WIN32)
using NativeSocket = SOCKET;
constexpr NativeSocket kNoSocket = INVALID_SOCKET;

void CloseNative(NativeSocket s) {
  closesocket(s);
}

int PollOne(NativeSocket s, short events, int timeout_ms) {
  WSAPOLLFD fd{};
  fd.fd = s;
  fd.events = events;
  return WSAPoll(&fd, 1, timeout_ms);
}

// Winsock must be started once per process; CEF may have done so already
// (the calls are counted).
bool StartWinsock() {
  static const bool started = [] {
    WSADATA data{};
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }();
  return started;
}

bool SetNonBlocking(NativeSocket s) {
  u_long on = 1;
  return ioctlsocket(s, FIONBIO, &on) == 0;
}

bool ConnectPending() {
  return WSAGetLastError() == WSAEWOULDBLOCK;
}

int SendFlags() {
  return 0;
}
#else
using NativeSocket = int;
constexpr NativeSocket kNoSocket = -1;

void CloseNative(NativeSocket s) {
  close(s);
}

int PollOne(NativeSocket s, short events, int timeout_ms) {
  pollfd fd{};
  fd.fd = s;
  fd.events = events;
  int ready = 0;
  do {
    ready = poll(&fd, 1, timeout_ms);
  } while (ready < 0 && errno == EINTR);
  return ready;
}

bool StartWinsock() {
  return true;
}

bool SetNonBlocking(NativeSocket s) {
  const int flags = fcntl(s, F_GETFL, 0);
  return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool ConnectPending() {
  return errno == EINPROGRESS;
}

int SendFlags() {
#ifdef MSG_NOSIGNAL
  return MSG_NOSIGNAL;
#else
  return 0;
#endif
}
#endif

// Owns a socket.
class Socket {
 public:
  Socket() = default;
  explicit Socket(NativeSocket s) : socket_(s) {}
  ~Socket() { Close(); }
  Socket(const Socket&) = delete;
  Socket& operator=(const Socket&) = delete;
  Socket(Socket&& other) noexcept
      : socket_(std::exchange(other.socket_, kNoSocket)) {}
  Socket& operator=(Socket&& other) noexcept {
    if (this != &other) {
      Close();
      socket_ = std::exchange(other.socket_, kNoSocket);
    }
    return *this;
  }

  NativeSocket get() const { return socket_; }
  bool valid() const { return socket_ != kNoSocket; }
  void Close() {
    if (valid()) {
      CloseNative(socket_);
      socket_ = kNoSocket;
    }
  }

 private:
  NativeSocket socket_ = kNoSocket;
};

Socket NewSocket(int family) {
  if (!StartWinsock()) {
    return {};
  }
  Socket s(socket(family, SOCK_STREAM, 0));
#if defined(SO_NOSIGPIPE)
  if (s.valid()) {
    int on = 1;
    setsockopt(s.get(), SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
  }
#endif
  return s;
}

sockaddr_in Loopback(int port) {
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<std::uint16_t>(port));
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return address;
}

std::optional<sockaddr_un> UnixAddress(const std::filesystem::path& path) {
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  // UTF-8 on Windows too.
  const std::string text = PathToUtf8(path);
  if (text.empty() || text.size() >= sizeof(address.sun_path)) {
    return std::nullopt;
  }
  std::memcpy(address.sun_path, text.c_str(), text.size() + 1);
  return address;
}

class SocketConnection : public LocalConnection {
 public:
  explicit SocketConnection(Socket s) : socket_(std::move(s)) {}

  std::optional<std::string> ReadLine(std::size_t max_bytes,
                                      int timeout_ms) override {
    while (true) {
      if (const std::size_t end = buffer_.find('\n');
          end != std::string::npos) {
        std::string line = buffer_.substr(0, end);
        buffer_.erase(0, end + 1);
        return line;
      }
      if (buffer_.size() > max_bytes) {
        return std::nullopt;
      }
      if (PollOne(socket_.get(), POLLIN, timeout_ms) <= 0) {
        return std::nullopt;
      }
      std::string chunk(4096, '\0');
      const auto n =
          recv(socket_.get(), chunk.data(), static_cast<int>(chunk.size()), 0);
      if (n <= 0) {
        return std::nullopt;
      }
      buffer_.append(chunk.data(), static_cast<std::size_t>(n));
      Wipe(chunk);
    }
  }

  bool Write(std::string_view data) override {
    while (!data.empty()) {
      const auto n = send(socket_.get(), data.data(),
                          static_cast<int>(data.size()), SendFlags());
      if (n <= 0) {
        return false;
      }
      data.remove_prefix(static_cast<std::size_t>(n));
    }
    return true;
  }

  ~SocketConnection() override { Wipe(buffer_); }
  SocketConnection(const SocketConnection&) = delete;
  SocketConnection& operator=(const SocketConnection&) = delete;

 private:
  Socket socket_;
  std::string buffer_;  // May hold a password: wiped.
};

class SocketServer : public LocalSocketServer {
 public:
  SocketServer(Socket s, std::filesystem::path path)
      : socket_(std::move(s)), path_(std::move(path)) {}
  ~SocketServer() override {
    socket_.Close();
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
  }
  SocketServer(const SocketServer&) = delete;
  SocketServer& operator=(const SocketServer&) = delete;

  std::unique_ptr<LocalConnection> Accept(int timeout_ms) override {
    if (PollOne(socket_.get(), POLLIN, timeout_ms) <= 0) {
      return nullptr;
    }
    Socket client(accept(socket_.get(), nullptr, nullptr));
    if (!client.valid()) {
      return nullptr;
    }
    return std::make_unique<SocketConnection>(std::move(client));
  }

 private:
  Socket socket_;
  std::filesystem::path path_;
};

}  // namespace

std::optional<int> FindFreeLocalPort() {
  Socket s = NewSocket(AF_INET);
  if (!s.valid()) {
    return std::nullopt;
  }
  sockaddr_in address = Loopback(0);
  if (bind(s.get(), reinterpret_cast<const sockaddr*>(&address),
           sizeof(address)) != 0) {
    return std::nullopt;
  }
  socklen_t size = sizeof(address);
  if (getsockname(s.get(), reinterpret_cast<sockaddr*>(&address), &size) != 0) {
    return std::nullopt;
  }
  return static_cast<int>(ntohs(address.sin_port));
}

bool IsLocalPortOpen(int port) {
  if (port <= 0 || port > 65535) {
    return false;
  }
  Socket s = NewSocket(AF_INET);
  if (!s.valid()) {
    return false;
  }
  // An open loopback port accepts at once. A closed one refuses at once on
  // macOS and Linux, but Windows tries again for two seconds, and the caller
  // is the UI thread: hence the short wait.
  constexpr int kWaitMs = 100;
  if (!SetNonBlocking(s.get())) {
    return false;
  }
  const sockaddr_in address = Loopback(port);
  if (connect(s.get(), reinterpret_cast<const sockaddr*>(&address),
              sizeof(address)) == 0) {
    return true;
  }
  if (!ConnectPending() || PollOne(s.get(), POLLOUT, kWaitMs) <= 0) {
    return false;
  }
  int error = 0;
  socklen_t size = sizeof(error);
  return getsockopt(s.get(), SOL_SOCKET, SO_ERROR,
                    reinterpret_cast<char*>(&error), &size) == 0 &&
         error == 0;
}

Result<std::unique_ptr<LocalSocketServer>> ListenLocalSocket(
    const std::filesystem::path& path) {
  const std::optional<sockaddr_un> address = UnixAddress(path);
  if (!address) {
    return Error{"Socket path is too long: " + PathToUtf8(path)};
  }
  Socket s = NewSocket(AF_UNIX);
  if (!s.valid()) {
    return Error{"Could not create a local socket"};
  }
  std::error_code ignored;
  std::filesystem::remove(path, ignored);
  if (bind(s.get(), reinterpret_cast<const sockaddr*>(&*address),
           sizeof(*address)) != 0 ||
      listen(s.get(), 8) != 0) {
    return Error{"Could not listen on " + PathToUtf8(path)};
  }
  return std::unique_ptr<LocalSocketServer>(
      std::make_unique<SocketServer>(std::move(s), path));
}

Result<std::unique_ptr<LocalConnection>> ConnectLocalSocket(
    const std::filesystem::path& path) {
  const std::optional<sockaddr_un> address = UnixAddress(path);
  if (!address) {
    return Error{"Socket path is too long: " + PathToUtf8(path)};
  }
  Socket s = NewSocket(AF_UNIX);
  if (!s.valid() ||
      connect(s.get(), reinterpret_cast<const sockaddr*>(&*address),
              sizeof(*address)) != 0) {
    return Error{"Could not connect to Brouk"};
  }
  return std::unique_ptr<LocalConnection>(
      std::make_unique<SocketConnection>(std::move(s)));
}

Result<std::filesystem::path> MakePrivateFolder(std::string_view prefix) {
  std::error_code error;
  std::filesystem::path temp = std::filesystem::temp_directory_path(error);
  if (error) {
    return Error{"No temporary folder: " + error.message()};
  }
#if defined(_WIN32)
  // %TEMP% is in the user's own profile, which only they can open.
  std::string name(prefix);
  name += '-';
  for (unsigned char c : RandomBytes(8)) {
    constexpr std::string_view kHex = "0123456789abcdef";
    name += kHex[c >> 4U];
    name += kHex[c & 0xFU];
  }
  std::filesystem::path folder = temp / name;
  if (!std::filesystem::create_directory(folder, error) || error) {
    return Error{"Could not create " + PathToUtf8(folder)};
  }
  return folder;
#else
  std::string pattern = (temp / (std::string(prefix) + "-XXXXXX")).string();
  std::vector<char> buffer(pattern.begin(), pattern.end());
  buffer.push_back('\0');
  // mkdtemp creates the folder with mode 0700.
  if (mkdtemp(buffer.data()) == nullptr) {
    return Error{"Could not create a folder in " + PathToUtf8(temp)};
  }
  return std::filesystem::path(buffer.data());
#endif
}

}  // namespace brouk
