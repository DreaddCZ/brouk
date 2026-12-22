#include "core/ssh_tunnel.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "core/local_net.h"
#include "core/utf8_path.h"

namespace brouk {

namespace {

constexpr std::size_t kMaxLog = std::size_t{64} * 1024;

}  // namespace

std::vector<std::string> SshTunnelArguments(const SshTunnelConfig& config) {
  std::vector<std::string> args = {
      "-N",
      "-D",
      "127.0.0.1:" + std::to_string(config.local_port),
      "-o",
      "ExitOnForwardFailure=yes",
  };
  // ssh keeps the first value it gets: the user's come before the defaults.
  args.insert(args.end(), config.options.begin(), config.options.end());
  for (const char* option : {"ServerAliveInterval=30", "ServerAliveCountMax=3",
                             "ConnectTimeout=20"}) {
    args.emplace_back("-o");
    args.emplace_back(option);
  }
  if (config.port > 0) {
    args.emplace_back("-p");
    args.push_back(std::to_string(config.port));
  }
  args.emplace_back("--");
  args.push_back(config.host);
  return args;
}

std::vector<std::filesystem::path> SshCandidates() {
#if defined(_WIN32)
  // The OpenSSH client that comes with Windows 10 and later; then one
  // installed separately (winget's Microsoft.OpenSSH.Preview).
  std::vector<std::filesystem::path> candidates;
  if (const std::filesystem::path root = PathFromEnvironment("SystemRoot");
      !root.empty()) {
    candidates.push_back(root / "System32" / "OpenSSH" / "ssh.exe");
  }
  if (const std::filesystem::path programs =
          PathFromEnvironment("ProgramFiles");
      !programs.empty()) {
    candidates.push_back(programs / "OpenSSH" / "ssh.exe");
  }
  return candidates;
#else
  return {"/usr/bin/ssh", "/usr/local/bin/ssh", "/opt/homebrew/bin/ssh"};
#endif
}

SshTunnel::SshTunnel(SshTunnelConfig config,
                     Launcher launcher,
                     PortCheck port_check,
                     Clock clock)
    : config_(std::move(config)),
      launcher_(std::move(launcher)),
      port_check_(port_check ? std::move(port_check)
                             : PortCheck(IsLocalPortOpen)),
      clock_(clock ? std::move(clock)
                   : Clock([] { return std::chrono::steady_clock::now(); })) {}

SshTunnel::~SshTunnel() {
  Stop();
}

void SshTunnel::Start() {
  if (state_ == TunnelState::kConnecting || state_ == TunnelState::kConnected) {
    return;
  }
  failures_ = 0;
  retry_at_.reset();
  Launch();
}

void SshTunnel::Stop() {
  retry_at_.reset();
  if (process_) {
    process_->Stop();
    CollectOutput();
    process_.reset();
  }
  if (state_ != TunnelState::kStopped) {
    Note("Tunnel stopped.");
  }
  state_ = TunnelState::kStopped;
}

void SshTunnel::Launch() {
  ProcessRequest request;
  request.program = config_.ssh;
  request.arguments = SshTunnelArguments(config_);
  request.environment = config_.environment;
  Note("Starting ssh to " + config_.host + " (SOCKS proxy on 127.0.0.1:" +
       std::to_string(config_.local_port) + ")");
  Result<std::unique_ptr<BackgroundProcess>> process = launcher_(request);
  if (!process) {
    Note(process.error().message);
    process_.reset();
    state_ = TunnelState::kFailed;
    return;
  }
  process_ = std::move(process).value();
  state_ = TunnelState::kConnecting;
}

bool SshTunnel::Poll() {
  const TunnelState before = state_;
  if (process_) {
    CollectOutput();
    if (std::optional<int> code = process_->ExitCode()) {
      CollectOutput();
      process_.reset();
      Ended("ssh ended with code " + std::to_string(*code) + ".");
    } else if (state_ == TunnelState::kConnecting &&
               port_check_(config_.local_port)) {
      state_ = TunnelState::kConnected;
      failures_ = 0;
      connected_since_ = clock_();
      Note("Connected.");
    }
  } else if (retry_at_ && clock_() >= *retry_at_) {
    retry_at_.reset();
    Launch();
  }
  return state_ != before;
}

void SshTunnel::Ended(const std::string& why) {
  Note(why);
  ++failures_;
  if (failures_ >= kMaxTries) {
    Note("Gave up after " + std::to_string(kMaxTries) + " tries.");
    state_ = TunnelState::kFailed;
    retry_at_.reset();
    return;
  }
  // 1, 2, 4 s.
  const auto delay = std::chrono::seconds(1LL << (failures_ - 1));
  retry_at_ = clock_() + delay;
  state_ = TunnelState::kConnecting;
}

void SshTunnel::CollectOutput() {
  if (process_) {
    std::string output = process_->TakeOutput();
    if (!output.empty()) {
      log_ += output;
      if (log_.back() != '\n') {
        log_ += '\n';
      }
    }
  }
  if (log_.size() > kMaxLog) {
    log_.erase(0, log_.size() - kMaxLog);
  }
}

void SshTunnel::Note(const std::string& line) {
  log_ += "[Brouk] " + line + "\n";
  CollectOutput();
}

std::string SshTunnel::LastProblem() const {
  // The last line ssh printed itself, if any.
  std::vector<std::string> lines;
  std::size_t begin = 0;
  while (begin < log_.size()) {
    std::size_t end = log_.find('\n', begin);
    if (end == std::string::npos) {
      end = log_.size();
    }
    std::string line = log_.substr(begin, end - begin);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    lines.push_back(std::move(line));
    begin = end + 1;
  }
  for (const std::string& line : std::views::reverse(lines)) {
    if (!line.empty() && !line.starts_with("[Brouk] ")) {
      return line;
    }
  }
  return {};
}

}  // namespace brouk
