#include "platform/win/image_clipboard.h"

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstring>
#include <vector>

namespace brouk::win {

namespace {

using Microsoft::WRL::ComPtr;

constexpr std::size_t kMaxPngBytes = std::size_t{256} * 1024 * 1024;
constexpr UINT kMaxPixels = 64 * 1024 * 1024;
constexpr UINT kBytesPerPixel = 4;

// The image as a CF_DIBV5 block: the header, then the rows as BGRA, the
// bottom one first. Empty if it cannot be decoded.
std::vector<std::uint8_t> BitmapFromPng(std::span<const std::uint8_t> png) {
  // COM is initialised on the UI thread by Chromium.
  ComPtr<IWICImagingFactory> factory;
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> frame;
  ComPtr<IWICFormatConverter> converter;
  UINT width = 0;
  UINT height = 0;
  // WIC only reads the buffer; it takes a non-const pointer.
  BYTE* data = const_cast<BYTE*>(png.data());
  if (FAILED(CoCreateInstance(
          CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
          IID_IWICImagingFactory,
          reinterpret_cast<void**>(factory.ReleaseAndGetAddressOf()))) ||
      FAILED(factory->CreateStream(&stream)) ||
      FAILED(
          stream->InitializeFromMemory(data, static_cast<DWORD>(png.size()))) ||
      FAILED(factory->CreateDecoderFromStream(
          stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
      FAILED(decoder->GetFrame(0, &frame)) ||
      FAILED(factory->CreateFormatConverter(&converter)) ||
      FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom)) ||
      FAILED(converter->GetSize(&width, &height)) || width == 0 ||
      height == 0 || width > kMaxPixels / height) {
    return {};
  }

  const UINT stride = width * kBytesPerPixel;
  BITMAPV5HEADER header = {};
  header.bV5Size = sizeof(header);
  header.bV5Width = static_cast<LONG>(width);
  header.bV5Height = static_cast<LONG>(height);
  header.bV5Planes = 1;
  header.bV5BitCount = 32;
  header.bV5Compression = BI_BITFIELDS;
  header.bV5SizeImage = stride * height;
  header.bV5RedMask = 0x00FF0000;
  header.bV5GreenMask = 0x0000FF00;
  header.bV5BlueMask = 0x000000FF;
  header.bV5AlphaMask = 0xFF000000;
  header.bV5CSType = LCS_WINDOWS_COLOR_SPACE;
  header.bV5Intent = LCS_GM_IMAGES;

  std::vector<std::uint8_t> bitmap(sizeof(header) + header.bV5SizeImage);
  std::memcpy(bitmap.data(), &header, sizeof(header));
  for (UINT row = 0; row < height; ++row) {
    const WICRect line = {0, static_cast<INT>(height - 1 - row),
                          static_cast<INT>(width), 1};
    const std::size_t offset =
        sizeof(header) + static_cast<std::size_t>(row) * stride;
    if (FAILED(converter->CopyPixels(&line, stride, stride,
                                     bitmap.data() + offset))) {
      return {};
    }
  }
  return bitmap;
}

// Clipboard open.
void AddToClipboard(UINT format, std::span<const std::uint8_t> bytes) {
  HGLOBAL memory = format ? GlobalAlloc(GMEM_MOVEABLE, bytes.size()) : nullptr;
  if (!memory) {
    return;
  }
  if (void* data = GlobalLock(memory)) {
    std::memcpy(data, bytes.data(), bytes.size());
    GlobalUnlock(memory);
    if (SetClipboardData(format, memory)) {
      return;  // The clipboard owns it now.
    }
  }
  GlobalFree(memory);
}

}  // namespace

void SetClipboardImage(HWND owner, std::span<const std::uint8_t> png) {
  if (png.empty() || png.size() > kMaxPngBytes) {
    return;
  }
  const std::vector<std::uint8_t> bitmap = BitmapFromPng(png);
  if (bitmap.empty() || !OpenClipboard(owner)) {
    return;
  }
  EmptyClipboard();
  AddToClipboard(RegisterClipboardFormatW(L"PNG"), png);
  AddToClipboard(CF_DIBV5, bitmap);
  CloseClipboard();
}

}  // namespace brouk::win
