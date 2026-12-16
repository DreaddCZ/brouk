#include "core/askpass.h"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "core/crypto.h"

namespace brouk {

namespace {

constexpr std::string_view kMagic = "BROUK-ASKPASS 1";
constexpr std::size_t kMaxLine = std::size_t{16} * 1024;

std::vector<std::string_view> SplitTabs(std::string_view line) {
  std::vector<std::string_view> parts;
  std::size_t start = 0;
  while (true) {
    const std::size_t tab = line.find('\t', start);
    parts.push_back(line.substr(start, tab - start));
    if (tab == std::string_view::npos) {
      return parts;
    }
    start = tab + 1;
  }
}

std::string Hex(std::string_view bytes) {
  constexpr std::string_view kHex = "0123456789abcdef";
  std::string out;
  for (unsigned char c : bytes) {
    out += kHex[c >> 4U];
    out += kHex[c & 0xFU];
  }
  return out;
}

bool IsToken(std::string_view text) {
  return text.size() == 32 &&
         text.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

// One open question: the answer, once given.
struct PendingAnswer {
  std::mutex mutex;
  std::condition_variable answered;
  bool done = false;                  // Guarded by mutex.
  std::optional<std::string> answer;  // Guarded by mutex; wiped after use.
};

}  // namespace

bool IsAskpassInvocation(int argc) {
  const char* socket = std::getenv(std::string(kAskpassSocketVariable).c_str());
  return argc == 2 && socket != nullptr && *socket != '\0';
}

std::string EncodeAskpassQuestion(const AskpassQuestion& question) {
  return std::string(kMagic) + "\t" + question.token + "\t" + question.kind +
         "\t" + Base64Encode(question.prompt) + "\n";
}

std::optional<AskpassQuestion> DecodeAskpassQuestion(std::string_view line) {
  const std::vector<std::string_view> parts = SplitTabs(line);
  if (parts.size() != 4 || parts[0] != kMagic || !IsToken(parts[1]) ||
      (parts[2] != "" && parts[2] != "confirm" && parts[2] != "none")) {
    return std::nullopt;
  }
  std::optional<std::string> prompt = Base64Decode(parts[3]);
  if (!prompt || prompt->size() > 4096) {
    return std::nullopt;
  }
  return AskpassQuestion{std::string(parts[1]), std::move(*prompt),
                         parts[2] == "confirm" ? "confirm" : ""};
}

int RunAskpassClient(std::string_view prompt, std::string& out) {
  const char* socket = std::getenv(std::string(kAskpassSocketVariable).c_str());
  const char* token = std::getenv(std::string(kAskpassTokenVariable).c_str());
  const char* kind = std::getenv("SSH_ASKPASS_PROMPT");
  if (socket == nullptr || token == nullptr) {
    return 1;
  }
  Result<std::unique_ptr<LocalConnection>> connection =
      ConnectLocalSocket(std::filesystem::path(socket));
  if (!connection) {
    return 1;
  }
  AskpassQuestion question{
      token, std::string(prompt),
      kind != nullptr && std::string_view(kind) == "confirm" ? "confirm" : ""};
  if (!connection.value()->Write(EncodeAskpassQuestion(question))) {
    return 1;
  }
  // The user may take their time.
  std::optional<std::string> reply =
      connection.value()->ReadLine(kMaxLine, /*timeout_ms=*/-1);
  if (!reply || !reply->starts_with("OK\t")) {
    return 1;
  }
  std::optional<std::string> answer =
      Base64Decode(std::string_view(*reply).substr(3));
  Wipe(*reply);
  if (!answer) {
    return 1;
  }
  out = std::move(*answer);
  return 0;
}

void AskpassServer::RemoveStaleFolders(const std::filesystem::path& temp) {
  std::error_code error;
  std::filesystem::directory_iterator it(temp, error);
  if (error) {
    return;
  }
  for (const std::filesystem::directory_entry& entry : it) {
    const std::string name = entry.path().filename().string();
    if (!name.starts_with(std::string(kFolderPrefix) + "-") ||
        entry.is_symlink(error) || !entry.is_directory(error)) {
      continue;
    }
    // Only Brouk's own layout: the socket and nothing else.
    bool only_socket = true;
    for (const std::filesystem::directory_entry& inner :
         std::filesystem::directory_iterator(entry.path(), error)) {
      only_socket = only_socket && inner.path().filename() == "s";
    }
    if (error || !only_socket) {
      continue;
    }
    // A running Brouk answers; a folder of one that crashed does not.
    if (!ConnectLocalSocket(entry.path() / "s")) {
      std::filesystem::remove_all(entry.path(), error);
    }
  }
}

Result<std::unique_ptr<AskpassServer>> AskpassServer::Start(
    AskpassHandler handler) {
  std::error_code temp_error;
  const std::filesystem::path temp =
      std::filesystem::temp_directory_path(temp_error);
  if (!temp_error) {
    RemoveStaleFolders(temp);
  }
  Result<std::filesystem::path> folder = MakePrivateFolder(kFolderPrefix);
  if (!folder) {
    return folder.error();
  }
  Result<std::unique_ptr<LocalSocketServer>> socket =
      ListenLocalSocket(folder.value() / "s");
  if (!socket) {
    std::error_code ignored;
    std::filesystem::remove_all(folder.value(), ignored);
    return socket.error();
  }
  return std::make_unique<AskpassServer>(Key{}, std::move(folder).value(),
                                         std::move(socket).value(),
                                         std::move(handler));
}

AskpassServer::AskpassServer(Key /*key*/,
                             std::filesystem::path folder,
                             std::unique_ptr<LocalSocketServer> socket,
                             AskpassHandler handler)
    : folder_(std::move(folder)),
      socket_path_(folder_ / "s"),
      socket_(std::move(socket)),
      handler_(std::move(handler)) {
  accept_thread_ = std::thread([this] { AcceptLoop(); });
}

AskpassServer::~AskpassServer() {
  std::vector<std::thread> connections;
  {
    std::scoped_lock lock(mutex_);
    stopping_ = true;
  }
  accept_thread_.join();
  {
    std::scoped_lock lock(mutex_);
    connections.swap(connections_);
  }
  for (std::thread& connection : connections) {
    connection.join();
  }
  socket_.reset();
  std::error_code ignored;
  std::filesystem::remove_all(folder_, ignored);
}

std::string AskpassServer::NewToken() {
  return Hex(RandomBytes(16));
}

void AskpassServer::AcceptLoop() {
  while (true) {
    {
      std::scoped_lock lock(mutex_);
      if (stopping_) {
        return;
      }
    }
    std::unique_ptr<LocalConnection> connection = socket_->Accept(200);
    if (!connection) {
      continue;
    }
    std::shared_ptr<LocalConnection> shared = std::move(connection);
    std::scoped_lock lock(mutex_);
    if (stopping_) {
      return;
    }
    connections_.emplace_back([this, shared] { Serve(shared); });
  }
}

void AskpassServer::Serve(const std::shared_ptr<LocalConnection>& connection) {
  std::optional<std::string> line =
      connection->ReadLine(kMaxLine, /*timeout_ms=*/5000);
  std::optional<AskpassQuestion> question =
      line ? DecodeAskpassQuestion(*line) : std::nullopt;
  if (!question) {
    connection->Write("CANCEL\n");
    return;
  }
  auto pending = std::make_shared<PendingAnswer>();
  handler_(*question, [pending](std::optional<std::string> answer) {
    {
      std::scoped_lock lock(pending->mutex);
      if (pending->done) {
        if (answer) {
          Wipe(*answer);
        }
        return;
      }
      pending->done = true;
      pending->answer = std::move(answer);
    }
    pending->answered.notify_all();
  });
  std::optional<std::string> answer;
  {
    std::unique_lock lock(pending->mutex);
    while (!pending->done) {
      pending->answered.wait_for(lock, std::chrono::milliseconds(200));
      std::scoped_lock stop_lock(mutex_);
      if (stopping_) {
        pending->done = true;  // Later answers are dropped.
      }
    }
    answer = std::move(pending->answer);
    pending->answer.reset();
  }
  if (!answer) {
    connection->Write("CANCEL\n");
    return;
  }
  std::string reply = "OK\t" + Base64Encode(*answer) + "\n";
  Wipe(*answer);
  connection->Write(reply);
  Wipe(reply);
}

}  // namespace brouk
