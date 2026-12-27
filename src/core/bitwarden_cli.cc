#include "core/bitwarden_cli.h"

#include <array>
#include <cctype>
#include <utility>

#include "core/crypto.h"
#include "core/json.h"
#include "core/utf8_path.h"
#include "core/utf8_text.h"

namespace brouk {

namespace {

#if defined(_WIN32)
// PATH is separated by ";". Only the .exe: RunProcess refuses the bw.cmd
// that npm installs (cmd.exe would parse its arguments again).
constexpr char kPathSeparator = ';';
constexpr std::string_view kCliName = "bw.exe";
constexpr std::array<std::string_view, 0> kHomebrewFolders = {};
#else
constexpr char kPathSeparator = ':';
constexpr std::string_view kCliName = "bw";
// Where Homebrew puts programs (Apple silicon, Intel).
constexpr std::array<std::string_view, 2> kHomebrewFolders = {
    "/opt/homebrew/bin", "/usr/local/bin"};
#endif

// Variables Brouk's environment must not pass on to `bw`: other sessions
// and credentials, and Node.js options that would change how it runs.
constexpr std::array<std::string_view, 6> kRemovedVariables = {
    "BW_SESSION",      "BW_PASSWORD",  "BW_CLIENTID",
    "BW_CLIENTSECRET", "NODE_OPTIONS", "NODE_EXTRA_CA_CERTS"};

constexpr std::chrono::milliseconds kTimeout{60000};
constexpr std::chrono::milliseconds kSyncTimeout{180000};

std::string_view Trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\n' ||
                           text.front() == '\r' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\n' ||
                           text.back() == '\r' || text.back() == '\t')) {
    text.remove_suffix(1);
  }
  return text;
}

// Whether `line` starts like a JavaScript error: "Error: …",
// "TypeError: …" or "Error [ERR_SOMETHING]: …".
bool IsErrorHeading(std::string_view line) {
  std::size_t name_end = 0;
  while (name_end < line.size() &&
         (std::isalnum(static_cast<unsigned char>(line[name_end])) != 0 ||
          line[name_end] == '_' || line[name_end] == '.')) {
    ++name_end;
  }
  std::string_view name = line.substr(0, name_end);
  if (!name.ends_with("Error") && !name.ends_with("Exception")) {
    return false;
  }
  std::string_view rest = line.substr(name_end);
  return rest.starts_with(':') || rest.starts_with(" [");
}

// The message of a failed command, at most 300 characters. When Node.js
// itself fails (an uncaught error), it prints the source line, the error,
// its stack and "Node.js v26.1.0" last: the error is the message then.
// Otherwise it is the last line that is not part of a stack trace.
std::string FailureMessage(const ProcessOutput& output) {
  std::string_view text = output.err.empty() ? output.out : output.err;
  std::string_view message;
  std::string_view error;
  while (!text.empty()) {
    std::size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    if (!line.empty() && line.front() != ' ' && line.front() != '\t' &&
        !Trim(line).empty() && !line.starts_with("Node.js v")) {
      message = Trim(line);
      if (error.empty() && IsErrorHeading(message)) {
        error = message;
      }
    }
    if (end == std::string_view::npos) {
      break;
    }
    text.remove_prefix(end + 1);
  }
  if (!error.empty()) {
    message = error;
  }
  return std::string(Utf8Prefix(message, 300));
}

Error ErrorOf(const ProcessOutput& output) {
  if (output.timed_out) {
    return Error{"Bitwarden did not answer in time."};
  }
  // `bw` writes some answers to its standard output and Node.js may add
  // warnings or a crash on the error output: both are looked at.
  auto said = [&output](std::string_view phrase) {
    return output.err.find(phrase) != std::string::npos ||
           output.out.find(phrase) != std::string::npos;
  };
  if (said("Vault is locked")) {
    return Error{std::string(kBitwardenLockedError)};
  }
  if (said("not logged in")) {
    return Error{std::string(kBitwardenNotSignedInError)};
  }
  if (said("Invalid master password")) {
    return Error{"The master password is not correct."};
  }
  std::string message = FailureMessage(output);
  if (message.empty()) {
    message = "exit code " + std::to_string(output.exit_code);
  }
  return Error{"Bitwarden failed: " + message};
}

}  // namespace

std::optional<std::filesystem::path> FindBitwardenCli(
    std::string_view setting,
    std::string_view search_path,
    const std::function<bool(const std::filesystem::path&)>& exists) {
  if (!Trim(setting).empty()) {
    std::filesystem::path path = PathFromUtf8(Trim(setting));
    if (exists(path)) {
      return path;
    }
    return std::nullopt;
  }
  std::vector<std::filesystem::path> folders(kHomebrewFolders.begin(),
                                             kHomebrewFolders.end());
  while (!search_path.empty()) {
    std::size_t end = search_path.find(kPathSeparator);
    std::string_view folder = search_path.substr(0, end);
    // Relative folders would depend on Brouk's working folder.
    if (std::filesystem::path path = PathFromUtf8(folder);
        !folder.empty() && path.is_absolute()) {
      folders.push_back(std::move(path));
    }
    if (end == std::string_view::npos) {
      break;
    }
    search_path.remove_prefix(end + 1);
  }
  for (const std::filesystem::path& folder : folders) {
    if (exists(folder / kCliName)) {
      return folder / kCliName;
    }
  }
  return std::nullopt;
}

BitwardenCli::BitwardenCli(std::filesystem::path program, Runner run)
    : program_(std::move(program)), run_(std::move(run)) {}

Result<std::string> BitwardenCli::Run(
    std::vector<std::string> arguments,
    std::string_view session,
    std::vector<std::pair<std::string, std::string>> secret_environment,
    std::string input) {
  ProcessRequest request;
  request.program = program_;
  request.arguments = std::move(arguments);
  request.arguments.emplace_back("--nointeraction");
  request.remove_environment.assign(kRemovedVariables.begin(),
                                    kRemovedVariables.end());
  request.environment = std::move(secret_environment);
  if (!session.empty()) {
    request.environment.emplace_back("BW_SESSION", std::string(session));
  }
  if (!certificates_.empty()) {
    request.environment.emplace_back("NODE_EXTRA_CA_CERTS",
                                     PathToUtf8(certificates_));
  }
#if !defined(_WIN32)
  // A `bw` installed with npm starts with "#!/usr/bin/env node": node is
  // usually next to it. Brouk itself starts with a minimal PATH. On Windows
  // bw is a program of its own and gets the user's PATH.
  request.environment.emplace_back(
      "PATH", PathToUtf8(program_.parent_path()) +
                  ":/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin");
#endif
  request.input = std::move(input);
  request.timeout =
      request.arguments.front() == "sync" ? kSyncTimeout : kTimeout;
  Result<ProcessOutput> result = run_(request);
  for (auto& [name, value] : request.environment) {
    Wipe(value);
  }
  Wipe(request.input);
  if (!result) {
    return result.error();
  }
  ProcessOutput& output = result.value();
  if (output.timed_out || output.exit_code != 0) {
    Error error = ErrorOf(output);
    Wipe(output.out);
    Wipe(output.err);
    return error;
  }
  Wipe(output.err);
  return std::move(output.out);
}

Result<BitwardenStatus> BitwardenCli::Status() {
  Result<std::string> out = Run({"status"}, "");
  if (!out) {
    return out.error();
  }
  std::optional<BitwardenStatus> status = ParseBitwardenStatus(out.value());
  if (!status) {
    return Error{"Bitwarden returned an unexpected status."};
  }
  return *status;
}

Result<std::string> BitwardenCli::Unlock(std::string_view master_password) {
  Result<std::string> out =
      Run({"unlock", "--passwordenv", "BW_PASSWORD", "--raw"}, "",
          {{"BW_PASSWORD", std::string(master_password)}});
  if (!out) {
    return out.error();
  }
  std::string session(Trim(out.value()));
  Wipe(out.value());
  // A session key is base64; anything else is not one.
  if (session.empty() || session.find_first_of(" \n{") != std::string::npos) {
    Wipe(session);
    return Error{"Bitwarden returned no session key."};
  }
  return session;
}

std::optional<Error> BitwardenCli::Lock() {
  Result<std::string> out = Run({"lock"}, "");
  if (!out) {
    return out.error();
  }
  return std::nullopt;
}

std::optional<Error> BitwardenCli::Sync(std::string_view session) {
  Result<std::string> out = Run({"sync"}, session);
  if (!out) {
    return out.error();
  }
  return std::nullopt;
}

Result<std::vector<BitwardenLogin>> BitwardenCli::ListLogins(
    std::string_view session) {
  Result<std::string> out = Run({"list", "items"}, session);
  if (!out) {
    return out.error();
  }
  Result<std::vector<BitwardenLogin>> logins =
      ParseBitwardenLogins(out.value());
  Wipe(out.value());
  return logins;
}

Result<std::vector<BitwardenFolder>> BitwardenCli::ListFolders(
    std::string_view session) {
  Result<std::string> out = Run({"list", "folders"}, session);
  if (!out) {
    return out.error();
  }
  return ParseBitwardenFolders(out.value());
}

Result<std::vector<BitwardenCollection>> BitwardenCli::ListCollections(
    std::string_view session) {
  Result<std::string> out = Run({"list", "collections"}, session);
  if (!out) {
    return out.error();
  }
  return ParseBitwardenCollections(out.value());
}

Result<std::map<std::string, std::string, std::less<>>>
BitwardenCli::ListOrganizations(std::string_view session) {
  Result<std::string> out = Run({"list", "organizations"}, session);
  if (!out) {
    return out.error();
  }
  return ParseBitwardenOrganizations(out.value());
}

Result<std::string> BitwardenCli::GetItem(std::string_view session,
                                          std::string_view item_id) {
  return Run({"get", "item", std::string(item_id)}, session);
}

Result<std::string> BitwardenCli::CreateItem(std::string_view session,
                                             std::string_view item_json) {
  Result<std::string> out =
      Run({"create", "item"}, session, {}, Base64Encode(item_json));
  if (!out) {
    return out.error();
  }
  Result<JsonValue> item = ParseJsonDocument(out.value());
  Wipe(out.value());
  std::string id = item ? item.value().StringOr("id", "") : "";
  if (id.empty()) {
    return Error{"Bitwarden did not confirm the new item."};
  }
  if (item) {
    // The answer repeats the password.
    for (JsonMember& member : item.value().members) {
      if (member.key == "login") {
        for (JsonMember& field : member.value.members) {
          Wipe(field.value.string);
        }
      }
    }
  }
  return id;
}

std::optional<Error> BitwardenCli::EditItem(std::string_view session,
                                            std::string_view item_id,
                                            std::string_view item_json) {
  Result<std::string> out = Run({"edit", "item", std::string(item_id)}, session,
                                {}, Base64Encode(item_json));
  if (!out) {
    return out.error();
  }
  Wipe(out.value());
  return std::nullopt;
}

}  // namespace brouk
