#include "core/utf8_text.h"

#include <cstddef>
#include <string_view>

namespace brouk {

std::string_view Utf8Prefix(std::string_view text, std::size_t max_bytes) {
  if (text.size() <= max_bytes) {
    return text;
  }
  std::size_t end = max_bytes;
  // The byte after the cut continues a character: leave that one out. At
  // most three steps in valid text; other text is cut where it is.
  for (int step = 0; step < 3 && end > 0; ++step) {
    if ((static_cast<unsigned char>(text[end]) & 0xC0U) != 0x80U) {
      break;
    }
    --end;
  }
  const bool on_boundary =
      (static_cast<unsigned char>(text[end]) & 0xC0U) != 0x80U;
  return text.substr(0, on_boundary ? end : max_bytes);
}

}  // namespace brouk
