#include "platform/win/tunnel_dialog.h"

#include <commctrl.h>
#include <uxtheme.h>

#include <optional>
#include <string>
#include <utility>

#include "platform/win/controls.h"
#include "platform/win/wide_string.h"

namespace brouk::win {

namespace {

constexpr wchar_t kWindowClass[] = L"BroukTunnelDialog";
constexpr int kSecretWidth = 420;
constexpr int kLogWidth = 640;
constexpr int kMargin = 16;
constexpr int kMessageHeight = 64;
constexpr int kFieldHeight = 26;
constexpr int kLogHeight = 320;
constexpr int kRowGap = 10;
constexpr int kButtonWidth = 84;
constexpr int kButtonHeight = 28;

enum ControlId : int {
  kFieldId = 1,
  kOkId,
  kCancelId,
};

bool RegisterWindowClass() {
  static const bool registered = [] {
    WNDCLASSEXW window_class = {};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = DefWindowProcW;
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = kWindowClass;
    return RegisterClassExW(&window_class) != 0;
  }();
  return registered;
}

// ssh's output uses "\n"; an edit control needs "\r\n".
std::wstring WithWindowsLineEnds(const std::wstring& text) {
  std::wstring out;
  out.reserve(text.size() + text.size() / 32);
  for (wchar_t c : text) {
    if (c == L'\n') {
      out += L'\r';
    }
    if (c != L'\r') {
      out += c;
    }
  }
  return out;
}

}  // namespace

TunnelDialog::TunnelDialog(HWND owner,
                           Kind kind,
                           std::wstring title,
                           std::wstring message,
                           std::wstring log,
                           Done done)
    : owner_(owner),
      kind_(kind),
      title_(std::move(title)),
      message_(std::move(message)),
      log_(std::move(log)),
      done_(std::move(done)),
      theme_(CurrentTheme()) {}

TunnelDialog::~TunnelDialog() {
  if (window_) {
    if (kind_ == Kind::kSecret && field_) {
      SetWindowTextW(field_, L"");
    }
    SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
    DestroyWindow(window_);
  }
  for (HGDIOBJ object :
       {static_cast<HGDIOBJ>(font_), static_cast<HGDIOBJ>(mono_font_),
        static_cast<HGDIOBJ>(background_),
        static_cast<HGDIOBJ>(field_brush_)}) {
    if (object) {
      DeleteObject(object);
    }
  }
}

int TunnelDialog::Scale(int dips) const {
  HWND reference = owner_ ? owner_ : GetDesktopWindow();
  return MulDiv(dips, static_cast<int>(GetDpiForWindow(reference)), 96);
}

void TunnelDialog::Show() {
  if (!RegisterWindowClass()) {
    Cancel();
    return;
  }
  const bool log = kind_ == Kind::kLog;
  const int width = Scale(log ? kLogWidth : kSecretWidth);
  const int height = Scale(kMargin) * 2 + Scale(kMessageHeight) +
                     Scale(kRowGap) + Scale(log ? kLogHeight : kFieldHeight) +
                     Scale(kRowGap) + Scale(kButtonHeight);
  const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
  RECT frame = {0, 0, width, height};
  AdjustWindowRectEx(&frame, style, FALSE, WS_EX_DLGMODALFRAME);
  RECT around = {};
  if (owner_ && IsWindow(owner_)) {
    GetWindowRect(owner_, &around);
  } else {
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &around, 0);
  }
  const int frame_width = frame.right - frame.left;
  const int frame_height = frame.bottom - frame.top;
  window_ = CreateWindowExW(
      WS_EX_DLGMODALFRAME, kWindowClass, title_.c_str(), style,
      (around.left + around.right - frame_width) / 2,
      (around.top + around.bottom - frame_height) / 2, frame_width,
      frame_height, owner_, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!window_) {
    Cancel();
    return;
  }
  SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  SetWindowLongPtrW(window_, GWLP_WNDPROC,
                    reinterpret_cast<LONG_PTR>(&TunnelDialog::WindowProc));
  background_ = CreateSolidBrush(theme_.toolbar);
  field_brush_ = CreateSolidBrush(theme_.field);
  NONCLIENTMETRICSW metrics = {};
  metrics.cbSize = sizeof(metrics);
  SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics,
                             0, GetDpiForWindow(window_));
  font_ = CreateFontIndirectW(&metrics.lfMessageFont);
  LOGFONTW mono = metrics.lfMessageFont;
  wcscpy_s(mono.lfFaceName, L"Consolas");
  mono_font_ = CreateFontIndirectW(&mono);
  CreateControls();
  if (owner_ && IsWindow(owner_)) {
    owner_was_enabled_ = IsWindowEnabled(owner_) != FALSE;
    EnableWindow(owner_, FALSE);
  }
  ShowWindow(window_, SW_SHOW);
  SetFocus(kind_ == Kind::kSecret ? field_ : ok_);
}

void TunnelDialog::CreateControls() {
  HINSTANCE instance = GetModuleHandleW(nullptr);
  const int margin = Scale(kMargin);
  const int gap = Scale(kRowGap);
  RECT client = {};
  GetClientRect(window_, &client);
  const int inner = client.right - 2 * margin;
  auto control = [&](const wchar_t* type, const wchar_t* text, DWORD style,
                     int x, int y, int w, int h, int id, HFONT font) {
    HWND created = CreateWindowExW(
        0, type, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, window_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    SendMessageW(created, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    if (theme_.dark) {
      SetWindowTheme(created, L"DarkMode_Explorer", nullptr);
    }
    if (style & WS_TABSTOP) {
      SetWindowSubclass(created, &TunnelDialog::ControlProc, 0,
                        reinterpret_cast<DWORD_PTR>(this));
    }
    return created;
  };
  int y = margin;
  control(WC_STATICW, message_.c_str(), SS_LEFT | SS_NOPREFIX, margin, y, inner,
          Scale(kMessageHeight), 0, font_);
  y += Scale(kMessageHeight) + gap;
  if (kind_ == Kind::kSecret) {
    field_ = control(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD,
                     margin, y, inner, Scale(kFieldHeight), kFieldId, font_);
    SetAccessibleName(field_, L"Answer for ssh");
    y += Scale(kFieldHeight) + gap;
  } else {
    const std::wstring text = WithWindowsLineEnds(log_);
    field_ = control(WC_EDITW, text.c_str(),
                     WS_TABSTOP | WS_VSCROLL | WS_BORDER | ES_MULTILINE |
                         ES_READONLY | ES_AUTOVSCROLL,
                     margin, y, inner, Scale(kLogHeight), kFieldId, mono_font_);
    SetAccessibleName(field_, L"SSH tunnel log");
    // Scrolled to the end: the newest lines matter.
    const int length = GetWindowTextLengthW(field_);
    SendMessageW(field_, EM_SETSEL, length, length);
    SendMessageW(field_, EM_SCROLLCARET, 0, 0);
    y += Scale(kLogHeight) + gap;
  }
  const int button_width = Scale(kButtonWidth);
  const int button_height = Scale(kButtonHeight);
  const bool log = kind_ == Kind::kLog;
  ok_ =
      control(WC_BUTTONW, log ? L"Close" : L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON,
              client.right - margin - button_width, y, button_width,
              button_height, kOkId, font_);
  cancel_ =
      control(WC_BUTTONW, log ? L"Copy" : L"Cancel", WS_TABSTOP | BS_PUSHBUTTON,
              client.right - margin - 2 * button_width - Scale(8), y,
              button_width, button_height, kCancelId, font_);
}

void TunnelDialog::Ok() {
  if (kind_ == Kind::kLog) {
    Finish(std::nullopt);
    return;
  }
  std::wstring wide = WindowText(field_);
  std::string answer = WideToUtf8(wide);
  SecureZeroMemory(wide.data(), wide.size() * sizeof(wchar_t));
  SetWindowTextW(field_, L"");
  Finish(std::move(answer));
}

void TunnelDialog::Cancel() {
  Finish(std::nullopt);
}

void TunnelDialog::Finish(std::optional<std::string> answer) {
  if (finished_) {
    return;
  }
  finished_ = true;
  if (window_) {
    // The owner first, so the activation goes back to it.
    if (owner_ && IsWindow(owner_) && owner_was_enabled_) {
      EnableWindow(owner_, TRUE);
    }
    ShowWindow(window_, SW_HIDE);
  }
  Done done = std::move(done_);
  done_ = nullptr;
  if (done) {
    done(std::move(answer));
  }
}

LRESULT CALLBACK TunnelDialog::WindowProc(HWND window,
                                          UINT message,
                                          WPARAM wparam,
                                          LPARAM lparam) {
  auto* self =
      reinterpret_cast<TunnelDialog*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  if (!self) {
    return DefWindowProcW(window, message, wparam, lparam);
  }
  return self->HandleMessage(message, wparam, lparam);
}

// Tab moves between the controls, Enter presses OK (or the focused button),
// Escape cancels.
LRESULT CALLBACK TunnelDialog::ControlProc(HWND window,
                                           UINT message,
                                           WPARAM wparam,
                                           LPARAM lparam,
                                           UINT_PTR /*id*/,
                                           DWORD_PTR data) {
  auto* self = reinterpret_cast<TunnelDialog*>(data);
  switch (message) {
    case WM_GETDLGCODE:
      if (wparam == VK_TAB || wparam == VK_RETURN || wparam == VK_ESCAPE) {
        return DLGC_WANTALLKEYS;
      }
      break;
    case WM_KEYDOWN:
      if (wparam == VK_TAB) {
        if (HWND next =
                GetNextDlgTabItem(self->window_, window, KeyDown(VK_SHIFT))) {
          SetFocus(next);
        }
        return 0;
      }
      if (wparam == VK_RETURN) {
        if (GetDlgCtrlID(window) == kCancelId) {
          SendMessageW(self->window_, WM_COMMAND, kCancelId, 0);
        } else {
          self->Ok();
        }
        return 0;
      }
      if (wparam == VK_ESCAPE) {
        self->Cancel();
        return 0;
      }
      break;
    case WM_CHAR:
      if (wparam == L'\t' || wparam == L'\r' || wparam == 0x1B) {
        return 0;  // Handled above; without this the edit beeps.
      }
      break;
    case WM_NCDESTROY:
      RemoveWindowSubclass(window, &TunnelDialog::ControlProc, 0);
      break;
    default:
      break;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

LRESULT TunnelDialog::HandleMessage(UINT message,
                                    WPARAM wparam,
                                    LPARAM lparam) {
  switch (message) {
    case WM_COMMAND:
      switch (LOWORD(wparam)) {
        case kOkId:
          Ok();
          return 0;
        case kCancelId:
          if (kind_ == Kind::kLog) {
            SetClipboardText(window_, log_);
          } else {
            Cancel();
          }
          return 0;
        default:
          break;
      }
      break;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
      HDC dc = reinterpret_cast<HDC>(wparam);
      // The read-only log is a "static" for colours, but a field to look at.
      const bool field = message == WM_CTLCOLOREDIT ||
                         reinterpret_cast<HWND>(lparam) == field_;
      SetTextColor(dc, theme_.text);
      SetBkColor(dc, field ? theme_.field : theme_.toolbar);
      return reinterpret_cast<LRESULT>(field ? field_brush_ : background_);
    }
    case WM_ERASEBKGND: {
      RECT client = {};
      GetClientRect(window_, &client);
      FillRect(reinterpret_cast<HDC>(wparam), &client, background_);
      return 1;
    }
    case WM_CLOSE:
      Cancel();
      return 0;
    default:
      break;
  }
  return DefWindowProcW(window_, message, wparam, lparam);
}

}  // namespace brouk::win
