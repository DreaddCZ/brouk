#include "core/config_file.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>

#include "core/utf8_path.h"
#include "core/yaml_io.h"
#include "core/yaml_value.h"

namespace brouk {

std::optional<Error> CheckConfigFileReadable(
    const std::filesystem::path& path) {
  std::error_code error;
  if (!std::filesystem::exists(path, error) && !error) {
    return std::nullopt;
  }
  std::string problem = "it cannot be read";
  if (std::ifstream file(path, std::ios::binary); file) {
    const std::string text((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    if (!file.bad()) {
      const Result<YamlNode> root = ParseYaml(text);
      if (root && (root.value().kind == YamlNode::Kind::kMap ||
                   root.value().kind == YamlNode::Kind::kNull)) {
        return std::nullopt;
      }
      problem = root ? "it does not contain settings" : root.error().message;
    }
  }
  return Error{
      "Nothing was saved, because " + PathToUtf8(path.filename()) +
      " has an error (" + problem +
      "). Correct the file first, so that the rest of it is not lost."};
}

}  // namespace brouk
