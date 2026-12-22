#ifndef BROUK_PLATFORM_WIN_IMAGE_CLIPBOARD_H_
#define BROUK_PLATFORM_WIN_IMAGE_CLIPBOARD_H_

#include <windows.h>

#include <cstdint>
#include <span>

namespace brouk::win {

// Puts an image on the clipboard as Chrome does: as PNG, which keeps
// transparency for the programs that know it, and as a bitmap for the rest
// (Windows makes the older bitmap formats from it). An image that cannot be
// decoded leaves the clipboard as it was. UI thread.
void SetClipboardImage(HWND owner, std::span<const std::uint8_t> png);

}  // namespace brouk::win

#endif  // BROUK_PLATFORM_WIN_IMAGE_CLIPBOARD_H_
