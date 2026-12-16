#ifndef BROUK_CORE_PROCESS_RUNNER_H_
#define BROUK_CORE_PROCESS_RUNNER_H_

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/result.h"

namespace brouk {

// A program to run and wait for, such as the Bitwarden CLI (008).
//
// Arguments are visible to every process on the computer (`ps`), so secrets
// never go there: pass them in `environment` (readable only by the same
// user) or `input` (standard input).
struct ProcessRequest {
  std::filesystem::path program;
  std::vector<std::string> arguments;
  // Variables set for the program, on top of Brouk's own environment.
  std::vector<std::pair<std::string, std::string>> environment;
  // Variables of Brouk's environment the program must not inherit.
  std::vector<std::string> remove_environment;
  std::string input;
  std::chrono::milliseconds timeout{60000};
};

struct ProcessOutput {
  int exit_code = -1;  // -1 if it was killed or crashed.
  bool timed_out = false;
  std::string out;
  std::string err;
};

// Runs the program and waits for it to end (or kills it after the timeout).
// Blocks, so never call it on the UI thread. Fails only if the program could
// not be started. The output may hold secrets: the caller wipes it.
Result<ProcessOutput> RunProcess(const ProcessRequest& request);

// A program that keeps running beside Brouk, such as `ssh -D` for an SSH
// tunnel (017). It never outlives Brouk: Stop() and the destructor end it
// and everything it started, and so does Brouk crashing (on macOS and Linux
// a small shell watchdog ends the program when Brouk's pipe to it closes;
// on Windows a job object that ends with Brouk's handle to it).
// Thread-safe.
class BackgroundProcess {
 public:
  virtual ~BackgroundProcess() = default;

  // nullopt while it runs; then its exit code (-1 if killed or crashed).
  virtual std::optional<int> ExitCode() = 0;
  // What it wrote to standard output and error since the last call (at most
  // the last 64 KiB).
  virtual std::string TakeOutput() = 0;
  // Ends it and everything it started; waits until they are gone (at most a
  // few seconds).
  virtual void Stop() = 0;
};

// Starts the program of `request` (`input` and `timeout` are not used); its
// standard input is a pipe nothing is written to.
Result<std::unique_ptr<BackgroundProcess>> StartBackgroundProcess(
    const ProcessRequest& request);

}  // namespace brouk

#endif  // BROUK_CORE_PROCESS_RUNNER_H_
