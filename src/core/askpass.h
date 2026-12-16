#ifndef BROUK_CORE_ASKPASS_H_
#define BROUK_CORE_ASKPASS_H_

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "core/local_net.h"

namespace brouk {

// Questions ssh asks while an SSH tunnel connects (017): a key passphrase,
// a password, a one-time code, or confirming an unknown host key. ssh runs
// the program in SSH_ASKPASS with the question as its argument and reads
// the answer from its output. Brouk sets SSH_ASKPASS to its own executable,
// which then runs RunAskpassClient instead of the browser: it passes the
// question to the running Brouk over a Unix domain socket in a private
// folder, and Brouk asks the user in a native dialog. Answers are never
// written to disk or logged.

// Environment variables Brouk sets for ssh (and so for the askpass client).
inline constexpr std::string_view kAskpassSocketVariable =
    "BROUK_ASKPASS_SOCKET";
inline constexpr std::string_view kAskpassTokenVariable = "BROUK_ASKPASS_TOKEN";

struct AskpassQuestion {
  std::string token;   // Which tunnel asks (one token per tunnel).
  std::string prompt;  // ssh's text, e.g. "Enter passphrase for key …:".
  // ssh's SSH_ASKPASS_PROMPT: "confirm" for a yes/no question (a host key);
  // empty for text (a password or code).
  std::string kind;

  bool is_confirmation() const { return kind == "confirm"; }
};

// Whether this process was started by ssh as the askpass program: the
// socket variable is set and there is one argument, the prompt.
bool IsAskpassInvocation(int argc);

// The askpass program: asks Brouk and returns the process exit code (0 with
// the answer on `out`, 1 if the user cancelled or Brouk cannot be reached).
// `prompt` is ssh's argument; the rest comes from the environment.
int RunAskpassClient(std::string_view prompt, std::string& out);

// The wire format: "BROUK-ASKPASS 1\t<token>\t<kind>\t<base64 prompt>\n",
// answered with "OK\t<base64 answer>\n" or "CANCEL\n".
std::string EncodeAskpassQuestion(const AskpassQuestion& question);
std::optional<AskpassQuestion> DecodeAskpassQuestion(std::string_view line);

// Called with each question, on a thread of the server; `answer` may be
// called once, later and on any thread, with the answer or nullopt
// (cancelled).
using AskpassHandler =
    std::function<void(const AskpassQuestion& question,
                       std::function<void(std::optional<std::string>)> answer)>;

// Brouk's end: listens in a private folder and passes questions on.
// Questions still open when it stops are cancelled. Thread-safe.
class AskpassServer {
 public:
  static Result<std::unique_ptr<AskpassServer>> Start(AskpassHandler handler);
  ~AskpassServer();
  AskpassServer(const AskpassServer&) = delete;
  AskpassServer& operator=(const AskpassServer&) = delete;

  const std::filesystem::path& socket_path() const { return socket_path_; }
  // A new random token for one tunnel.
  static std::string NewToken();

 private:
  static constexpr std::string_view kFolderPrefix = "brouk-askpass";
  // Folders left by a Brouk that crashed or was killed (its socket no
  // longer answers).
  static void RemoveStaleFolders(const std::filesystem::path& temp);
  // Only Start() makes servers.
  struct Key {
    explicit Key() = default;
  };

 public:
  AskpassServer(Key key,
                std::filesystem::path folder,
                std::unique_ptr<LocalSocketServer> socket,
                AskpassHandler handler);

 private:
  void AcceptLoop();
  void Serve(const std::shared_ptr<LocalConnection>& connection);

  const std::filesystem::path folder_;
  const std::filesystem::path socket_path_;
  std::unique_ptr<LocalSocketServer> socket_;  // Used only by accept_thread_.
  const AskpassHandler handler_;
  std::mutex mutex_;
  bool stopping_ = false;                 // Guarded by mutex_.
  std::vector<std::thread> connections_;  // Guarded by mutex_.
  std::thread accept_thread_;
};

}  // namespace brouk

#endif  // BROUK_CORE_ASKPASS_H_
