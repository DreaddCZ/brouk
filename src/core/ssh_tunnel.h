#ifndef BROUK_CORE_SSH_TUNNEL_H_
#define BROUK_CORE_SSH_TUNNEL_H_

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/process_runner.h"
#include "core/result.h"

namespace brouk {

// The SSH tunnel of a profile (017): `ssh -N -D 127.0.0.1:<port>` started
// by Brouk and used as the profile's SOCKS v5 proxy.

struct SshTunnelConfig {
  std::filesystem::path ssh;         // The ssh program.
  std::string host;                  // Checked with IsValidSshHost.
  int port = 0;                      // 0: from the SSH config, or 22.
  std::vector<std::string> options;  // Checked with ParseSshOptions.
  int local_port = 0;                // Where the SOCKS proxy listens.
  // Variables for ssh: the askpass program, socket and token.
  std::vector<std::pair<std::string, std::string>> environment;

  bool operator==(const SshTunnelConfig& other) const = default;
};

// ssh's arguments: the dynamic forward on 127.0.0.1 only, keep-alives so a
// dead connection is noticed, failure if the forward cannot be set up, the
// user's options, and the destination after "--" (never read as an option).
std::vector<std::string> SshTunnelArguments(const SshTunnelConfig& config);

// Where to look for ssh when the setting is empty: the system's OpenSSH.
std::vector<std::filesystem::path> SshCandidates();

enum class TunnelState {
  kStopped,     // Not started, or stopped by the user or Brouk.
  kConnecting,  // ssh runs (or will run again soon), the port is not open.
  kConnected,   // The SOCKS port accepts connections.
  kFailed,      // ssh could not start, or ended 3 times in a row.
};

// Starts ssh, watches it, and starts it again when it ends unexpectedly:
// up to 3 tries with increasing delays (1, 2, 4 s), then kFailed. Driven
// by Poll(), called regularly by the owner. Not thread-safe: one thread
// (the UI thread in Brouk).
class SshTunnel {
 public:
  using Launcher = std::function<Result<std::unique_ptr<BackgroundProcess>>(
      const ProcessRequest& request)>;
  using PortCheck = std::function<bool(int port)>;
  using Clock = std::function<std::chrono::steady_clock::time_point()>;

  // The defaults run real programs and check real ports.
  explicit SshTunnel(SshTunnelConfig config,
                     Launcher launcher = StartBackgroundProcess,
                     PortCheck port_check = nullptr,
                     Clock clock = nullptr);
  ~SshTunnel();
  SshTunnel(const SshTunnel&) = delete;
  SshTunnel& operator=(const SshTunnel&) = delete;

  // From kStopped or kFailed: starts ssh (a fresh set of 3 tries).
  void Start();
  // Ends ssh and any retry.
  void Stop();
  // Checks ssh and the port; starts a retry when it is due. Returns whether
  // the state changed.
  bool Poll();

  TunnelState state() const { return state_; }
  const SshTunnelConfig& config() const { return config_; }
  // When it last became connected (kConnected only).
  std::chrono::steady_clock::time_point connected_since() const {
    return connected_since_;
  }
  // ssh's recent output and Brouk's notes ("Starting ssh …", "ssh ended
  // with code 255"), oldest first, at most 64 KiB. ssh never prints the
  // answers given to it.
  const std::string& log() const { return log_; }
  // The last line explaining a failure, for the status ("Permission
  // denied (publickey).").
  std::string LastProblem() const;

  static constexpr int kMaxTries = 3;

 private:
  void Launch();
  void Note(const std::string& line);
  void CollectOutput();
  // ssh ended or could not start: retry or give up.
  void Ended(const std::string& why);

  SshTunnelConfig config_;
  Launcher launcher_;
  PortCheck port_check_;
  Clock clock_;
  std::unique_ptr<BackgroundProcess> process_;
  TunnelState state_ = TunnelState::kStopped;
  int failures_ = 0;  // In a row, since the last connection.
  std::optional<std::chrono::steady_clock::time_point> retry_at_;
  std::chrono::steady_clock::time_point connected_since_;
  std::string log_;
};

}  // namespace brouk

#endif  // BROUK_CORE_SSH_TUNNEL_H_
