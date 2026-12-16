#include "core/askpass.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "core/local_net.h"

namespace brouk {
namespace {

void SetVariable(std::string_view name_view, const char* value) {
  const std::string name(name_view);
#if defined(_WIN32)
  _putenv_s(name.c_str(), value);
#else
  setenv(name.c_str(), value, 1);
#endif
}

void ClearVariable(std::string_view name_view) {
  const std::string name(name_view);
#if defined(_WIN32)
  _putenv_s(name.c_str(), "");
#else
  unsetenv(name.c_str());
#endif
}

TEST(AskpassTest, EncodesAndDecodesQuestions) {
  AskpassQuestion question{AskpassServer::NewToken(),
                           "Enter passphrase for key '/home/me/.ssh/id':\t",
                           "confirm"};
  std::string line = EncodeAskpassQuestion(question);
  ASSERT_TRUE(line.ends_with("\n"));
  line.pop_back();
  std::optional<AskpassQuestion> decoded = DecodeAskpassQuestion(line);
  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded->token, question.token);
  EXPECT_EQ(decoded->prompt, question.prompt);
  EXPECT_TRUE(decoded->is_confirmation());
}

TEST(AskpassTest, RejectsBadQuestions) {
  const std::string token(32, 'a');
  for (const std::string& line : std::vector<std::string>{
           "", "BROUK-ASKPASS 2\t" + token + "\t\tYQ==",
           "BROUK-ASKPASS 1\tshort\t\tYQ==",
           "BROUK-ASKPASS 1\t" + token + "\tweird\tYQ==",
           "BROUK-ASKPASS 1\t" + token + "\t\t!!!",
           "BROUK-ASKPASS 1\t" + token + "\t\tYQ==\textra"}) {
    EXPECT_EQ(DecodeAskpassQuestion(line), std::nullopt) << line;
  }
  EXPECT_NE(DecodeAskpassQuestion("BROUK-ASKPASS 1\t" + token + "\t\tYQ=="),
            std::nullopt);
}

TEST(AskpassTest, TokensAreRandom) {
  const std::string a = AskpassServer::NewToken();
  EXPECT_EQ(a.size(), 32U);
  EXPECT_NE(a, AskpassServer::NewToken());
}

TEST(AskpassTest, ClientGetsTheAnswer) {
  std::mutex mutex;  // The handler runs on a server thread.
  std::string seen_prompt;
  std::string seen_token;
  bool seen_confirm = true;
  Result<std::unique_ptr<AskpassServer>> server = AskpassServer::Start(
      [&](const AskpassQuestion& question,
          std::function<void(std::optional<std::string>)> answer) {
        std::scoped_lock lock(mutex);
        seen_prompt = question.prompt;
        seen_token = question.token;
        seen_confirm = question.is_confirmation();
        // Answered later, from another thread, as the UI does.
        std::thread([answer] { answer("s3cret pass"); }).detach();
      });
  ASSERT_TRUE(server) << server.error().message;
  const std::string token = AskpassServer::NewToken();
  SetVariable(kAskpassSocketVariable,
              server.value()->socket_path().string().c_str());
  SetVariable(kAskpassTokenVariable, token.c_str());
  ClearVariable("SSH_ASKPASS_PROMPT");
  EXPECT_TRUE(IsAskpassInvocation(2));
  EXPECT_FALSE(IsAskpassInvocation(1));
  std::string out;
  EXPECT_EQ(RunAskpassClient("Password:", out), 0);
  EXPECT_EQ(out, "s3cret pass");
  std::scoped_lock lock(mutex);
  EXPECT_EQ(seen_prompt, "Password:");
  EXPECT_EQ(seen_token, token);
  EXPECT_FALSE(seen_confirm);
  ClearVariable(kAskpassSocketVariable);
  ClearVariable(kAskpassTokenVariable);
}

TEST(AskpassTest, CancelAndConfirmation) {
  std::mutex mutex;
  bool confirm = false;
  Result<std::unique_ptr<AskpassServer>> server = AskpassServer::Start(
      [&](const AskpassQuestion& question,
          std::function<void(std::optional<std::string>)> answer) {
        std::scoped_lock lock(mutex);
        confirm = question.is_confirmation();
        answer(std::nullopt);
      });
  ASSERT_TRUE(server);
  const std::string token = AskpassServer::NewToken();
  SetVariable(kAskpassSocketVariable,
              server.value()->socket_path().string().c_str());
  SetVariable(kAskpassTokenVariable, token.c_str());
  SetVariable("SSH_ASKPASS_PROMPT", "confirm");
  std::string out;
  EXPECT_EQ(RunAskpassClient("Are you sure?", out), 1);
  EXPECT_EQ(out, "");
  {
    std::scoped_lock lock(mutex);
    EXPECT_TRUE(confirm);
  }
  ClearVariable(kAskpassSocketVariable);
  ClearVariable(kAskpassTokenVariable);
  ClearVariable("SSH_ASKPASS_PROMPT");
}

TEST(AskpassTest, StoppingCancelsOpenQuestions) {
  std::mutex mutex;
  std::function<void(std::optional<std::string>)> kept;  // Guarded by mutex.
  Result<std::unique_ptr<AskpassServer>> server = AskpassServer::Start(
      [&](const AskpassQuestion& /*question*/,
          std::function<void(std::optional<std::string>)> answer) {
        std::scoped_lock lock(mutex);
        kept = std::move(answer);  // Never answered.
      });
  ASSERT_TRUE(server);
  const std::string token = AskpassServer::NewToken();
  SetVariable(kAskpassSocketVariable,
              server.value()->socket_path().string().c_str());
  SetVariable(kAskpassTokenVariable, token.c_str());
  int code = -1;
  std::thread client([&] {
    std::string out;
    code = RunAskpassClient("Password:", out);
  });
  auto asked = [&] {
    std::scoped_lock lock(mutex);
    return static_cast<bool>(kept);
  };
  while (!asked()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  server.value().reset();
  client.join();
  EXPECT_EQ(code, 1);
  std::scoped_lock lock(mutex);
  kept("too late");  // Safe after the server is gone.
  ClearVariable(kAskpassSocketVariable);
  ClearVariable(kAskpassTokenVariable);
}

TEST(AskpassTest, StartRemovesFoldersOfCrashedBrouks) {
  std::error_code error;
  const std::filesystem::path temp = std::filesystem::temp_directory_path();
  const std::filesystem::path stale = temp / "brouk-askpass-testStale";
  const std::filesystem::path other = temp / "brouk-askpass-testOther";
  std::filesystem::create_directories(stale);
  std::filesystem::create_directories(other);
  std::ofstream(stale / "s").put('x');  // Nothing listens.
  std::ofstream(other / "s").put('x');
  std::ofstream(other / "notes.txt").put('x');  // Not Brouk's layout.
  Result<std::unique_ptr<AskpassServer>> server = AskpassServer::Start(
      [](const AskpassQuestion&,
         std::function<void(std::optional<std::string>)> answer) {
        answer(std::nullopt);
      });
  ASSERT_TRUE(server);
  EXPECT_FALSE(std::filesystem::exists(stale));
  EXPECT_TRUE(std::filesystem::exists(other));
  // A running server's folder stays.
  Result<std::unique_ptr<AskpassServer>> second = AskpassServer::Start(
      [](const AskpassQuestion&,
         std::function<void(std::optional<std::string>)> answer) {
        answer(std::nullopt);
      });
  ASSERT_TRUE(second);
  // (Not filesystem::exists: it fails on Windows' socket files.)
  EXPECT_TRUE(ConnectLocalSocket(server.value()->socket_path()));
  std::filesystem::remove_all(other, error);
}

TEST(AskpassTest, ClientWithoutBroukFails) {
  ClearVariable(kAskpassSocketVariable);
  std::string out;
  EXPECT_EQ(RunAskpassClient("Password:", out), 1);
  EXPECT_FALSE(IsAskpassInvocation(2));
}

}  // namespace
}  // namespace brouk
