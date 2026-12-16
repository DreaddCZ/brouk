#ifndef BROUK_CORE_LOCAL_NET_H_
#define BROUK_CORE_LOCAL_NET_H_

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "core/result.h"

namespace brouk {

// Small pieces of networking on this computer only, for the SSH tunnel of a
// profile (017): a free port for `ssh -D`, checking that it listens, and the
// channel the askpass helper uses to ask Brouk for a password. Nothing here
// talks to other computers.

// A TCP port on 127.0.0.1 that nothing listens on right now (the system
// picks it). Another program could take it before it is used; the caller
// copes with that (ssh then fails and is started again on a new port).
std::optional<int> FindFreeLocalPort();

// Whether something accepts TCP connections on 127.0.0.1:`port`.
bool IsLocalPortOpen(int port);

// One connection over a Unix domain socket (also on Windows 10 and later).
class LocalConnection {
 public:
  virtual ~LocalConnection() = default;
  // A line without its "\n", at most `max_bytes` long; nullopt when the
  // other end closed, the line is too long, or nothing came for
  // `timeout_ms` (-1: wait as long as it takes).
  virtual std::optional<std::string> ReadLine(std::size_t max_bytes,
                                              int timeout_ms) = 0;
  virtual bool Write(std::string_view data) = 0;
};

// Listens on a Unix domain socket file. Only the user can reach it: it is
// created in a folder only the user can open (see MakePrivateFolder).
class LocalSocketServer {
 public:
  virtual ~LocalSocketServer() = default;
  // Waits up to `timeout_ms` for a connection; nullptr if none came.
  virtual std::unique_ptr<LocalConnection> Accept(int timeout_ms) = 0;
};

Result<std::unique_ptr<LocalSocketServer>> ListenLocalSocket(
    const std::filesystem::path& path);
Result<std::unique_ptr<LocalConnection>> ConnectLocalSocket(
    const std::filesystem::path& path);

// Creates a new folder with a random name in the system's temporary folder
// that only the current user can open (0700 on macOS and Linux; the user's
// own temporary folder on Windows is already private).
Result<std::filesystem::path> MakePrivateFolder(std::string_view prefix);

}  // namespace brouk

#endif  // BROUK_CORE_LOCAL_NET_H_
