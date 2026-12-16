#ifndef BROUK_CEF_PROFILE_TUNNELS_H_
#define BROUK_CEF_PROFILE_TUNNELS_H_

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "core/askpass.h"
#include "core/profile_id.h"
#include "core/proxy_settings.h"
#include "core/ssh_tunnel.h"

namespace brouk {

// What the SSH tunnels need from the platform UI (017). UI thread.
class ProfileTunnelsDelegate {
 public:
  virtual ~ProfileTunnelsDelegate() = default;
  // Whether the profile has a tab open in any window.
  virtual bool ProfileHasTabs(const ProfileId& profile) = 0;
  // A tunnel's state or port changed: apply the profile's network settings
  // again (the port may be new), redraw its group label, and when it is
  // connected, reload the profile's tabs whose page failed to load.
  virtual void TunnelChanged(const ProfileId& profile) = 0;
  // ssh asks something while connecting (a passphrase, a password, a code,
  // or a yes/no question about an unknown host key). Show it in a dialog
  // and call `answer` once: the text, or nullopt for Cancel.
  virtual void AskTunnelQuestion(
      const ProfileId& profile,
      const std::string& host,
      const AskpassQuestion& question,
      std::function<void(std::optional<std::string>)> answer) = 0;
};

// The SSH tunnels of all profiles that use one: each tunnel is `ssh -D` on
// a port of 127.0.0.1 that the profile's request context uses as its SOCKS
// proxy. A tunnel starts when its profile first needs the network and again
// whenever the profile has tabs, until the user disconnects it; it stops
// as the profile's settings say (last tab closed, idle minutes, quit). UI
// thread.
class ProfileTunnels {
 public:
  // `askpass_program`: Brouk's own executable, which answers ssh's questions
  // (see core/askpass.h).
  ProfileTunnels(ProfileTunnelsDelegate& delegate,
                 std::filesystem::path askpass_program);
  ~ProfileTunnels();
  ProfileTunnels(const ProfileTunnels&) = delete;
  ProfileTunnels& operator=(const ProfileTunnels&) = delete;

  // The profile's settings were (re)read. For an SSH tunnel profile:
  // creates or updates its tunnel, starts it if `in_use` (the profile is
  // about to load something), and returns the local port its requests must
  // use. For any other mode: stops and forgets the tunnel; nullopt.
  // `ssh_path`: the global setting (empty: found automatically).
  std::optional<int> Update(const ProfileId& profile,
                            const ProfileProxySettings& settings,
                            const std::string& ssh_path,
                            bool in_use);
  // Forgets a deleted profile's tunnel.
  void Remove(const ProfileId& profile);

  // By hand, from the group's menu.
  void Connect(const ProfileId& profile);
  void Disconnect(const ProfileId& profile);
  void Reconnect(const ProfileId& profile);

  struct Status {
    TunnelState state = TunnelState::kStopped;
    std::string host;
    std::chrono::steady_clock::time_point connected_since;
    std::string problem;  // The last line of ssh's output, when it failed.
  };
  // nullopt when the profile has no SSH tunnel.
  std::optional<Status> StatusOf(const ProfileId& profile) const;
  // The tunnel's log (ssh's output and Brouk's notes); never secrets.
  std::string LogOf(const ProfileId& profile) const;
  // "SSH tunnel to jump.example.com: connected for 5 min", for tooltips.
  static std::string Describe(const Status& status);

  // Stops every tunnel (Brouk quits).
  void StopAll();

 private:
  struct Entry {
    std::unique_ptr<SshTunnel> tunnel;
    ProfileProxySettings settings;
    std::string token;  // Identifies the tunnel's askpass questions.
    bool user_stopped = false;
    // When the profile last had tabs (for "idle" stopping).
    std::chrono::steady_clock::time_point last_used;
  };

  std::filesystem::path FindSsh(const std::string& setting) const;
  SshTunnelConfig MakeConfig(const ProfileProxySettings& settings,
                             const std::string& ssh_path,
                             int local_port,
                             const std::string& token) const;
  bool EnsureAskpassServer();
  void OnQuestion(const AskpassQuestion& question,
                  std::function<void(std::optional<std::string>)> answer);
  void StartTunnel(const ProfileId& profile, Entry& entry);
  void SchedulePoll();
  void Poll();

  ProfileTunnelsDelegate& delegate_;
  const std::filesystem::path askpass_program_;
  std::map<ProfileId, Entry> tunnels_;
  std::unique_ptr<AskpassServer> askpass_;
  bool poll_scheduled_ = false;
  // Expires with this object: tasks posted earlier check it.
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace brouk

#endif  // BROUK_CEF_PROFILE_TUNNELS_H_
