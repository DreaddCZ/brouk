#ifndef BROUK_CORE_UTF8_TEXT_H_
#define BROUK_CORE_UTF8_TEXT_H_

#include <cstddef>
#include <string_view>

namespace brouk {

// The start of `text`, at most `max_bytes` long, never ending inside a UTF-8
// character. Half a character makes the whole text invalid: macOS then shows
// nothing at all, and programs reading our files may refuse them.
std::string_view Utf8Prefix(std::string_view text, std::size_t max_bytes);

}  // namespace brouk

#endif  // BROUK_CORE_UTF8_TEXT_H_
