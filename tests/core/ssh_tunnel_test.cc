#include "core/ssh_tunnel.h"

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace brouk {
namespace {

// A background program the test controls.
struct FakeState {
  std::optional<int> exit_code;
  std::string output;
  bool stopped = false;
};

class FakeProcess : public BackgroundProcess {
 public:
  explicit FakeProcess(std::shared_ptr<FakeState> state)
      : state_(std::move(state)) {}
  std::optional<int> ExitCode() override { return state_->exit_code; }
  std::string TakeOutput() override {
    return std::exchange(state_->output, std::string());
  }
  void Stop() override {
    state_->stopped = true;
    if (!state_->exit_code) {
      state_->exit_code = -1;
    }
  }

 private:
  std::shared_ptr<FakeState> state_;
};

class SshTunnelTest : public testing::Test {
 protected:
  SshTunnelConfig Config() {
    SshTunnelConfig config;
    config.ssh = "/usr/bin/ssh";
    config.host = "me@jump.example.com";
    config.local_port = 50123;
    return config;
  }

  std::unique_ptr<SshTunnel> Make() {
    return std::make_unique<SshTunnel>(
        Config(),
        [this](const ProcessRequest& request)
            -> Result<std::unique_ptr<BackgroundProcess>> {
          requests.push_back(request);
          if (fail_launch) {
            return Error{"Could not run /usr/bin/ssh: not found"};
          }
          processes.push_back(std::make_shared<FakeState>());
          return std::unique_ptr<BackgroundProcess>(
              std::make_unique<FakeProcess>(processes.back()));
        },
        [this](int port) { return port == 50123 && port_open; },
        [this] { return now; });
  }

  std::vector<ProcessRequest> requests;
  std::vector<std::shared_ptr<FakeState>> processes;
  bool port_open = false;
  bool fail_launch = false;
  std::chrono::steady_clock::time_point now{};
};

TEST_F(SshTunnelTest, Arguments) {
  SshTunnelConfig config = Config();
  config.port = 2222;
  config.options = {"-i", "~/.ssh/client_a"};
  EXPECT_EQ(SshTunnelArguments(config),
            (std::vector<std::string>{
                "-N", "-D", "127.0.0.1:50123", "-o", "ExitOnForwardFailure=yes",
                "-i", "~/.ssh/client_a", "-o", "ServerAliveInterval=30", "-o",
                "ServerAliveCountMax=3", "-o", "ConnectTimeout=20", "-p",
                "2222", "--", "me@jump.example.com"}));
}

// ssh keeps the first value given for an option.
TEST_F(SshTunnelTest, UserOptionsComeBeforeTheDefaults) {
  SshTunnelConfig config = Config();
  config.options = {"-o", "ServerAliveInterval=77"};
  const std::vector<std::string> args = SshTunnelArguments(config);
  const auto user = std::ranges::find(args, "ServerAliveInterval=77");
  const auto standard = std::ranges::find(args, "ServerAliveInterval=30");
  ASSERT_NE(user, args.end());
  EXPECT_LT(user - args.begin(), standard - args.begin());
}

TEST_F(SshTunnelTest, ConnectsWhenThePortOpens) {
  std::unique_ptr<SshTunnel> tunnel = Make();
  EXPECT_EQ(tunnel->state(), TunnelState::kStopped);
  tunnel->Start();
  EXPECT_EQ(tunnel->state(), TunnelState::kConnecting);
  ASSERT_EQ(requests.size(), 1U);
  EXPECT_EQ(requests[0].program, "/usr/bin/ssh");
  EXPECT_FALSE(tunnel->Poll());
  port_open = true;
  now += std::chrono::seconds(3);
  EXPECT_TRUE(tunnel->Poll());
  EXPECT_EQ(tunnel->state(), TunnelState::kConnected);
  EXPECT_EQ(tunnel->connected_since(), now);
  tunnel->Start();  // Already running: nothing new.
  EXPECT_EQ(requests.size(), 1U);
}

TEST_F(SshTunnelTest, RetriesThreeTimesThenFails) {
  std::unique_ptr<SshTunnel> tunnel = Make();
  tunnel->Start();
  processes[0]->output =
      "ssh: connect to host jump.example.com port 22: "
      "Connection refused\n";
  processes[0]->exit_code = 255;
  EXPECT_FALSE(tunnel->Poll());  // Still "connecting": a retry is due.
  EXPECT_EQ(tunnel->state(), TunnelState::kConnecting);
  now += std::chrono::milliseconds(500);
  tunnel->Poll();
  EXPECT_EQ(requests.size(), 1U);  // Not yet: 1 s.
  now += std::chrono::milliseconds(600);
  tunnel->Poll();
  ASSERT_EQ(requests.size(), 2U);
  processes[1]->exit_code = 255;
  tunnel->Poll();
  now += std::chrono::seconds(2);
  tunnel->Poll();
  ASSERT_EQ(requests.size(), 3U);
  processes[2]->exit_code = 255;
  EXPECT_TRUE(tunnel->Poll());
  EXPECT_EQ(tunnel->state(), TunnelState::kFailed);
  now += std::chrono::seconds(60);
  tunnel->Poll();
  EXPECT_EQ(requests.size(), 3U);
  EXPECT_EQ(tunnel->LastProblem(),
            "ssh: connect to host jump.example.com port 22: Connection "
            "refused");
  EXPECT_NE(tunnel->log().find("Gave up after 3 tries."), std::string::npos);
  // Connecting by hand starts fresh.
  tunnel->Start();
  EXPECT_EQ(requests.size(), 4U);
  EXPECT_EQ(tunnel->state(), TunnelState::kConnecting);
}

TEST_F(SshTunnelTest, ADropAfterConnectingIsRetried) {
  std::unique_ptr<SshTunnel> tunnel = Make();
  tunnel->Start();
  port_open = true;
  tunnel->Poll();
  ASSERT_EQ(tunnel->state(), TunnelState::kConnected);
  port_open = false;
  processes[0]->exit_code = 255;  // Killed, or the network dropped.
  EXPECT_TRUE(tunnel->Poll());
  EXPECT_EQ(tunnel->state(), TunnelState::kConnecting);
  now += std::chrono::seconds(1);
  tunnel->Poll();
  ASSERT_EQ(requests.size(), 2U);
  port_open = true;
  tunnel->Poll();
  EXPECT_EQ(tunnel->state(), TunnelState::kConnected);
  // Connected again: a later drop has 3 tries again.
  for (int i = 0; i < 2; ++i) {
    processes.back()->exit_code = 255;
    port_open = false;
    tunnel->Poll();
    now += std::chrono::seconds(10);
    tunnel->Poll();
  }
  EXPECT_EQ(tunnel->state(), TunnelState::kConnecting);
}

TEST_F(SshTunnelTest, StopEndsSshAndRetries) {
  std::unique_ptr<SshTunnel> tunnel = Make();
  tunnel->Start();
  tunnel->Stop();
  EXPECT_TRUE(processes[0]->stopped);
  EXPECT_EQ(tunnel->state(), TunnelState::kStopped);
  now += std::chrono::seconds(10);
  tunnel->Poll();
  EXPECT_EQ(requests.size(), 1U);
}

TEST_F(SshTunnelTest, DestroyingStopsSsh) {
  std::unique_ptr<SshTunnel> tunnel = Make();
  tunnel->Start();
  std::shared_ptr<FakeState> state = processes[0];
  tunnel.reset();
  EXPECT_TRUE(state->stopped);
}

TEST_F(SshTunnelTest, MissingSshFails) {
  fail_launch = true;
  std::unique_ptr<SshTunnel> tunnel = Make();
  tunnel->Start();
  EXPECT_EQ(tunnel->state(), TunnelState::kFailed);
  EXPECT_NE(tunnel->log().find("not found"), std::string::npos);
}

}  // namespace
}  // namespace brouk
