#include "core/local_net.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <thread>

namespace brouk {
namespace {

TEST(LocalNetTest, FreePortIsClosed) {
  std::optional<int> port = FindFreeLocalPort();
  ASSERT_TRUE(port.has_value());
  EXPECT_GT(*port, 0);
  EXPECT_FALSE(IsLocalPortOpen(*port));
  EXPECT_FALSE(IsLocalPortOpen(0));
  EXPECT_FALSE(IsLocalPortOpen(70000));
}

TEST(LocalNetTest, PrivateFolderAndSocket) {
  Result<std::filesystem::path> folder = MakePrivateFolder("brouk-test");
  ASSERT_TRUE(folder) << folder.error().message;
#if !defined(_WIN32)
  const auto permissions =
      std::filesystem::status(folder.value()).permissions();
  EXPECT_EQ(permissions & std::filesystem::perms::all,
            std::filesystem::perms::owner_all);
#endif
  const std::filesystem::path path = folder.value() / "s";
  Result<std::unique_ptr<LocalSocketServer>> server = ListenLocalSocket(path);
  ASSERT_TRUE(server) << server.error().message;
  EXPECT_EQ(server.value()->Accept(10), nullptr);

  std::thread client([&] {
    Result<std::unique_ptr<LocalConnection>> connection =
        ConnectLocalSocket(path);
    ASSERT_TRUE(connection);
    EXPECT_TRUE(connection.value()->Write("hello\nsecond"));
    EXPECT_EQ(connection.value()->ReadLine(100, 5000), "back");
  });
  std::unique_ptr<LocalConnection> accepted = server.value()->Accept(5000);
  ASSERT_NE(accepted, nullptr);
  EXPECT_EQ(accepted->ReadLine(100, 5000), "hello");
  EXPECT_TRUE(accepted->Write("back\n"));
  client.join();
  // The rest without a newline, then the other end closed.
  EXPECT_EQ(accepted->ReadLine(100, 1000), std::nullopt);
  server.value().reset();
  EXPECT_FALSE(std::filesystem::exists(path));
  std::error_code ignored;
  std::filesystem::remove_all(folder.value(), ignored);
}

TEST(LocalNetTest, LongLinesAreRefused) {
  Result<std::filesystem::path> folder = MakePrivateFolder("brouk-test");
  ASSERT_TRUE(folder);
  const std::filesystem::path path = folder.value() / "s";
  Result<std::unique_ptr<LocalSocketServer>> server = ListenLocalSocket(path);
  ASSERT_TRUE(server);
  std::thread client([&] {
    Result<std::unique_ptr<LocalConnection>> connection =
        ConnectLocalSocket(path);
    ASSERT_TRUE(connection);
    connection.value()->Write(std::string(10000, 'x'));
  });
  std::unique_ptr<LocalConnection> accepted = server.value()->Accept(5000);
  ASSERT_NE(accepted, nullptr);
  EXPECT_EQ(accepted->ReadLine(100, 5000), std::nullopt);
  client.join();
  server.value().reset();
  std::error_code ignored;
  std::filesystem::remove_all(folder.value(), ignored);
}

TEST(LocalNetTest, ConnectingToNothingFails) {
  EXPECT_FALSE(ConnectLocalSocket("/nonexistent/brouk/s"));
}

}  // namespace
}  // namespace brouk
