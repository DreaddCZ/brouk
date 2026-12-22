#ifndef BROUK_CORE_CONFIG_FILE_H_
#define BROUK_CORE_CONFIG_FILE_H_

#include <filesystem>
#include <optional>

#include "core/result.h"

namespace brouk {

// Brouk rewrites its YAML files as a whole, from what it read (004). A file
// that cannot be read (a typo made while editing by hand) loads as if it
// were empty, so writing it then would replace everything the user has in
// it. Every such write asks this first: an error, for the user, when the
// file exists but cannot be read as YAML settings.
std::optional<Error> CheckConfigFileReadable(const std::filesystem::path& path);

}  // namespace brouk

#endif  // BROUK_CORE_CONFIG_FILE_H_
