#ifndef BROUK_PLATFORM_WIN_TUNNEL_DIALOG_H_
#define BROUK_PLATFORM_WIN_TUNNEL_DIALOG_H_

#include <windows.h>

#include <functional>
#include <optional>
#include <string>

#include "platform/win/theme.h"

namespace brouk::win {

// A profile's SSH tunnel dialog (017), as the sheets on macOS: either a
// question from ssh answered in a password field (a key passphrase, a
// password, a one-time code), or the tunnel's log with Copy. A small
// window in the middle of `owner`, which is disabled while it is open.
// UI thread.
class TunnelDialog {
 public:
  enum class Kind { kSecret, kLog };
  // `done` runs once: the text (kSecret, OK) or nullopt (Cancel, Close).
  // The owner deletes the dialog afterwards, not from inside `done`.
  using Done = std::function<void(std::optional<std::string> answer)>;

  TunnelDialog(HWND owner,
               Kind kind,
               std::wstring title,
               std::wstring message,
               std::wstring log,
               Done done);
  ~TunnelDialog();
  TunnelDialog(const TunnelDialog&) = delete;
  TunnelDialog& operator=(const TunnelDialog&) = delete;

  void Show();
  // Closes it as Cancel does (the window is closing).
  void Cancel();

 private:
  static LRESULT CALLBACK WindowProc(HWND window,
                                     UINT message,
                                     WPARAM wparam,
                                     LPARAM lparam);
  static LRESULT CALLBACK ControlProc(HWND window,
                                      UINT message,
                                      WPARAM wparam,
                                      LPARAM lparam,
                                      UINT_PTR id,
                                      DWORD_PTR data);
  LRESULT HandleMessage(UINT message, WPARAM wparam, LPARAM lparam);
  void CreateControls();
  void Ok();
  void Finish(std::optional<std::string> answer);
  int Scale(int dips) const;

  HWND owner_;
  Kind kind_;
  std::wstring title_;
  std::wstring message_;
  std::wstring log_;
  Done done_;
  Theme theme_;
  HWND window_ = nullptr;
  HWND field_ = nullptr;
  HWND ok_ = nullptr;
  HWND cancel_ = nullptr;
  HFONT font_ = nullptr;
  HFONT mono_font_ = nullptr;
  HBRUSH background_ = nullptr;
  HBRUSH field_brush_ = nullptr;
  bool owner_was_enabled_ = false;
  bool finished_ = false;
};

}  // namespace brouk::win

#endif  // BROUK_PLATFORM_WIN_TUNNEL_DIALOG_H_
