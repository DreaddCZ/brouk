#include "cef/profile_tunnels.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "cef/function_task.h"
#include "core/local_net.h"
#include "core/log.h"
#include "core/utf8_path.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_helpers.h"

namespace brouk {

namespace {

constexpr int kPollMs = 500;
// A profile's last tab may close and another open at once (a tab moved to
// a new window); "when unused" waits this long before stopping.
constexpr auto kUnusedGrace = std::chrono::seconds(3);

bool IsRunning(TunnelState state) {
  return state == TunnelState::kConnecting || state == TunnelState::kConnected;
}

// The parts of the config that need a new ssh when they change.
bool SameConnection(const SshTunnelConfig& a, const SshTunnelConfig& b) {
  return a.ssh == b.ssh && a.host == b.host && a.port == b.port &&
         a.options == b.options;
}

}  // namespace

ProfileTunnels::ProfileTunnels(ProfileTunnelsDelegate& delegate,
                               std::filesystem::path askpass_program)
    : delegate_(delegate), askpass_program_(std::move(askpass_program)) {}

ProfileTunnels::~ProfileTunnels() {
  StopAll();
}

std::filesystem::path ProfileTunnels::FindSsh(
    const std::string& setting) const {
  if (!setting.empty()) {
    return PathFromUtf8(setting);
  }
  std::error_code error;
  for (const std::filesystem::path& candidate : SshCandidates()) {
    if (std::filesystem::is_regular_file(candidate, error)) {
      return candidate;
    }
  }
  // Not found: starting it fails, and the log says so.
  return SshCandidates().empty() ? std::filesystem::path("ssh")
                                 : SshCandidates().front();
}

SshTunnelConfig ProfileTunnels::MakeConfig(const ProfileProxySettings& settings,
                                           const std::string& ssh_path,
                                           int local_port,
                                           const std::string& token) const {
  SshTunnelConfig config;
  config.ssh = FindSsh(ssh_path);
  config.host = settings.ssh_host;
  config.port = settings.ssh_port;
  config.options = settings.ssh_options;
  config.local_port = local_port;
  config.environment = {
      {"SSH_ASKPASS", PathToUtf8(askpass_program_)},
      // OpenSSH 8.4 and later: always ask through the program, never on a
      // terminal (Brouk has none).
      {"SSH_ASKPASS_REQUIRE", "force"},
      {std::string(kAskpassTokenVariable), token},
  };
  if (askpass_) {
    config.environment.emplace_back(std::string(kAskpassSocketVariable),
                                    PathToUtf8(askpass_->socket_path()));
  }
#if defined(_WIN32)
  // Older OpenSSH (Windows' 8.1) uses SSH_ASKPASS only with a DISPLAY.
  if (std::getenv("DISPLAY") == nullptr) {
    config.environment.emplace_back("DISPLAY", "brouk");
  }
#endif
  return config;
}

bool ProfileTunnels::EnsureAskpassServer() {
  if (askpass_) {
    return true;
  }
  std::weak_ptr<int> alive = alive_;
  Result<std::unique_ptr<AskpassServer>> server = AskpassServer::Start(
      [this, alive](const AskpassQuestion& question,
                    std::function<void(std::optional<std::string>)> answer) {
        // A server thread: over to the UI thread.
        CefPostTask(TID_UI, new FunctionTask([this, alive, question,
                                              answer = std::move(answer)] {
                      if (alive.expired()) {
                        answer(std::nullopt);
                        return;
                      }
                      OnQuestion(question, answer);
                    }));
      });
  if (!server) {
    LogWarning() << "SSH tunnel: questions from ssh cannot be asked: "
                 << server.error().message;
    return false;
  }
  askpass_ = std::move(server).value();
  return true;
}

void ProfileTunnels::OnQuestion(
    const AskpassQuestion& question,
    std::function<void(std::optional<std::string>)> answer) {
  CEF_REQUIRE_UI_THREAD();
  for (auto& [profile, entry] : tunnels_) {
    if (entry.token == question.token &&
        entry.tunnel->state() == TunnelState::kConnecting) {
      delegate_.AskTunnelQuestion(profile, entry.settings.ssh_host, question,
                                  std::move(answer));
      return;
    }
  }
  answer(std::nullopt);  // No such tunnel (any more).
}

std::optional<int> ProfileTunnels::Update(const ProfileId& profile,
                                          const ProfileProxySettings& settings,
                                          const std::string& ssh_path,
                                          bool in_use) {
  CEF_REQUIRE_UI_THREAD();
  if (settings.mode != ProxyMode::kSsh || settings.ssh_host.empty()) {
    Remove(profile);
    return std::nullopt;
  }
  auto it = tunnels_.find(profile);
  if (it == tunnels_.end()) {
    std::optional<int> port = FindFreeLocalPort();
    if (!port) {
      LogWarning() << "SSH tunnel: no free local port.";
      return std::nullopt;
    }
    Entry entry;
    entry.token = AskpassServer::NewToken();
    entry.settings = settings;
    entry.last_used = std::chrono::steady_clock::now();
    entry.tunnel = std::make_unique<SshTunnel>(
        MakeConfig(settings, ssh_path, *port, entry.token));
    it = tunnels_.emplace(profile, std::move(entry)).first;
  } else {
    Entry& entry = it->second;
    SshTunnelConfig config = MakeConfig(
        settings, ssh_path, entry.tunnel->config().local_port, entry.token);
    entry.settings = settings;
    if (!SameConnection(config, entry.tunnel->config())) {
      const bool was_running = IsRunning(entry.tunnel->state());
      entry.tunnel = std::make_unique<SshTunnel>(std::move(config));
      entry.user_stopped = false;  // New settings: try them.
      if (was_running) {
        StartTunnel(profile, entry);
      }
    }
  }
  Entry& entry = it->second;
  if (in_use) {
    entry.last_used = std::chrono::steady_clock::now();
    if (entry.tunnel->state() == TunnelState::kStopped && !entry.user_stopped) {
      StartTunnel(profile, entry);
    }
  }
  SchedulePoll();
  return entry.tunnel->config().local_port;
}

void ProfileTunnels::Remove(const ProfileId& profile) {
  auto it = tunnels_.find(profile);
  if (it != tunnels_.end()) {
    it->second.tunnel->Stop();
    tunnels_.erase(it);
  }
}

void ProfileTunnels::StartTunnel(const ProfileId& profile, Entry& entry) {
  const bool had_server = askpass_ != nullptr;
  EnsureAskpassServer();
  SshTunnelConfig config = entry.tunnel->config();
  bool rebuild = !had_server && askpass_ != nullptr;
  // Another program took the port meanwhile: a new one (the delegate then
  // applies it to the profile).
  if (IsLocalPortOpen(config.local_port)) {
    if (std::optional<int> port = FindFreeLocalPort()) {
      LogInfo() << "SSH tunnel: port " << config.local_port
                << " is taken, using " << *port << ".";
      config.local_port = *port;
      rebuild = true;
    }
  }
  if (rebuild) {
    SshTunnelConfig fresh =
        MakeConfig(entry.settings, "", config.local_port, entry.token);
    fresh.ssh = config.ssh;  // Keep the program found from the setting.
    entry.tunnel = std::make_unique<SshTunnel>(std::move(fresh));
  }
  entry.user_stopped = false;
  entry.tunnel->Start();
  (void)profile;
  SchedulePoll();
}

void ProfileTunnels::Connect(const ProfileId& profile) {
  CEF_REQUIRE_UI_THREAD();
  auto it = tunnels_.find(profile);
  if (it == tunnels_.end() || IsRunning(it->second.tunnel->state())) {
    return;
  }
  it->second.last_used = std::chrono::steady_clock::now();
  StartTunnel(profile, it->second);
  delegate_.TunnelChanged(profile);
}

void ProfileTunnels::Disconnect(const ProfileId& profile) {
  CEF_REQUIRE_UI_THREAD();
  auto it = tunnels_.find(profile);
  if (it == tunnels_.end()) {
    return;
  }
  it->second.user_stopped = true;
  it->second.tunnel->Stop();
  delegate_.TunnelChanged(profile);
}

void ProfileTunnels::Reconnect(const ProfileId& profile) {
  CEF_REQUIRE_UI_THREAD();
  auto it = tunnels_.find(profile);
  if (it == tunnels_.end()) {
    return;
  }
  it->second.tunnel->Stop();
  it->second.last_used = std::chrono::steady_clock::now();
  StartTunnel(profile, it->second);
  delegate_.TunnelChanged(profile);
}

std::optional<ProfileTunnels::Status> ProfileTunnels::StatusOf(
    const ProfileId& profile) const {
  auto it = tunnels_.find(profile);
  if (it == tunnels_.end()) {
    return std::nullopt;
  }
  const SshTunnel& tunnel = *it->second.tunnel;
  Status status;
  status.state = tunnel.state();
  status.host = it->second.settings.ssh_host;
  status.connected_since = tunnel.connected_since();
  if (status.state == TunnelState::kFailed ||
      status.state == TunnelState::kConnecting) {
    status.problem = tunnel.LastProblem();
  }
  return status;
}

std::string ProfileTunnels::LogOf(const ProfileId& profile) const {
  auto it = tunnels_.find(profile);
  return it == tunnels_.end() ? std::string() : it->second.tunnel->log();
}

std::string ProfileTunnels::Describe(const Status& status) {
  std::string text = "SSH tunnel to " + status.host + ": ";
  switch (status.state) {
    case TunnelState::kStopped:
      return text + "disconnected";
    case TunnelState::kConnecting:
      return text + "connecting…";
    case TunnelState::kConnected: {
      const auto minutes =
          std::chrono::duration_cast<std::chrono::minutes>(
              std::chrono::steady_clock::now() - status.connected_since)
              .count();
      return text + "connected" +
             (minutes < 1 ? std::string(" just now")
                          : " for " + std::to_string(minutes) + " min");
    }
    case TunnelState::kFailed:
      return text + "failed" +
             (status.problem.empty() ? std::string()
                                     : " (" + status.problem + ")");
  }
  return text;
}

void ProfileTunnels::StopAll() {
  for (auto& [profile, entry] : tunnels_) {
    entry.tunnel->Stop();
  }
  askpass_.reset();
}

void ProfileTunnels::SchedulePoll() {
  if (poll_scheduled_ || tunnels_.empty()) {
    return;
  }
  poll_scheduled_ = true;
  std::weak_ptr<int> alive = alive_;
  CefPostDelayedTask(TID_UI, new FunctionTask([this, alive] {
                       if (!alive.expired()) {
                         poll_scheduled_ = false;
                         Poll();
                       }
                     }),
                     kPollMs);
}

void ProfileTunnels::Poll() {
  CEF_REQUIRE_UI_THREAD();
  const auto now = std::chrono::steady_clock::now();
  std::vector<ProfileId> changed;
  for (auto& [profile, entry] : tunnels_) {
    const int port_before = entry.tunnel->config().local_port;
    bool did_change = entry.tunnel->Poll();
    const bool has_tabs = delegate_.ProfileHasTabs(profile);
    if (has_tabs) {
      entry.last_used = now;
    }
    const TunnelState state = entry.tunnel->state();
    if (IsRunning(state) && !has_tabs) {
      const auto unused = now - entry.last_used;
      const bool stop =
          (entry.settings.ssh_stop == SshStop::kWhenUnused &&
           unused >= kUnusedGrace) ||
          (entry.settings.ssh_stop == SshStop::kIdle &&
           unused >= std::chrono::minutes(entry.settings.ssh_idle_minutes));
      if (stop) {
        entry.tunnel->Stop();
        did_change = true;
      }
    } else if (state == TunnelState::kStopped && has_tabs &&
               !entry.user_stopped) {
      StartTunnel(profile, entry);
      did_change = true;
    }
    if (did_change || entry.tunnel->config().local_port != port_before) {
      changed.push_back(profile);
    }
  }
  // After the loop: the delegate may call Update().
  for (const ProfileId& profile : changed) {
    delegate_.TunnelChanged(profile);
  }
  SchedulePoll();
}

}  // namespace brouk
