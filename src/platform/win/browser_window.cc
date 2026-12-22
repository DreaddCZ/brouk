#include "platform/win/browser_window.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "brouk/app_info.h"
#include "cef/adblock_service.h"
#include "cef/function_task.h"
#include "cef/site_info.h"
#include "core/adblock_lists.h"
#include "core/adblock_policy.h"
#include "core/address_input.h"
#include "core/devtools_tools.h"
#include "core/internal_pages.h"
#include "core/profile_colors.h"
#include "core/profile_id.h"
#include "core/settings_schema.h"
#include "core/url_display.h"
#include "core/zoom.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_helpers.h"
#include "platform/win/app_icon.h"
#include "platform/win/controls.h"
#include "platform/win/link_routing.h"
#include "platform/win/wide_string.h"

namespace brouk::win {

namespace {

constexpr wchar_t kWindowClass[] = L"BroukBrowserWindow";

// Layout in device-independent pixels (96 DPI).
constexpr int kStripHeight = 40;
constexpr int kToolbarHeight = 40;
constexpr int kButtonSize = 32;
constexpr int kMargin = 4;
constexpr int kAddressHeight = 30;
constexpr int kAddressPadding = 12;

// What `virtual_key` types with Shift as held and without Ctrl or Alt, for
// shortcuts written with characters ("ctrl+}", "ctrl+="); "" for none.
std::string TypedCharacter(int virtual_key, bool shift) {
  std::array<BYTE, 256> state = {};
  if (shift) {
    state[VK_SHIFT] = 0x80;
  }
  std::array<wchar_t, 4> buffer = {};
  const auto key = static_cast<UINT>(virtual_key);
  // Flag 4: keeps the keyboard's dead key state (Windows 10 1607 and later).
  const int count =
      ToUnicode(key, MapVirtualKeyW(key, MAPVK_VK_TO_VSC), state.data(),
                buffer.data(), static_cast<int>(buffer.size()), 4);
  if (count != 1) {
    return {};
  }
  return WideToUtf8(std::wstring(1, buffer[0]));
}

constexpr UINT_PTR kSpinnerTimer = 1;
constexpr UINT kSpinnerInterval = 80;  // Milliseconds per step.
constexpr UINT_PTR kFullscreenHintTimer = 2;
constexpr UINT kFullscreenHintTime = 3000;  // Milliseconds.
// After Ctrl+mouse wheel: when to read the tab's zoom again. Chromium
// zooms once the page has not used the wheel event, and CEF reports no
// zoom changes.
constexpr UINT_PTR kZoomCheckTimer = 3;
constexpr UINT kZoomCheckDelay = 150;  // Milliseconds.

enum ControlId : int {
  kBackId = 1,
  kForwardId,
  kReloadId,
  kMenuId,
  kAddressId,
  kZoomId,
  kPopupsId,
  kDownloadsId,
  kStarId,
  kKeyId,
  kSiteId,
  kShieldId,
  kDevToolsId,
};

// Items of the "⋮" menu.
enum MenuCommand : UINT {
  kNewTabCommand = 100,
  kNewWindowCommand,
  kZoomInCommand,
  kZoomOutCommand,
  kZoomResetCommand,
  kPrintCommand,
  kFindCommand,
  kHelpCommand,
  kCheckForUpdatesCommand,
  kUpdateCommand,
  kSettingsCommand,
  kLicencesCommand,
  kExitCommand,
  kAllowPopupsCommand,
  kManageProfilesCommand,
  kNewTabToTheRightCommand,
  kReloadTabCommand,
  kDuplicateTabCommand,
  kPinTabCommand,
  kMuteTabCommand,
  kCloseTabCommand,
  kCloseOtherTabsCommand,
  kCloseTabsLeftCommand,
  kCloseTabsRightCommand,
  kPauseTabCommand,
  kShowInTaskManagerCommand,
  kTaskManagerCommand,
  kCommandPaletteCommand,
  kReopenClosedTabCommand,
  kHistoryCommand,
  kClearBrowsingDataCommand,
  kDownloadsCommand,
  kBookmarkThisTabCommand,
  kBookmarkAllTabsCommand,
  kBookmarkManagerCommand,
  kAlwaysShowBarCommand,
  kPasswordsCommand,
  kAutofillSettingsCommand,
  kDevToolsCommand,
  kUtilitiesCommand,
  kFirstBlockedPopupCommand = 1000,
  kFirstProfileCommand = 2000,
  kFirstClosedCommand = 3000,
  kFirstRecentPageCommand = 4000,
  kFirstBookmarkCommand = 5000,
  // "Move to another window" (026): a new window, then the windows.
  kFirstMoveTabCommand = 6000,
  kFirstMoveGroupCommand = 6500,
  // The group menu's SSH tunnel commands (017), in TunnelCommand order.
  kFirstTunnelCommand = 7000,
};

// Glyphs of the "Segoe MDL2 Assets" icon font, on Windows 10 and 11.
constexpr wchar_t kBackGlyph[] = L"\uE72B";
constexpr wchar_t kForwardGlyph[] = L"\uE72A";
constexpr wchar_t kReloadGlyph[] = L"\uE72C";
constexpr wchar_t kMoreGlyph[] = L"\uE712";
constexpr wchar_t kBlockedGlyph[] = L"\uE8A7";  // OpenInNewWindow.
constexpr wchar_t kDownloadGlyph[] = L"\uE896";
constexpr wchar_t kStarGlyph[] = L"\uE734";        // FavoriteStar.
constexpr wchar_t kStarFilledGlyph[] = L"\uE735";  // FavoriteStarFill.
constexpr wchar_t kKeyGlyph[] = L"\uE8D7";         // Permissions (a key).
constexpr wchar_t kShieldGlyph[] = L"\uEA18";      // Shield.
constexpr wchar_t kDevToolsGlyph[] = L"\uEC7A";    // DeveloperTools.
constexpr wchar_t kLockGlyph[] = L"\uE72E";
constexpr wchar_t kUnlockingGlyph[] = L"\uE895";  // Sync.

std::int64_t NowSeconds() {
  return std::chrono::duration_cast<std::chrono::seconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::int64_t NextWindowId() {
  static std::int64_t next = 1;
  return next++;
}

// Menu text shows "&" as a mnemonic unless doubled.
std::wstring MenuText(const std::string& text) {
  std::wstring escaped;
  for (wchar_t c : Utf8ToWide(text)) {
    escaped += c;
    if (c == L'&') {
      escaped += L'&';
    }
  }
  return escaped;
}

TabId NextTabId() {
  static TabId next = 0;
  return ++next;
}

bool RegisterWindowClass() {
  static const bool registered = [] {
    WNDCLASSEXW window_class = {};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = DefWindowProcW;  // Replaced per window.
    window_class.hInstance = GetModuleHandleW(nullptr);
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    SetAppIcon(window_class);
    window_class.lpszClassName = kWindowClass;
    return RegisterClassExW(&window_class) != 0;
  }();
  return registered;
}

// UI thread. Sees the mouse messages of Brouk's UI thread, also those for
// Chromium's page windows: Ctrl+mouse wheel over a browser window makes
// that window read its tab's zoom again shortly after (the "125 %"
// indicator).
LRESULT CALLBACK ZoomWheelHook(int code, WPARAM wparam, LPARAM lparam) {
  if (code == HC_ACTION && wparam == WM_MOUSEWHEEL &&
      (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
    const auto* mouse = reinterpret_cast<const MOUSEHOOKSTRUCT*>(lparam);
    const HWND root = mouse ? GetAncestor(mouse->hwnd, GA_ROOT) : nullptr;
    std::array<wchar_t, 64> name = {};
    if (root &&
        GetClassNameW(root, name.data(), static_cast<int>(name.size())) &&
        std::wstring_view(name.data()) == kWindowClass) {
      // Restarted by every notch, so a fast scroll reads it once.
      SetTimer(root, kZoomCheckTimer, kZoomCheckDelay, nullptr);
    }
  }
  return CallNextHookEx(nullptr, code, wparam, lparam);
}

// UI thread. Installed once, for the life of the process.
void InstallZoomWheelHook() {
  static const HHOOK hook = SetWindowsHookExW(WH_MOUSE, &ZoomWheelHook, nullptr,
                                              GetCurrentThreadId());
  (void)hook;
}

// Whether `window` itself is shown (IsWindowVisible also needs its
// parents to be).
bool HasVisibleStyle(HWND window) {
  return (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE) != 0;
}

bool IsBlank(const std::string& url) {
  return url.empty() || url == "about:blank";
}

}  // namespace

BrowserWindow::BrowserWindow(BrowserWindowOwner& owner, Kind kind)
    : owner_(owner),
      kind_(kind),
      window_id_(NextWindowId()),
      model_(owner.DefaultProfile()) {}

BrowserWindow::~BrowserWindow() {
  fullscreen_hint_.reset();
  tabs_.clear();
  if (window_) {
    SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
    DestroyWindow(window_);
  }
  for (HFONT font : {text_font_, icon_font_}) {
    if (font) {
      DeleteObject(font);
    }
  }
  if (field_brush_) {
    DeleteObject(field_brush_);
  }
}

bool BrowserWindow::Create(int content_width, int content_height) {
  CEF_REQUIRE_UI_THREAD();
  if (!RegisterWindowClass()) {
    return false;
  }
  InstallZoomWheelHook();
  strip_.SetTabLookup([this](TabId id) -> const Tab* { return FindTab(id); });
  const int dpi = static_cast<int>(GetDpiForSystem());
  int width = MulDiv(1200, dpi, 96);
  int height = MulDiv(800, dpi, 96);
  if (kind_ == Kind::kPopup && content_width > 0 && content_height > 0) {
    // The page area gets the size the page asked for.
    RECT rect = {0, 0, content_width,
                 content_height + MulDiv(kToolbarHeight, dpi, 96)};
    AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0,
                             static_cast<UINT>(dpi));
    width = rect.right - rect.left;
    height = rect.bottom - rect.top;
  }
  window_ = CreateWindowExW(
      0, kWindowClass, Utf8ToWide(kAppName).c_str(),
      WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
      width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!window_) {
    return false;
  }
  SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  SetWindowLongPtrW(window_, GWLP_WNDPROC,
                    reinterpret_cast<LONG_PTR>(&BrowserWindow::WindowProc));
  theme_ = CurrentTheme();
  ApplyThemeToFrame(window_, theme_);
  CreateControls();
  UpdateFonts();
  // Recomputes the frame with our WM_NCCALCSIZE (no system title bar).
  SetWindowPos(window_, nullptr, 0, 0, 0, 0,
               SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                   SWP_NOACTIVATE);
  Layout();
  return true;
}

void BrowserWindow::Show() {
  ShowWindow(window_, show_command_);
  FocusActiveTab();
}

void BrowserWindow::Activate() {
  if (IsIconic(window_)) {
    ShowWindow(window_, SW_RESTORE);
  }
  SetForegroundWindow(window_);
}

void BrowserWindow::CreateControls() {
  HINSTANCE instance = GetModuleHandleW(nullptr);
  auto button = [&](const wchar_t* glyph, ControlId id, const wchar_t* name) {
    HWND control = CreateWindowExW(
        0, WC_BUTTONW, glyph, WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0, window_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    SetAccessibleName(control, name);
    if (kind_ == Kind::kNormal) {
      ShowWindow(control, SW_SHOWNA);
    }
    return control;
  };
  back_ = button(kBackGlyph, kBackId, L"Back");
  forward_ = button(kForwardGlyph, kForwardId, L"Forward");
  reload_ = button(kReloadGlyph, kReloadId, L"Reload");
  menu_ = button(kMoreGlyph, kMenuId, L"Customise and control Brouk");
  // Shown once something was downloaded in this run (Chrome).
  downloads_ = CreateWindowExW(
      0, WC_BUTTONW, kDownloadGlyph, WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0,
      window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDownloadsId)),
      instance, nullptr);
  SetAccessibleName(downloads_, L"Downloads");
  // Ad blocking (007): the page's blocked count and the popup.
  shield_ = CreateWindowExW(
      0, WC_BUTTONW, kShieldGlyph, WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0, window_,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kShieldId)), instance,
      nullptr);
  SetAccessibleName(shield_, L"Ad blocking");
  // Developer tools (006): on or off for the tab.
  if (kind_ == Kind::kNormal) {
    devtools_ = CreateWindowExW(
        0, WC_BUTTONW, kDevToolsGlyph, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,
        0, 0, 0, window_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDevToolsId)), instance,
        nullptr);
    SetAccessibleName(devtools_, L"Developer tools for this tab, off");
    devtools_on_left_ = owner_.DevToolsToggleOnLeft();
  }
  DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL;
  if (kind_ == Kind::kPopup) {
    style |= ES_READONLY;  // Popups show where they are (Chrome).
  }
  address_ =
      CreateWindowExW(0, WC_EDITW, L"", style, 0, 0, 0, 0, window_,
                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kAddressId)),
                      instance, nullptr);
  SendMessageW(address_, EM_SETCUEBANNER, TRUE,
               reinterpret_cast<LPARAM>(L"Search or type a web address"));
  SetAccessibleName(address_, L"Address and search bar");
  SetWindowSubclass(address_, &BrowserWindow::AddressProc, 0,
                    reinterpret_cast<DWORD_PTR>(this));
  zoom_ = CreateWindowExW(
      0, WC_BUTTONW, L"", WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0, window_,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kZoomId)), instance,
      nullptr);
  popups_ = CreateWindowExW(
      0, WC_BUTTONW, kBlockedGlyph, WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0,
      window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPopupsId)),
      instance, nullptr);
  SetAccessibleName(popups_, L"Pop-ups blocked");
  if (kind_ == Kind::kNormal) {
    bookmarks_bar_ = std::make_unique<BookmarksBar>(window_, *this);
  }
  star_ = CreateWindowExW(
      0, WC_BUTTONW, kStarGlyph, WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0, window_,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStarId)), instance,
      nullptr);
  SetAccessibleName(star_, L"Bookmark this tab");
  key_ = CreateWindowExW(
      0, WC_BUTTONW, kKeyGlyph, WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0, window_,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kKeyId)), instance, nullptr);
  SetAccessibleName(key_, L"Saved passwords");
  site_ =
      CreateWindowExW(0, WC_BUTTONW, SiteInfoPopup::Glyph(SecurityLevel::kNone),
                      WS_CHILD | BS_OWNERDRAW, 0, 0, 0, 0, window_,
                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSiteId)),
                      instance, nullptr);
  SetAccessibleName(
      site_, SiteInfoPopup::AccessibleName(SecurityLevel::kNone).c_str());
  if (kind_ == Kind::kNormal) {
    // One tool over the tab strip; its text follows the hovered part.
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                               WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0,
                               0, window_, nullptr, instance, nullptr);
    TTTOOLINFOW tool = {};
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_SUBCLASS;
    tool.hwnd = window_;
    tool.uId = 1;
    tool.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
  }
}

int BrowserWindow::Scale(int dips) const {
  return MulDiv(dips, static_cast<int>(GetDpiForWindow(window_)), 96);
}

int BrowserWindow::FaviconSize() {
  return Scale(16);
}

void BrowserWindow::UpdateFonts() {
  const UINT dpi = GetDpiForWindow(window_);
  NONCLIENTMETRICSW metrics = {};
  metrics.cbSize = sizeof(metrics);
  SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics,
                             0, dpi);
  HFONT text_font = CreateFontIndirectW(&metrics.lfMessageFont);
  LOGFONTW icon = {};
  icon.lfHeight = -MulDiv(16, static_cast<int>(dpi), 96);
  icon.lfWeight = FW_NORMAL;
  icon.lfCharSet = DEFAULT_CHARSET;
  icon.lfQuality = CLEARTYPE_QUALITY;
  wcscpy_s(icon.lfFaceName, L"Segoe MDL2 Assets");
  HFONT icon_font = CreateFontIndirectW(&icon);
  SendMessageW(address_, WM_SETFONT, reinterpret_cast<WPARAM>(text_font), TRUE);
  for (HFONT font : {text_font_, icon_font_}) {
    if (font) {
      DeleteObject(font);
    }
  }
  text_font_ = text_font;
  icon_font_ = icon_font;

  HDC dc = GetDC(window_);
  HGDIOBJ previous = SelectObject(dc, text_font_);
  TEXTMETRICW text_metrics = {};
  GetTextMetricsW(dc, &text_metrics);
  SelectObject(dc, previous);
  ReleaseDC(window_, dc);
  text_height_ = text_metrics.tmHeight;

  if (field_brush_) {
    DeleteObject(field_brush_);
  }
  field_brush_ = CreateSolidBrush(theme_.field);
}

int BrowserWindow::ResizeBorderHeight() const {
  const UINT dpi = GetDpiForWindow(window_);
  return GetSystemMetricsForDpi(SM_CYFRAME, dpi) +
         GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

RECT BrowserWindow::StripBounds() const {
  RECT client = {};
  GetClientRect(window_, &client);
  if (kind_ == Kind::kPopup || fullscreen_) {
    return {0, 0, client.right, 0};
  }
  return {0, 0, client.right,
          std::min(static_cast<int>(client.bottom), Scale(kStripHeight))};
}

RECT BrowserWindow::ToolbarBounds() const {
  RECT client = {};
  GetClientRect(window_, &client);
  const RECT strip = StripBounds();
  if (fullscreen_) {
    return {0, 0, client.right, 0};
  }
  return {0, strip.bottom, client.right,
          std::min(static_cast<int>(client.bottom),
                   static_cast<int>(strip.bottom) + Scale(kToolbarHeight))};
}

RECT BrowserWindow::BookmarksBarBounds() const {
  const RECT toolbar = ToolbarBounds();
  const int height =
      bookmarks_bar_shown_ ? BookmarksBar::Height(GetDpiForWindow(window_)) : 0;
  return {toolbar.left, toolbar.bottom, toolbar.right, toolbar.bottom + height};
}

RECT BrowserWindow::ContentBounds() const {
  RECT client = {};
  GetClientRect(window_, &client);
  client.top = BookmarksBarBounds().bottom;
  return client;
}

void BrowserWindow::Layout() {
  LayoutStrip();
  if (tooltip_) {
    TTTOOLINFOW tool = {};
    tool.cbSize = sizeof(tool);
    tool.hwnd = window_;
    tool.uId = 1;
    tool.rect = StripBounds();
    SendMessageW(tooltip_, TTM_NEWTOOLRECTW, 0,
                 reinterpret_cast<LPARAM>(&tool));
  }
  const RECT toolbar = ToolbarBounds();
  const int toolbar_height = toolbar.bottom - toolbar.top;
  const int button = Scale(kButtonSize);
  const int margin = Scale(kMargin);
  int x = margin;
  if (kind_ == Kind::kNormal) {
    for (HWND control : {back_, forward_, reload_}) {
      SetWindowPos(control, nullptr, x,
                   toolbar.top + (toolbar_height - button) / 2, button, button,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      x += button + margin;
    }
  }
  if (devtools_ && devtools_on_left_) {
    SetWindowPos(devtools_, nullptr, x,
                 toolbar.top + (toolbar_height - button) / 2, button, button,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    x += button + margin;
  }
  int right = static_cast<int>(toolbar.right) - margin;
  if (kind_ == Kind::kNormal) {
    right -= button;
    SetWindowPos(menu_, nullptr, right,
                 toolbar.top + (toolbar_height - button) / 2, button, button,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    right -= margin;
    if (HasVisibleStyle(downloads_)) {
      right -= button;
      SetWindowPos(downloads_, nullptr, right,
                   toolbar.top + (toolbar_height - button) / 2, button, button,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      right -= margin;
    }
    if (devtools_ && !devtools_on_left_) {
      right -= button;
      SetWindowPos(devtools_, nullptr, right,
                   toolbar.top + (toolbar_height - button) / 2, button, button,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      right -= margin;
    }
    if (HasVisibleStyle(shield_)) {
      // Wider: the glyph and the blocked count.
      const int width = button + Scale(22);
      right -= width;
      SetWindowPos(shield_, nullptr, right,
                   toolbar.top + (toolbar_height - button) / 2, width, button,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      right -= margin;
    }
  }
  const int field_height = Scale(kAddressHeight);
  const int field_top = toolbar.top + (toolbar_height - field_height) / 2;
  address_field_ = {x, field_top, std::max(x, right - margin),
                    field_top + field_height};
  const int padding = Scale(kAddressPadding);
  const int edit_height = text_height_ + Scale(2);
  // The site icon at the left end, as Chrome's.
  int edit_left = static_cast<int>(address_field_.left) + padding;
  if (HasVisibleStyle(site_)) {
    const int width = Scale(30);
    SetWindowPos(site_, nullptr, address_field_.left + Scale(4),
                 field_top + Scale(4), width, field_height - Scale(8),
                 SWP_NOZORDER | SWP_NOACTIVATE);
    edit_left =
        static_cast<int>(address_field_.left) + Scale(4) + width + Scale(2);
  }
  // The indicators at the right end of the address bar, right to left.
  int indicator_right = static_cast<int>(address_field_.right) - Scale(4);
  for (const auto& [indicator, width] :
       {std::pair{star_, Scale(30)}, std::pair{key_, Scale(30)},
        std::pair{zoom_, Scale(56)}, std::pair{popups_, Scale(30)}}) {
    if (HasVisibleStyle(indicator)) {
      indicator_right -= width;
      SetWindowPos(indicator, nullptr, indicator_right, field_top + Scale(4),
                   width, field_height - Scale(8),
                   SWP_NOZORDER | SWP_NOACTIVATE);
      indicator_right -= Scale(4);
    }
  }
  const int edit_right = std::min(
      static_cast<int>(address_field_.right) - padding, indicator_right);
  SetWindowPos(address_, nullptr, edit_left,
               field_top + (field_height - edit_height) / 2,
               std::max(0, edit_right - edit_left), edit_height,
               SWP_NOZORDER | SWP_NOACTIVATE);
  if (bookmarks_bar_) {
    bookmarks_bar_->SetBounds(BookmarksBarBounds());
  }
  const RECT content = ContentBounds();
  for (const auto& [id, tab] : tabs_) {
    tab->SetBounds(content);
  }
  InvalidateRect(window_, nullptr, FALSE);
}

void BrowserWindow::InvalidateStrip() {
  const RECT strip = StripBounds();
  InvalidateRect(window_, &strip, FALSE);
}

void BrowserWindow::Paint() {
  PAINTSTRUCT paint;
  HDC dc = BeginPaint(window_, &paint);
  RECT client = {};
  GetClientRect(window_, &client);
  const RECT toolbar = ToolbarBounds();
  // Drawn off screen first, so the title bar does not flicker.
  const int width = client.right;
  const int height = toolbar.bottom;
  if (width > 0 && height > 0) {
    HDC buffer = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
    HGDIOBJ previous = SelectObject(buffer, bitmap);
    if (kind_ == Kind::kNormal) {
      PaintStrip(buffer);
    }
    PaintToolbar(buffer);
    BitBlt(dc, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
    SelectObject(buffer, previous);
    DeleteObject(bitmap);
    DeleteDC(buffer);
  }
  // The page area, while a tab has no browser yet.
  RECT content = ContentBounds();
  SetDCBrushColor(dc, theme_.toolbar);
  FillRect(dc, &content, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  EndPaint(window_, &paint);
}

void BrowserWindow::PaintStrip(HDC dc) {
  TabStrip::PaintState state;
  state.theme = &theme_;
  state.tab = [this](TabId id) -> const Tab* { return FindTab(id); };
  state.active = model_.active_id();
  state.hover = hover_;
  state.pressed = pressed_;
  state.window_active = active_;
  state.maximized = IsZoomed(window_) != FALSE;
  state.dark = theme_.dark;
  state.spinner_step = spinner_step_;
  state.drop_mark = drop_mark_;
  strip_.Paint(dc, state);
}

void BrowserWindow::PaintToolbar(HDC dc) {
  const RECT toolbar = ToolbarBounds();
  SetDCBrushColor(dc, theme_.toolbar);
  FillRect(dc, &toolbar, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  // The address bar as a rounded field around the edit control.
  SetDCBrushColor(dc, theme_.field);
  SetDCPenColor(dc, theme_.field);
  HGDIOBJ brush = SelectObject(dc, GetStockObject(DC_BRUSH));
  HGDIOBJ pen = SelectObject(dc, GetStockObject(DC_PEN));
  const int radius = address_field_.bottom - address_field_.top;
  RoundRect(dc, address_field_.left, address_field_.top, address_field_.right,
            address_field_.bottom, radius, radius);
  SelectObject(dc, brush);
  SelectObject(dc, pen);
}

void BrowserWindow::DrawToolbarButton(const DRAWITEMSTRUCT& item) {
  const bool pressed = (item.itemState & ODS_SELECTED) != 0;
  const bool disabled = (item.itemState & ODS_DISABLED) != 0;
  SetDCBrushColor(item.hDC, pressed ? theme_.hover : theme_.toolbar);
  FillRect(item.hDC, &item.rcItem,
           static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  wchar_t glyph[4] = {};
  GetWindowTextW(item.hwndItem, glyph, 4);
  HGDIOBJ previous = SelectObject(item.hDC, icon_font_);
  SetBkMode(item.hDC, TRANSPARENT);
  SetTextColor(item.hDC, disabled ? theme_.separator : theme_.text);
  RECT area = item.rcItem;
  DrawTextW(item.hDC, glyph, -1, &area,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  SelectObject(item.hDC, previous);
}

void BrowserWindow::DrawDownloadsButton(const DRAWITEMSTRUCT& item) {
  DrawToolbarButton(item);
  DownloadService* service = owner_.Downloads();
  if (!service) {
    return;
  }
  const RECT& area = item.rcItem;
  const int width = area.right - area.left;
  if (service->RunningCount() > 0) {
    // A line under the glyph: how far the running downloads are (a short
    // one when their size is unknown).
    const double progress = service->Progress();
    const int left = area.left + width / 4;
    const int full = width / 2;
    const int done =
        progress < 0 ? full / 4
                     : static_cast<int>(full * std::clamp(progress, 0.0, 1.0));
    const int top = area.bottom - Scale(6);
    RECT track = {left, top, left + full, top + Scale(2)};
    SetDCBrushColor(item.hDC, theme_.separator);
    FillRect(item.hDC, &track, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    RECT bar = {left, top, left + std::max(done, Scale(2)), top + Scale(2)};
    SetDCBrushColor(item.hDC, GetSysColor(COLOR_HIGHLIGHT));
    FillRect(item.hDC, &bar, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  } else if (service->HasUnseen()) {
    const int size = Scale(6);
    const int x = area.right - Scale(9);
    const int y = area.top + Scale(5);
    SetDCBrushColor(item.hDC, GetSysColor(COLOR_HIGHLIGHT));
    SetDCPenColor(item.hDC, GetSysColor(COLOR_HIGHLIGHT));
    HGDIOBJ old_brush = SelectObject(item.hDC, GetStockObject(DC_BRUSH));
    HGDIOBJ old_pen = SelectObject(item.hDC, GetStockObject(DC_PEN));
    Ellipse(item.hDC, x, y, x + size, y + size);
    SelectObject(item.hDC, old_pen);
    SelectObject(item.hDC, old_brush);
  }
}

void BrowserWindow::DownloadsChanged() {
  DownloadService* service = owner_.Downloads();
  const bool show = kind_ == Kind::kNormal && service && service->AnyThisRun();
  if (show != HasVisibleStyle(downloads_)) {
    ShowWindow(downloads_, show ? SW_SHOWNA : SW_HIDE);
    Layout();
  }
  InvalidateRect(downloads_, nullptr, FALSE);
  UpdateTaskbarProgress();
  if (downloads_popup_.visible()) {
    std::weak_ptr<int> alive = alive_;
    ListRecentDownloads([this, alive](std::vector<DownloadEntry> entries) {
      if (!alive.expired()) {
        downloads_popup_.Update(std::move(entries));
      }
    });
  }
}

void BrowserWindow::UpdateTaskbarProgress() {
  DownloadService* service = owner_.Downloads();
  const bool running =
      kind_ == Kind::kNormal && service && service->RunningCount() > 0;
  if (!running && !taskbar_progress_) {
    return;
  }
  if (!taskbar_ &&
      FAILED(CoCreateInstance(
          CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskbarList3,
          reinterpret_cast<void**>(taskbar_.ReleaseAndGetAddressOf())))) {
    return;
  }
  taskbar_progress_ = running;
  if (!running) {
    taskbar_->SetProgressState(window_, TBPF_NOPROGRESS);
    return;
  }
  const double progress = service->Progress();
  if (progress < 0) {
    taskbar_->SetProgressState(window_, TBPF_INDETERMINATE);
    return;
  }
  constexpr ULONGLONG kSteps = 1000;
  taskbar_->SetProgressState(window_, TBPF_NORMAL);
  taskbar_->SetProgressValue(
      window_,
      static_cast<ULONGLONG>(std::clamp(progress, 0.0, 1.0) *
                             static_cast<double>(kSteps)),
      kSteps);
}

void BrowserWindow::ListRecentDownloads(
    std::function<void(std::vector<DownloadEntry>)> done) {
  DownloadService* service = owner_.Downloads();
  if (!service) {
    return;
  }
  std::vector<ProfileId> profiles;
  for (const ProfileInfo& info : owner_.ProfileList()) {
    profiles.push_back(info.id);
  }
  service->List(profiles, 200, std::move(done));
}

void BrowserWindow::ShowDownloadsPopup() {
  if (downloads_popup_.JustClosed()) {
    return;  // The click on the button closed it.
  }
  std::weak_ptr<int> alive = alive_;
  ListRecentDownloads([this, alive](std::vector<DownloadEntry> entries) {
    if (alive.expired() || !HasVisibleStyle(downloads_)) {
      return;
    }
    RECT anchor = {};
    GetWindowRect(downloads_, &anchor);
    downloads_popup_.Show(window_, anchor, std::move(entries), theme_,
                          text_font_, icon_font_);
    if (DownloadService* service = owner_.Downloads()) {
      service->MarkAllSeen();
    }
  });
}

DownloadService* BrowserWindow::PopupDownloads() {
  return owner_.Downloads();
}

COLORREF BrowserWindow::PopupProfileColor(const ProfileId& profile) {
  const ProfileColorShades shades =
      ShadesOfProfileColor(owner_.ProfileLook(profile).color);
  const std::uint32_t rgb = theme_.dark ? shades.dark : shades.light;
  return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

void BrowserWindow::PopupRetryDownload(const DownloadEntry& entry) {
  RetryDownload(entry);
}

void BrowserWindow::PopupShowAllDownloads() {
  ShowDownloads();
}

void BrowserWindow::ShowDownloads() {
  if (DownloadService* service = owner_.Downloads()) {
    service->MarkAllSeen();
  }
  OpenInternalPage("brouk://downloads/");
}

void BrowserWindow::RetryDownload(const DownloadEntry& entry) {
  DownloadService* service = owner_.Downloads();
  CefRefPtr<CefBrowser> browser = AnyBrowserInProfile(entry.profile);
  if (browser && service) {
    service->Retry(entry.profile, entry.record.id, entry.record.url, browser);
    return;
  }
  // No tab of the profile here: the address in a new tab starts it again.
  OpenTab(entry.record.url, false, entry.profile);
}

void BrowserWindow::AppendTaskPages(std::vector<TaskManagerPage>& pages) {
  const std::string window_name = "Window " + std::to_string(window_id_);
  const std::optional<TabId> active = model_.active_id();
  for (std::size_t i = 0; i < model_.count(); ++i) {
    const TabId id = model_.id_at(i);
    const Tab* tab = FindTab(id);
    if (!tab || tab->closing()) {
      continue;
    }
    const TabStrip::GroupLook look = owner_.ProfileLook(tab->profile());
    TaskManagerPage page;
    page.key = "tab-" + std::to_string(id);
    page.browser = tab->browser();
    page.pid = tab->renderer_pid();
    page.brouk_page = tab->internal();
    page.title = tab->DisplayTitle();
    page.url = tab->url();
    if (!tab->favicon_png().empty()) {
      page.icon =
          "data:image/png;base64," +
          CefBase64Encode(tab->favicon_png().data(), tab->favicon_png().size())
              .ToString();
    }
    page.profile_name = look.name;
    page.profile_color = look.color;
    page.window = window_name;
    page.received_bytes = tab->received_bytes();
    page.audible = tab->audible();
    page.muted = tab->muted();
    page.camera = tab->uses_camera();
    page.microphone = tab->uses_microphone();
    page.paused = tab->paused();
    page.loading = tab->loading();
    page.crashed = tab->crashed();
    page.shown = active == id;
    pages.push_back(std::move(page));
  }
}

void BrowserWindow::AppendPaletteTabs(std::vector<PaletteEntry>& entries) {
  BrowserWindowOwner& owner = owner_;
  for (std::size_t i = 0; i < model_.count(); ++i) {
    const TabId id = model_.id_at(i);
    const Tab* tab = FindTab(id);
    if (!tab || tab->closing()) {
      continue;
    }
    const TabStrip::GroupLook look = owner_.ProfileLook(tab->profile());
    PaletteEntry entry;
    entry.kind = PaletteItem::Kind::kTab;
    entry.title = tab->DisplayTitle();
    entry.detail = look.name + " · " + FormatUrlForDisplay(tab->url());
    entry.run = [this, &owner, id] {
      if (owner.IsOpenWindow(this)) {
        ActOnTab(id, TaskPageAction::kGoTo);
      }
    };
    entries.push_back(std::move(entry));
  }
}

void BrowserWindow::ShowCommandPalette() {
  if (kind_ != Kind::kNormal) {
    return;
  }
  CloseSuggestions();
  std::vector<PaletteEntry> entries;
  // The tabs of this window first, then of the others.
  AppendPaletteTabs(entries);
  for (BrowserWindow* window : owner_.NormalWindows()) {
    if (window != this) {
      window->AppendPaletteTabs(entries);
    }
  }
  for (PaletteEntry& action : PaletteActions()) {
    entries.push_back(std::move(action));
  }
  // Bookmarks visible in the active tab's profile (011): open in the tab.
  const Tab* active = ActiveTab();
  const ProfileId profile =
      active ? active->profile() : owner_.DefaultProfile();
  if (BookmarkStore* store = owner_.Bookmarks()) {
    const BookmarkModel& model = store->model();
    std::vector<BookmarkId> stack = {BookmarkModel::kOtherId,
                                     BookmarkModel::kBarId};
    while (!stack.empty()) {
      const BookmarkId id = stack.back();
      stack.pop_back();
      const BookmarkItem* item = model.Find(id);
      if (!item || !model.IsVisibleIn(id, profile)) {
        continue;
      }
      if (item->folder) {
        stack.insert(stack.end(), item->children.rbegin(),
                     item->children.rend());
        continue;
      }
      const std::string address = FormatUrlForDisplay(item->url);
      entries.push_back(
          {.kind = PaletteItem::Kind::kBookmark,
           .title = item->name.empty() ? address : item->name,
           .detail = address,
           .shortcut = {},
           .run = [this, id] { OpenBookmark(id, BookmarkOpen::kCurrentTab); }});
    }
  }
  // Every setting; choosing one opens the settings window there, for the
  // active tab's profile where the setting is per profile.
  const std::string profile_name = owner_.ProfileLook(profile).name;
  for (const SettingDef& def : AllSettingDefs()) {
    if (def.advanced) {
      continue;
    }
    const bool per_profile = def.scope == SettingScope::kProfile;
    const std::string scope = per_profile ? profile : std::string("global");
    const std::string url =
        "brouk://settings/#" + scope + ":" + std::string(def.key);
    entries.push_back({.kind = PaletteItem::Kind::kSetting,
                       .title = std::string(def.label),
                       .detail = "Settings · " + std::string(def.section) +
                                 (per_profile ? " (" + profile_name + ")" : ""),
                       .shortcut = {},
                       .run = [this, url] { owner_.OpenSettings(url); }});
  }
  // Help's sections (016).
  for (const auto& [anchor, title] : owner_.HelpSections()) {
    entries.push_back({.kind = PaletteItem::Kind::kHelp,
                       .title = title,
                       .detail = "Help",
                       .shortcut = {},
                       .run = [this, anchor] { owner_.OpenHelp(anchor); }});
  }
  palette_.Show(window_, Scale(56), std::move(entries), theme_, text_font_,
                icon_font_);
}

// The browser's actions (003), with their shortcuts in the settings, and
// the menu's commands that have none.
std::vector<PaletteEntry> BrowserWindow::PaletteActions() {
  std::vector<PaletteEntry> entries;
  for (const ShortcutAction& action : AllShortcutActions()) {
    entries.push_back(
        {.kind = PaletteItem::Kind::kAction,
         .title = std::string(action.label),
         .detail = "",
         .shortcut = ShortcutText(action.id),
         .run = [this, id = std::string(action.id)] { RunAction(id); }});
  }
  auto add = [&entries](const char* label, std::function<void()> run) {
    entries.push_back({.kind = PaletteItem::Kind::kAction,
                       .title = label,
                       .detail = "",
                       .shortcut = {},
                       .run = std::move(run)});
  };
  add("Addresses and more (autofill)",
      [this] { owner_.OpenSettings("brouk://settings/#global:autofill"); });
  add("Open-source licences", [this] { OpenInternalPage("brouk://credits/"); });
  // The dev tools' Utilities (027), each on its own.
  for (const DevToolsUtility& utility : DevToolsUtilities()) {
    entries.push_back({.kind = PaletteItem::Kind::kAction,
                       .title = std::string(utility.title),
                       .detail = "Utilities",
                       .shortcut = {},
                       .run = [this, id = std::string(utility.id)] {
                         if (Tab* tab = ActiveTab()) {
                           tab->ShowDevToolsUtility(id, std::nullopt);
                         }
                       }});
  }
  add("Exit", [this] { owner_.CloseAllWindows(); });
  return entries;
}

bool BrowserWindow::ActOnTab(TabId id, TaskPageAction action) {
  Tab* tab = FindTab(id);
  if (!tab) {
    return false;
  }
  switch (action) {
    case TaskPageAction::kGoTo:
      if (model_.ActivateTab(id)) {
        ModelChanged();
      }
      Activate();
      FocusActiveTab();
      break;
    case TaskPageAction::kPause:
      tab->SetPaused(true);
      break;
    case TaskPageAction::kResume:
      tab->SetPaused(false);
      break;
    case TaskPageAction::kUnload:
      // The shown tab stays loaded, as in Chrome.
      if (model_.active_id() != id) {
        tab->Unload();
      }
      break;
    case TaskPageAction::kMute:
    case TaskPageAction::kUnmute:
      tab->SetMuted(action == TaskPageAction::kMute);
      break;
    case TaskPageAction::kReload:
      tab->Reload();
      break;
    case TaskPageAction::kDevTools:
      if (model_.ActivateTab(id)) {
        ModelChanged();
      }
      Activate();
      tab->SetDevToolsOn(true);
      break;
  }
  return true;
}

bool BrowserWindow::CanBookmark(const Tab* tab) const {
  if (!tab || kind_ != Kind::kNormal || tab->internal() || tab->closing()) {
    return false;
  }
  const std::string& url = tab->url();
  return url.starts_with("http://") || url.starts_with("https://") ||
         url.starts_with("file:");
}

void BrowserWindow::FaviconsChanged() {
  if (bookmarks_bar_ && bookmarks_bar_shown_) {
    bookmarks_bar_->Redraw();
  }
}

void BrowserWindow::OnTabBrowserCreated(Tab& tab) {
  // CEF focuses a browser it creates; a new tab's keyboard belongs in the
  // address bar (Chrome), now and once CEF has finished creating it.
  auto refocus = [this](const Tab& created) {
    if (&created == ActiveTab() && kind_ == Kind::kNormal && active_ &&
        IsBlank(created.url()) && created.FocusInTab()) {
      FocusAddressBar();
    }
  };
  refocus(tab);
  std::weak_ptr<int> alive = alive_;
  const TabId id = tab.id();
  CefPostTask(TID_UI, new FunctionTask([this, alive, id, refocus] {
                if (alive.expired()) {
                  return;
                }
                if (const Tab* created = FindTab(id)) {
                  refocus(*created);
                }
              }));
}

bool BrowserWindow::TabKeepsFocusOnNavigation(const Tab& tab) {
  // A new tab's page loading must not take the keyboard from the address
  // bar (as on macOS and in Chrome).
  return &tab == ActiveTab() && GetFocus() == address_;
}

void BrowserWindow::OnTabFaviconStored(Tab& tab) {
  if (FaviconCache* favicons = owner_.Favicons()) {
    favicons->IconChanged(tab.profile(), tab.url());
  }
}

void BrowserWindow::BookmarksChanged() {
  UpdateIndicators();
  UpdateBookmarksBar();
}

bool BrowserWindow::BookmarksBarShown() {
  if (!bookmarks_bar_ || fullscreen_ || !owner_.Bookmarks()) {
    return false;
  }
  if (owner_.BookmarksBarAlwaysShown()) {
    return true;
  }
  // By default on the new tab page only, as in Chrome (011).
  const Tab* tab = ActiveTab();
  return tab && !tab->internal() && IsBlank(tab->url());
}

void BrowserWindow::UpdateBookmarksBar() {
  if (!bookmarks_bar_) {
    return;
  }
  const bool shown = BookmarksBarShown();
  if (shown) {
    const Tab* tab = ActiveTab();
    bookmarks_bar_->Update(owner_.Bookmarks()->model(),
                           tab ? tab->profile() : owner_.DefaultProfile(),
                           theme_, text_font_, icon_font_, owner_.Favicons());
  }
  if (shown != bookmarks_bar_shown_) {
    bookmarks_bar_shown_ = shown;
    bookmarks_bar_->SetVisible(shown);
    Layout();
  }
}

void BrowserWindow::ShowBookmarkDialog(BookmarkDialog::Options options,
                                       const RECT& anchor,
                                       BookmarkDialog::Done done) {
  BookmarkStore* store = owner_.Bookmarks();
  if (!store || bookmark_dialog_) {
    MessageBeep(MB_OK);
    return;
  }
  bookmark_dialog_ = std::make_unique<BookmarkDialog>(
      window_, *store, std::move(options), theme_, text_font_,
      [this, done = std::move(done)](BookmarkDialog::Answer answer,
                                     const BookmarkDialogValues& values) {
        done(answer, values);
        CloseBookmarkDialog();
      });
  bookmark_dialog_->ShowBelow(anchor);
}

RECT BrowserWindow::CursorAnchor() const {
  POINT cursor = {};
  GetCursorPos(&cursor);
  // The dialog's right edge at the anchor's: start at the mouse.
  const int width = Scale(380);
  return {cursor.x, cursor.y, cursor.x + width, cursor.y};
}

void BrowserWindow::OpenAllBookmarks(BookmarkId folder) {
  BookmarkStore* store = owner_.Bookmarks();
  const BookmarkItem* item = store ? store->model().Find(folder) : nullptr;
  if (!item || !item->folder) {
    return;
  }
  const Tab* active = ActiveTab();
  const ProfileId profile =
      active ? active->profile() : owner_.DefaultProfile();
  bool first = true;
  for (BookmarkId child : std::vector<BookmarkId>(item->children)) {
    const BookmarkItem* inner = store->model().Find(child);
    if (inner && !inner->folder && store->model().IsVisibleIn(child, profile)) {
      OpenBookmark(child, first ? BookmarkOpen::kForegroundTab
                                : BookmarkOpen::kBackgroundTab);
      first = false;
    }
  }
}

void BrowserWindow::EditBookmark(BookmarkId id) {
  BookmarkStore* store = owner_.Bookmarks();
  const BookmarkItem* item = store ? store->model().Find(id) : nullptr;
  if (!item || BookmarkModel::IsRoot(id)) {
    return;
  }
  const Tab* active = ActiveTab();
  BookmarkDialog::Options options;
  options.kind = item->folder ? BookmarkDialog::Kind::kFolder
                              : BookmarkDialog::Kind::kBookmark;
  options.title = item->folder ? L"Edit folder" : L"Edit bookmark";
  options.values = {.name = item->name,
                    .url = item->url,
                    .folder = item->parent,
                    .profile = store->model().EffectiveProfile(id)};
  options.active_profile = active ? active->profile() : owner_.DefaultProfile();
  options.editing = id;
  options.profiles = owner_.ProfileList();
  ShowBookmarkDialog(
      std::move(options), CursorAnchor(),
      [store, id](BookmarkDialog::Answer answer,
                  const BookmarkDialogValues& values) {
        if (answer != BookmarkDialog::Answer::kKeep ||
            !store->model().Find(id)) {
          return;
        }
        store->Change([&](BookmarkModel& model) {
          const BookmarkItem* changed = model.Find(id);
          if (!values.name.empty() && changed->name != values.name) {
            model.Rename(id, values.name);
          }
          if (!changed->folder && changed->url != values.url) {
            model.SetUrl(id, values.url);  // Invalid addresses are refused.
          }
          if (values.folder > 0 && changed->parent != values.folder &&
              model.Find(values.folder)) {
            model.Move(id, values.folder, BookmarkModel::kEnd);
          }
          if (model.InheritedProfile(id).empty() &&
              model.Find(id)->profile != values.profile) {
            model.SetProfile(id, values.profile);
          }
        });
      });
}

void BrowserWindow::RemoveBookmark(BookmarkId id) {
  BookmarkStore* store = owner_.Bookmarks();
  const BookmarkItem* item = store ? store->model().Find(id) : nullptr;
  if (!item) {
    return;
  }
  const bool folder = item->folder;
  store->Remove({id});
  // From the bar's menu: the notice where the menu was.
  POINT cursor = {};
  GetCursorPos(&cursor);
  OfferUndoRemove(folder ? L"Folder deleted" : L"Bookmark deleted",
                  {cursor.x, cursor.y, cursor.x + 1, cursor.y + 1});
}

void BrowserWindow::OfferUndoRemove(const wchar_t* message,
                                    const RECT& anchor) {
  BookmarkStore* store = owner_.Bookmarks();
  if (!store || !store->CanUndoRemove()) {
    return;
  }
  std::weak_ptr<int> alive = alive_;
  undo_notice_.Show(
      window_, anchor, message, L"Undo",
      [this, alive] {
        if (alive.expired()) {
          return;
        }
        // Also undone on the manager page (Ctrl+Z), as on macOS.
        if (BookmarkStore* current = owner_.Bookmarks();
            current && current->CanUndoRemove()) {
          current->UndoRemove();
        }
      },
      theme_, text_font_);
}

void BrowserWindow::AddBookmark(BookmarkId folder, std::size_t index) {
  const Tab* active = ActiveTab();
  BookmarkDialog::Options options;
  options.kind = BookmarkDialog::Kind::kBookmark;
  options.title = L"Add bookmark";
  // The current page, as Chrome fills it in.
  const bool page = CanBookmark(active);
  options.values = {.name = page ? active->title() : std::string(),
                    .url = page ? active->url() : std::string(),
                    .folder = folder,
                    .profile = active ? active->profile() : ProfileId()};
  options.active_profile = active ? active->profile() : owner_.DefaultProfile();
  options.profiles = owner_.ProfileList();
  BookmarkStore* store = owner_.Bookmarks();
  ShowBookmarkDialog(
      std::move(options), CursorAnchor(),
      [store, folder, index](BookmarkDialog::Answer answer,
                             const BookmarkDialogValues& values) {
        if (answer != BookmarkDialog::Answer::kKeep) {
          return;
        }
        bool added = false;
        store->Change([&](BookmarkModel& model) {
          added = model
                      .AddBookmark(
                          values.folder,
                          values.folder == folder ? index : BookmarkModel::kEnd,
                          values.name.empty() ? values.url : values.name,
                          values.url, values.profile, NowSeconds())
                      .ok();
        });
        if (!added) {
          MessageBeep(MB_ICONWARNING);  // Not a valid address.
        }
      });
}

void BrowserWindow::AddBookmarkFolder(BookmarkId folder, std::size_t index) {
  const Tab* active = ActiveTab();
  BookmarkDialog::Options options;
  options.kind = BookmarkDialog::Kind::kNewFolder;
  options.title = L"Add folder";
  options.values = {.name = "New folder",
                    .url = "",
                    .folder = folder,
                    .profile = ProfileId()};
  options.active_profile = active ? active->profile() : owner_.DefaultProfile();
  options.profiles = owner_.ProfileList();
  BookmarkStore* store = owner_.Bookmarks();
  ShowBookmarkDialog(
      std::move(options), CursorAnchor(),
      [store, folder, index](BookmarkDialog::Answer answer,
                             const BookmarkDialogValues& values) {
        if (answer != BookmarkDialog::Answer::kKeep) {
          return;
        }
        store->Change([&](BookmarkModel& model) {
          model.AddFolder(values.folder,
                          values.folder == folder ? index : BookmarkModel::kEnd,
                          values.name.empty() ? "New folder" : values.name,
                          values.profile, NowSeconds());
        });
      });
}

void BrowserWindow::MoveBookmark(BookmarkId id,
                                 BookmarkId parent,
                                 std::size_t index) {
  if (BookmarkStore* store = owner_.Bookmarks()) {
    store->Change([&](BookmarkModel& model) { model.Move(id, parent, index); });
  }
}

void BrowserWindow::ShowBookmarkManager() {
  OpenInternalPage("brouk://bookmarks/");
}

void BrowserWindow::DropLink(const std::string& url,
                             const std::string& title,
                             BookmarkId parent,
                             std::size_t index) {
  BookmarkStore* store = owner_.Bookmarks();
  if (!store || !store->model().Find(parent)) {
    return;
  }
  const Tab* active = ActiveTab();
  // Linked to the active tab's profile like other new bookmarks (011),
  // unless the folder decides the profile.
  const ProfileId profile =
      active ? active->profile() : owner_.DefaultProfile();
  store->Change([&](BookmarkModel& model) {
    model.AddBookmark(
        parent, index, title.empty() ? url : title, url,
        model.EffectiveProfile(parent).empty() ? profile : ProfileId(),
        NowSeconds());
  });
}

void BrowserWindow::ToggleBookmarksBar() {
  owner_.SetBookmarksBarAlwaysShown(!owner_.BookmarksBarAlwaysShown());
}

bool BrowserWindow::BookmarksBarAlwaysShown() {
  return owner_.BookmarksBarAlwaysShown();
}

RECT BrowserWindow::StarScreenRect() const {
  RECT anchor = {};
  if (HasVisibleStyle(star_)) {
    GetWindowRect(star_, &anchor);
  } else {
    anchor = address_field_;
    MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
  }
  return anchor;
}

// Ctrl+D and the star: bookmarks the page at once (as Chrome does) and
// opens the bubble; on a bookmarked page the bubble edits that bookmark.
void BrowserWindow::BookmarkPage() {
  Tab* tab = ActiveTab();
  BookmarkStore* store = owner_.Bookmarks();
  if (!store || !CanBookmark(tab) || bookmark_dialog_) {
    MessageBeep(MB_OK);
    return;
  }
  const ProfileId profile = tab->profile();
  const std::string url = tab->url();
  const std::vector<BookmarkId> existing =
      store->model().BookmarksWithUrl(url, profile);
  BookmarkId bookmark = existing.empty() ? 0 : existing.front();
  const bool added = bookmark == 0;
  if (added) {
    BookmarkId folder = store->last_used_folder();
    if (!store->model().Find(folder) ||
        !store->model().IsVisibleIn(folder, profile)) {
      folder = BookmarkModel::kBarId;
    }
    const std::string title = tab->title().empty() ? url : tab->title();
    store->Change([&](BookmarkModel& model) {
      // Linked to the tab's profile unless the user picks General (011).
      Result<BookmarkId> id = model.AddBookmark(
          folder, BookmarkModel::kEnd, title, url, profile, NowSeconds());
      if (id) {
        bookmark = id.value();
      }
    });
  }
  ShowBookmarkBubble(bookmark, added, profile);
}

void BrowserWindow::ShowBookmarkBubble(BookmarkId bookmark,
                                       bool added,
                                       const ProfileId& profile) {
  BookmarkStore* store = owner_.Bookmarks();
  const BookmarkItem* item = store ? store->model().Find(bookmark) : nullptr;
  if (!item || bookmark_dialog_) {
    MessageBeep(MB_OK);
    return;
  }
  BookmarkDialog::Options options;
  options.kind = BookmarkDialog::Kind::kBubble;
  options.title = added ? L"Bookmark added" : L"Edit bookmark";
  options.values = {.name = item->name,
                    .url = item->url,
                    .folder = item->parent,
                    .profile = store->model().EffectiveProfile(bookmark)};
  options.active_profile = profile;
  options.profiles = owner_.ProfileList();
  bookmark_dialog_ = std::make_unique<BookmarkDialog>(
      window_, *store, std::move(options), theme_, text_font_,
      [this, store, bookmark, profile](BookmarkDialog::Answer answer,
                                       const BookmarkDialogValues& values) {
        const bool new_folder = answer == BookmarkDialog::Answer::kNewFolder;
        if (new_folder) {
          answer = BookmarkDialog::Answer::kKeep;
        }
        if (answer == BookmarkDialog::Answer::kRemove) {
          store->Remove({bookmark});
          RECT star = {};
          GetWindowRect(star_, &star);
          OfferUndoRemove(L"Bookmark removed", star);
        } else if (answer == BookmarkDialog::Answer::kKeep &&
                   store->model().Find(bookmark)) {
          // Closing keeps the bookmark (011) with what was changed.
          store->Change([&](BookmarkModel& model) {
            const BookmarkItem* changed = model.Find(bookmark);
            if (changed->name != values.name && !values.name.empty()) {
              model.Rename(bookmark, values.name);
            }
            if (values.folder > 0 && changed->parent != values.folder &&
                model.Find(values.folder)) {
              model.Move(bookmark, values.folder, BookmarkModel::kEnd);
            }
            if (model.InheritedProfile(bookmark).empty() &&
                model.Find(bookmark)->profile != values.profile) {
              model.SetProfile(bookmark, values.profile);
            }
          });
          if (values.folder > 0 && store->model().Find(values.folder)) {
            store->set_last_used_folder(values.folder);
          }
        }
        CloseBookmarkDialog();
        if (new_folder) {
          // After this dialog has closed.
          std::weak_ptr<int> alive = alive_;
          CefPostTask(TID_UI, new FunctionTask([this, alive, bookmark, profile,
                                                values] {
                        if (!alive.expired()) {
                          AskNewFolderFor(bookmark, values, profile);
                        }
                      }));
        }
      });
  bookmark_dialog_->ShowBelow(StarScreenRect());
}

// The bubble's "New folder…": the folder's name, parent and profile; the
// bookmark goes into it and the bubble comes back, as on macOS.
void BrowserWindow::AskNewFolderFor(BookmarkId bookmark,
                                    const BookmarkDialogValues& values,
                                    const ProfileId& profile) {
  BookmarkStore* store = owner_.Bookmarks();
  if (!store || !store->model().Find(bookmark)) {
    return;
  }
  BookmarkDialog::Options options;
  options.kind = BookmarkDialog::Kind::kNewFolder;
  options.title = L"New folder";
  options.values = {.name = "New folder",
                    .url = "",
                    .folder = values.folder,
                    .profile = values.profile};
  options.active_profile = profile;
  options.profiles = owner_.ProfileList();
  ShowBookmarkDialog(
      std::move(options), StarScreenRect(),
      [this, store, bookmark, profile](BookmarkDialog::Answer answer,
                                       const BookmarkDialogValues& folder) {
        if (answer == BookmarkDialog::Answer::kKeep &&
            store->model().Find(bookmark)) {
          store->Change([&](BookmarkModel& model) {
            Result<BookmarkId> added = model.AddFolder(
                folder.folder, BookmarkModel::kEnd,
                folder.name.empty() ? "New folder" : folder.name,
                folder.profile, NowSeconds());
            if (added) {
              model.Move(bookmark, added.value(), BookmarkModel::kEnd);
              store->set_last_used_folder(added.value());
            }
          });
        }
        // Back to the bubble, also after Cancel.
        std::weak_ptr<int> alive = alive_;
        CefPostTask(TID_UI, new FunctionTask([this, alive, bookmark, profile] {
                      if (!alive.expired()) {
                        ShowBookmarkBubble(bookmark, false, profile);
                      }
                    }));
      });
}

// Ctrl+Shift+D: the tabs of the active tab's profile into a new folder.
void BrowserWindow::BookmarkAllTabs() {
  Tab* active = ActiveTab();
  BookmarkStore* store = owner_.Bookmarks();
  if (!active || !store || kind_ != Kind::kNormal || bookmark_dialog_) {
    MessageBeep(MB_OK);
    return;
  }
  const ProfileId profile = active->profile();
  std::vector<std::pair<std::string, std::string>> pages;
  for (std::size_t i = 0; i < model_.count(); ++i) {
    const Tab* tab = FindTab(model_.id_at(i));
    if (tab && tab->profile() == profile && CanBookmark(tab)) {
      pages.emplace_back(tab->title().empty() ? tab->url() : tab->title(),
                         tab->url());
    }
  }
  if (pages.empty()) {
    MessageBeep(MB_OK);
    return;
  }
  BookmarkId folder = store->last_used_folder();
  if (!store->model().Find(folder) ||
      !store->model().IsVisibleIn(folder, profile)) {
    folder = BookmarkModel::kBarId;
  }
  BookmarkDialog::Options options;
  options.kind = BookmarkDialog::Kind::kNewFolder;
  options.title = L"Bookmark all tabs";
  options.values = {
      .name = "", .url = "", .folder = folder, .profile = profile};
  options.active_profile = profile;
  options.profiles = owner_.ProfileList();
  bookmark_dialog_ = std::make_unique<BookmarkDialog>(
      window_, *store, std::move(options), theme_, text_font_,
      [this, store, pages](BookmarkDialog::Answer answer,
                           const BookmarkDialogValues& values) {
        if (answer == BookmarkDialog::Answer::kKeep) {
          const std::int64_t now = NowSeconds();
          store->Change([&](BookmarkModel& model) {
            Result<BookmarkId> created =
                model.AddFolder(values.folder, BookmarkModel::kEnd,
                                values.name.empty() ? "Tabs" : values.name,
                                values.profile, now);
            if (!created) {
              return;
            }
            for (const auto& [name, url] : pages) {
              // Inside the folder, the pages follow its link.
              model.AddBookmark(created.value(), BookmarkModel::kEnd, name, url,
                                ProfileId(), now);
            }
          });
          store->set_last_used_folder(values.folder);
        }
        CloseBookmarkDialog();
      });
  bookmark_dialog_->ShowBelow(StarScreenRect());
}

void BrowserWindow::CloseBookmarkDialog() {
  // Deleted from a task: this runs inside the dialog.
  std::shared_ptr<BookmarkDialog> closed(bookmark_dialog_.release());
  CefPostTask(TID_UI, new FunctionTask([closed] {}));
  if (!closing_) {
    SetForegroundWindow(window_);
    FocusActiveTab();
  }
}

void BrowserWindow::AppendBookmarkMenu(HMENU menu,
                                       BookmarkId folder,
                                       const ProfileId& profile,
                                       std::vector<BookmarkId>& ids) {
  const BookmarkModel& model = owner_.Bookmarks()->model();
  const BookmarkItem* parent = model.Find(folder);
  if (!parent) {
    return;
  }
  bool any = false;
  for (BookmarkId child : parent->children) {
    const BookmarkItem* item = model.Find(child);
    if (!item || !model.IsVisibleIn(child, profile)) {
      continue;
    }
    any = true;
    if (item->folder) {
      HMENU submenu = CreatePopupMenu();
      AppendBookmarkMenu(submenu, child, profile, ids);
      AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu),
                  MenuText(item->name).c_str());
      continue;
    }
    const UINT command = kFirstBookmarkCommand + static_cast<UINT>(ids.size());
    AppendMenuW(menu, MF_STRING, command,
                MenuText(item->name.empty() ? item->url : item->name).c_str());
    ids.push_back(child);
    // The site's icon (011), kept until the menu closes.
    if (FaviconCache* favicons = owner_.Favicons()) {
      Favicon icon = favicons->CopyOf(
          profile, item->url,
          GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(window_)));
      if (!icon.empty()) {
        MENUITEMINFOW info = {};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_BITMAP;
        info.hbmpItem = icon.bitmap();
        SetMenuItemInfoW(menu, command, FALSE, &info);
        menu_icons_.push_back(std::move(icon));
      }
    }
  }
  if (!any) {
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"(empty)");
  }
}

void BrowserWindow::OpenBookmark(BookmarkId id, BookmarkOpen how) {
  BookmarkStore* store = owner_.Bookmarks();
  const BookmarkItem* item = store ? store->model().Find(id) : nullptr;
  if (!item || item->folder || item->url.empty()) {
    return;
  }
  const std::string url = item->url;
  Tab* active = ActiveTab();
  const ProfileId linked = store->model().EffectiveProfile(id);
  ProfileId profile = !linked.empty() ? linked
                      : active        ? active->profile()
                                      : owner_.DefaultProfile();
  const auto& profiles = owner_.ProfileList();
  if (std::ranges::none_of(profiles, [&profile](const ProfileInfo& p) {
        return p.id == profile;
      })) {
    profile = owner_.DefaultProfile();
  }
  if (how == BookmarkOpen::kNewWindow) {
    owner_.OpenWindow(url, profile);
    return;
  }
  if (how == BookmarkOpen::kCurrentTab && active && !active->internal() &&
      kind_ == Kind::kNormal && active->profile() == profile) {
    active->MarkNextVisitBookmark();
    active->Navigate(url);
    active->Focus();
    return;
  }
  const bool activate = how != BookmarkOpen::kBackgroundTab;
  Tab* tab = active && active->profile() == profile
                 ? InsertTabFromOpener(active, activate)
                 : nullptr;
  if (tab) {
    tab->MarkNextVisitBookmark();
    tab->CreateBrowser(url, owner_.RequestContext(profile));
    if (activate) {
      FocusActiveTab();
    }
    return;
  }
  OpenTab(url, activate, profile);
}

// A general bookmark opens in the manager tab's profile, a linked one in
// its own (a new tab when the manager tab is in another profile).
void BrowserWindow::OpenBookmarkFromTab(TabId from,
                                        BookmarkId id,
                                        bool new_tab) {
  BookmarkStore* store = owner_.Bookmarks();
  const BookmarkItem* item = store ? store->model().Find(id) : nullptr;
  if (!item || item->folder || item->url.empty()) {
    return;
  }
  const ProfileId linked = store->model().EffectiveProfile(id);
  OpenPageFromTab(from, linked.empty() ? ProfileOfTab(from) : linked, item->url,
                  new_tab, L"From Bookmarks", /*bookmark=*/true);
}

DownloadService* BrowserWindow::TabDownloads() {
  return owner_.Downloads();
}

bool BrowserWindow::TabAskWhereToSaveDownloads() {
  return owner_.AskWhereToSaveDownloads();
}

DownloadTarget BrowserWindow::TabReserveDownloadPath(
    const std::string& suggested,
    const ProfileId& profile) {
  return owner_.ReserveDownloadPath(suggested, profile);
}

void BrowserWindow::TabReleaseDownloadPath(const std::string& path) {
  owner_.ReleaseDownloadPath(path);
}

PasswordManager* BrowserWindow::TabPasswords() {
  return owner_.Passwords();
}

std::shared_ptr<ProxyLoginService> BrowserWindow::TabProxyLogins() {
  return owner_.ProxyLogins();
}

std::optional<ProxyErrorPage> BrowserWindow::TabProxyErrorPage(
    Tab& tab,
    const std::string& url) {
  return owner_.ProxyError(tab.profile(), url);
}

void BrowserWindow::TabTunnelAction(Tab& tab, bool connect) {
  owner_.TunnelAction(tab.profile(),
                      connect ? BrowserWindowOwner::TunnelCommand::kConnect
                              : BrowserWindowOwner::TunnelCommand::kShowLog,
                      *this);
}

void BrowserWindow::ShowTabPasswordList(
    Tab& tab,
    const std::vector<PasswordMenuItem>& items,
    const std::optional<RECT>& field,
    PasswordMenuDone done) {
  ClosePasswordList();
  // Only the shown tab's page has the keyboard; the key icon is its too.
  if (ActiveTab() != &tab || IsIconic(window_) || closing_) {
    done(-1);
    return;
  }
  RECT anchor = {};
  if (field) {
    anchor = *field;
  } else {
    anchor = KeyScreenRect();
    anchor.right = anchor.left + 1;  // The list's own width, as on macOS.
  }
  if (!password_list_) {
    password_list_ = std::make_unique<PasswordDropDown>(window_);
  }
  password_list_tab_ = tab.id();
  std::weak_ptr<int> alive = alive_;
  password_list_->Show(items, anchor, theme_, text_font_, icon_font_,
                       [this, alive, done = std::move(done)](int index) {
                         if (!alive.expired()) {
                           password_list_tab_.reset();
                         }
                         done(index);
                       });
}

void BrowserWindow::HideTabPasswordList(Tab& tab) {
  if (password_list_tab_ == tab.id()) {
    ClosePasswordList();
  }
}

bool BrowserWindow::TabPasswordListKey(Tab& tab, int key) {
  return password_list_ && password_list_tab_ == tab.id() &&
         password_list_->HandleKey(key);
}

void BrowserWindow::ClosePasswordList() {
  if (password_list_) {
    password_list_->Close();
  }
  password_list_tab_.reset();
}

RECT BrowserWindow::KeyScreenRect() const {
  RECT anchor = {};
  if (HasVisibleStyle(key_)) {
    GetWindowRect(key_, &anchor);
  } else {
    anchor = address_field_;
    MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
  }
  return anchor;
}

void BrowserWindow::ShowTabPasswordPrompt(Tab& tab,
                                          const PasswordPrompt& prompt,
                                          PasswordPromptDone done) {
  // Reachable later from the key icon, as on macOS.
  if (ActiveTab() != &tab || IsIconic(window_) || closing_ ||
      !IsWindowVisible(window_) || password_prompt_) {
    if (ActiveTab() != &tab) {
      password_prompt_tab_ = tab.id();
    }
    done(PasswordPromptAnswer{});
    return;
  }
  ClosePasswordList();
  UpdateIndicators();
  password_prompt_ = std::make_unique<PasswordPromptBubble>(
      window_, prompt, theme_, text_font_, icon_font_,
      [this, done = std::move(done)](PasswordPromptAnswer answer) {
        ClosePasswordPrompt();
        done(std::move(answer));
      });
  password_prompt_->ShowBelow(KeyScreenRect());
}

void BrowserWindow::ClosePasswordPrompt() {
  // Deleted from a task: this runs inside the prompt.
  std::shared_ptr<PasswordPromptBubble> closed(password_prompt_.release());
  CefPostTask(TID_UI, new FunctionTask([closed] {}));
  if (!closing_) {
    FocusActiveTab();
  }
}

void BrowserWindow::OnTabPasswordIconChanged(Tab& tab) {
  if (ActiveTab() == &tab) {
    UpdateIndicators();
  }
}

void BrowserWindow::OpenTabPasswordsPage(Tab& /*tab*/) {
  OpenInternalPage("brouk://passwords/");
}

CefRefPtr<CefRequestContext> BrowserWindow::TabDevToolsContext() {
  // The DevTools frontend runs with the internal pages, as on macOS.
  return owner_.InternalContext();
}

DevToolsPreferences* BrowserWindow::TabDevToolsPreferences() {
  return owner_.DevToolsPrefs();
}

std::string BrowserWindow::TabDockPosition() {
  return owner_.DockPosition();
}

int BrowserWindow::TabDockSize() {
  return owner_.DockSize();
}

// The dock's place is shared by all tabs and remembered (006): stored as
// settings, which apply it to every window.
void BrowserWindow::SetTabDockPosition(const std::string& position) {
  owner_.SetDockPosition(position);
}

void BrowserWindow::SetTabDockSize(int size) {
  owner_.SetDockSize(size);
}

std::string BrowserWindow::TabSecretHeaderNames() {
  return owner_.SecretHeaderNames();
}

ToolsHost::SecurityCheckConfig BrowserWindow::TabSecurityCheck(
    const ProfileId& profile) {
  return owner_.SecurityCheck(profile);
}

ToolsHost::Rules BrowserWindow::TabRequestRules(const ProfileId& profile) {
  return owner_.RequestRules(profile);
}

std::optional<Error> BrowserWindow::SetTabRequestRules(const ProfileId& profile,
                                                       RequestRuleSet rules) {
  return owner_.SetRequestRules(profile, std::move(rules));
}

void BrowserWindow::OnTabDevToolsChanged(Tab& tab) {
  if (ActiveTab() == &tab) {
    UpdateDevToolsToggle();
  }
}

void BrowserWindow::TabBrowserCount(int delta) {
  owner_.BrowserCount(delta);
}

void BrowserWindow::InspectPage(CefRefPtr<CefBrowser> page,
                                const std::wstring& title,
                                std::optional<POINT> at) {
  owner_.InspectPage(std::move(page), title, at);
}

void BrowserWindow::ApplyDevToolsSettings() {
  const std::string position = owner_.DockPosition();
  const int size = owner_.DockSize();
  for (const auto& [id, tab] : tabs_) {
    tab->SetDockPlace(position, size);
  }
  if (devtools_ && devtools_on_left_ != owner_.DevToolsToggleOnLeft()) {
    devtools_on_left_ = !devtools_on_left_;
    Layout();
  }
}

void BrowserWindow::RequestRulesChanged(const ProfileId& profile,
                                        const RequestRuleSet& rules) {
  for (const auto& [id, tab] : tabs_) {
    if (tab->profile() == profile) {
      tab->RequestRulesChanged(rules);
    }
  }
}

void BrowserWindow::UpdateDevToolsToggle() {
  if (!devtools_) {
    return;
  }
  const Tab* tab = ActiveTab();
  const bool on = tab && tab->devtools_on();
  // A request rule changed this page: never invisible (006).
  const bool ruled = on && tab->rules_affected_page();
  SetAccessibleName(devtools_,
                    ruled ? L"Developer tools for this tab, on, request rules "
                            L"changed this page"
                    : on  ? L"Developer tools for this tab, on"
                          : L"Developer tools for this tab, off");
  InvalidateRect(devtools_, nullptr, FALSE);
}

void BrowserWindow::DrawDevToolsToggle(const DRAWITEMSTRUCT& item) {
  const Tab* tab = ActiveTab();
  const bool on = tab && tab->devtools_on();
  const bool ruled = on && tab->rules_affected_page();
  const bool pressed = (item.itemState & ODS_SELECTED) != 0;
  SetDCBrushColor(item.hDC, pressed || on ? theme_.hover : theme_.toolbar);
  FillRect(item.hDC, &item.rcItem,
           static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  HGDIOBJ previous = SelectObject(item.hDC, icon_font_);
  SetBkMode(item.hDC, TRANSPARENT);
  // On: in the accent colour, so the state is visible at once (as macOS).
  SetTextColor(item.hDC, ruled ? (theme_.dark ? RGB(0xFF, 0xB9, 0x4D)
                                              : RGB(0xB3, 0x5C, 0x00))
                         : on  ? GetSysColor(COLOR_HIGHLIGHT)
                               : theme_.text);
  RECT area = item.rcItem;
  DrawTextW(item.hDC, kDevToolsGlyph, -1, &area,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  SelectObject(item.hDC, previous);
}

AdblockService* BrowserWindow::TabAdblock() {
  return owner_.Adblock();
}

void BrowserWindow::OnTabAdblockChanged(Tab& tab) {
  if (ActiveTab() == &tab) {
    UpdateShield();
  }
}

std::string BrowserWindow::TabAdblockListName(const std::string& list_id) {
  AdblockService* service = owner_.Adblock();
  return service ? service->ListName(list_id) : list_id;
}

void BrowserWindow::AllowAdblockSiteFromTab(Tab& tab, const std::string& url) {
  const std::string host = HostOfUrl(url);
  if (host.empty()) {
    return;
  }
  owner_.SetAdblockSite(host, true, tab.profile());
  tab.Navigate(url);
}

void BrowserWindow::AddTabAdblockRule(Tab& tab, const std::string& rule) {
  std::weak_ptr<int> alive = alive_;
  const TabId id = tab.id();
  owner_.AddAdblockRule(rule, [this, alive, id] {
    if (Tab* reloaded = alive.expired() ? nullptr : FindTab(id)) {
      reloaded->Reload();
    }
  });
}

bool BrowserWindow::AdblockSiteEnabled(const Tab* tab) const {
  AdblockService* service = owner_.Adblock();
  if (!service || !tab) {
    return false;
  }
  std::shared_ptr<const ProfileAdblockPolicy> policy =
      service->PolicyFor(tab->profile());
  return policy && policy->enabled &&
         !MatchesAnyPattern(policy->allowlist, tab->url());
}

void BrowserWindow::UpdateShield() {
  if (!shield_) {
    return;
  }
  const Tab* tab = ActiveTab();
  const bool shown = !fullscreen_ && owner_.Adblock() && CanBookmark(tab);
  if (shown) {
    const bool on = AdblockSiteEnabled(tab);
    const int count = tab->adblock_blocked_count();
    const std::wstring name =
        on ? std::to_wstring(count) + L" blocked on this page"
           : L"Ad blocking is off for this site";
    SetAccessibleName(shield_, name.c_str());
    InvalidateRect(shield_, nullptr, FALSE);
  }
  if (shown != HasVisibleStyle(shield_)) {
    ShowWindow(shield_, shown ? SW_SHOWNA : SW_HIDE);
    Layout();
  }
}

// The shield in the accent colour with the blocked count, as on macOS;
// dimmed and without a count when blocking is off for the site.
void BrowserWindow::DrawShieldButton(const DRAWITEMSTRUCT& item) {
  const bool pressed = (item.itemState & ODS_SELECTED) != 0;
  SetDCBrushColor(item.hDC, pressed ? theme_.hover : theme_.toolbar);
  FillRect(item.hDC, &item.rcItem,
           static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  const Tab* tab = ActiveTab();
  const bool on = AdblockSiteEnabled(tab);
  const int count = tab ? tab->adblock_blocked_count() : 0;
  SetBkMode(item.hDC, TRANSPARENT);
  SetTextColor(item.hDC, on ? GetSysColor(COLOR_HIGHLIGHT) : theme_.separator);
  HGDIOBJ previous = SelectObject(item.hDC, icon_font_);
  RECT glyph = item.rcItem;
  if (on && count > 0) {
    glyph.right = glyph.left + (item.rcItem.bottom - item.rcItem.top);
  }
  DrawTextW(item.hDC, kShieldGlyph, -1, &glyph,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  if (on && count > 0) {
    SelectObject(item.hDC, text_font_);
    SetTextColor(item.hDC, theme_.text);
    RECT number = {glyph.right - Scale(4), item.rcItem.top, item.rcItem.right,
                   item.rcItem.bottom};
    const std::wstring text = count > 999 ? L"999+" : std::to_wstring(count);
    DrawTextW(item.hDC, text.c_str(), -1, &number,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  }
  SelectObject(item.hDC, previous);
}

void BrowserWindow::ShowAdblockPopup() {
  Tab* tab = ActiveTab();
  AdblockService* service = owner_.Adblock();
  if (adblock_popup_.JustClosed() || !CanBookmark(tab) || !service) {
    return;
  }
  AdblockPopup::State state;
  state.host = HostOfUrl(tab->url());
  state.requests = tab->adblock_requests();
  std::shared_ptr<const ProfileAdblockPolicy> policy =
      service->PolicyFor(tab->profile());
  state.profile_enabled = policy && policy->enabled;
  state.site_enabled = AdblockSiteEnabled(tab);
  RECT anchor = {};
  GetWindowRect(shield_, &anchor);
  adblock_popup_.Show(window_, anchor, state, theme_, text_font_);
}

void BrowserWindow::PopupSetAdblockSiteEnabled(bool enabled) {
  Tab* tab = ActiveTab();
  const std::string host = tab ? HostOfUrl(tab->url()) : std::string();
  if (host.empty()) {
    return;
  }
  owner_.SetAdblockSite(host, !enabled, tab->profile());
  tab->Reload();
  UpdateShield();
}

void BrowserWindow::PopupAddAdblockRule(const std::string& rule) {
  if (Tab* tab = ActiveTab()) {
    AddTabAdblockRule(*tab, rule);
  }
}

void BrowserWindow::PopupShowBlockedRequests() {
  const Tab* tab = ActiveTab();
  if (!tab) {
    return;
  }
  adblock_requests_.reset();  // One at a time, for the latest page.
  std::weak_ptr<int> alive = alive_;
  adblock_requests_ = std::make_unique<AdblockRequestsWindow>(
      window_, HostOfUrl(tab->url()), tab->adblock_requests(),
      [this](const std::string& id) { return TabAdblockListName(id); },
      [this, alive] {
        if (alive.expired()) {
          return;
        }
        // Deleted from a task: this runs inside the window.
        std::shared_ptr<AdblockRequestsWindow> closed(
            adblock_requests_.release());
        CefPostTask(TID_UI, new FunctionTask([closed] {}));
      });
}

// The issue page of the first list that blocked something here (uBlock's
// form when none did), with the page's address filled in, as on macOS.
void BrowserWindow::PopupReportBrokenSite() {
  const Tab* tab = ActiveTab();
  if (!tab) {
    return;
  }
  std::string issues;
  for (const AdblockRequestInfo& info : tab->adblock_requests()) {
    const FilterListDef* list = FindBuiltinFilterList(info.list_id);
    if (info.blocked && list && !list->issues_url.empty()) {
      issues = list->issues_url;
      break;
    }
  }
  if (issues.empty()) {
    if (const FilterListDef* list = FindBuiltinFilterList("ublock-filters")) {
      issues = list->issues_url;
    }
  }
  std::string encoded;
  for (const unsigned char c : tab->url()) {
    if (std::isalnum(c) != 0 || c == '-' || c == '.' || c == '_' || c == '~') {
      encoded += static_cast<char>(c);
    } else {
      constexpr std::string_view kHex = "0123456789ABCDEF";
      encoded += '%';
      encoded += kHex[c >> 4];
      encoded += kHex[c & 0x0F];
    }
  }
  if (const std::size_t at = issues.find("{url}"); at != std::string::npos) {
    issues.replace(at, 5, encoded);
  }
  if (!issues.empty()) {
    OpenTabAfter(tab->id(), issues);
  }
}

void BrowserWindow::PopupStartElementPicker() {
  if (Tab* tab = ActiveTab()) {
    tab->StartElementPicker();
  }
}

void BrowserWindow::PopupOpenAdblockSettings() {
  // The settings page's fragment is "<scope>:<key>", as on macOS.
  const Tab* tab = ActiveTab();
  owner_.OpenSettings("brouk://settings/#" +
                      (tab ? tab->profile() : owner_.DefaultProfile()) +
                      ":adblock.enabled");
}

void BrowserWindow::PopupOpenAdblockHelp() {
  owner_.OpenHelp("adblock-shield");
}

AutofillManager* BrowserWindow::TabAutofill() {
  return owner_.Autofill();
}

void BrowserWindow::ShowTabAutofillPrompt(Tab& tab,
                                          const AutofillPrompt& prompt,
                                          AutofillPromptDone done) {
  // Only for the shown tab, as on macOS (else "Not now").
  if (ActiveTab() != &tab || IsIconic(window_) || closing_ ||
      !IsWindowVisible(window_) || autofill_prompt_ || password_prompt_) {
    done(AutofillPromptAnswer{});
    return;
  }
  ClosePasswordList();
  autofill_prompt_ = std::make_unique<AutofillPromptBubble>(
      window_, prompt, theme_, text_font_,
      [this, done = std::move(done)](AutofillPromptAnswer answer) {
        // Deleted from a task: this runs inside the prompt.
        std::shared_ptr<AutofillPromptBubble> closed(
            autofill_prompt_.release());
        CefPostTask(TID_UI, new FunctionTask([closed] {}));
        if (!closing_) {
          FocusActiveTab();
        }
        done(std::move(answer));
      });
  autofill_prompt_->ShowBelow(StarScreenRect());
}

void BrowserWindow::OpenTabAutofillSettings(Tab& /*tab*/) {
  // The settings page's fragment is "<scope>:<key>", as on macOS.
  owner_.OpenSettings("brouk://settings/#global:autofill");
}

void BrowserWindow::AskTabBitwardenPassword(
    Tab& /*tab*/,
    const BitwardenPasswordRequest& request,
    BitwardenPasswordSubmit submit,
    std::function<void()> cancelled) {
  if (bitwarden_dialog_ || closing_) {
    cancelled();  // One at a time; the other tab asks again later.
    return;
  }
  bitwarden_dialog_ = std::make_unique<BitwardenPasswordDialog>(
      window_, request, std::move(submit), std::move(cancelled), [this] {
        // Deleted from a task: this runs inside the dialog.
        std::shared_ptr<BitwardenPasswordDialog> closed(
            bitwarden_dialog_.release());
        CefPostTask(TID_UI, new FunctionTask([closed] {}));
        if (!closing_) {
          FocusActiveTab();
        }
      });
  bitwarden_dialog_->Show();
}

void BrowserWindow::ShowTabSignInDialog(Tab& /*tab*/,
                                        const HttpAuthDialog& dialog,
                                        HttpAuthDone done) {
  if (sign_in_dialog_ || closing_) {
    // One at a time: the request is cancelled (the page can be reloaded).
    done(std::nullopt);
    return;
  }
  sign_in_dialog_ = std::make_unique<SignInDialog>(
      window_, dialog,
      [this, done = std::move(done)](std::optional<HttpAuthAnswer> answer) {
        // Deleted from a task: this runs inside the dialog.
        std::shared_ptr<SignInDialog> closed(sign_in_dialog_.release());
        CefPostTask(TID_UI, new FunctionTask([closed] {}));
        if (!closing_) {
          FocusActiveTab();
        }
        done(std::move(answer));
      });
  sign_in_dialog_->Show();
}

void BrowserWindow::OnTabFullscreenChanged(Tab& tab, bool fullscreen) {
  if (fullscreen) {
    if (model_.active_id() != tab.id()) {
      tab.ExitFullscreen();
      return;
    }
    fullscreen_tab_ = tab.id();
    if (!fullscreen_) {
      fullscreen_for_page_ = true;
      SetFullscreen(true);
    }
    ShowFullscreenHint(L"Press Esc to exit full screen");
  } else if (fullscreen_tab_ == tab.id()) {
    fullscreen_tab_.reset();
    if (fullscreen_for_page_) {
      fullscreen_for_page_ = false;
      SetFullscreen(false);
    }
  }
}

void BrowserWindow::SetFullscreen(bool fullscreen) {
  if (fullscreen == fullscreen_) {
    return;
  }
  if (fullscreen) {
    saved_placement_ = {};
    saved_placement_.length = sizeof(saved_placement_);
    GetWindowPlacement(window_, &saved_placement_);
    saved_style_ = GetWindowLongPtrW(window_, GWL_STYLE);
    fullscreen_ = true;
    SetWindowLongPtrW(
        window_, GWL_STYLE,
        saved_style_ & ~static_cast<LONG_PTR>(WS_CAPTION | WS_THICKFRAME));
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST),
                    &monitor);
    const RECT& area = monitor.rcMonitor;
    SetWindowPos(window_, HWND_TOP, area.left, area.top, area.right - area.left,
                 area.bottom - area.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else {
    fullscreen_ = false;
    fullscreen_hint_.reset();
    SetWindowLongPtrW(window_, GWL_STYLE, saved_style_);
    SetWindowPlacement(window_, &saved_placement_);
    SetWindowPos(window_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                     SWP_FRAMECHANGED);
  }
  // The toolbar's controls; the tab strip is painted and hit-tested only
  // outside full screen.
  for (HWND control : {back_, forward_, reload_, menu_}) {
    if (kind_ == Kind::kNormal) {
      ShowWindow(control, fullscreen ? SW_HIDE : SW_SHOWNA);
    }
  }
  ShowWindow(address_, fullscreen ? SW_HIDE : SW_SHOWNA);
  if (fullscreen) {
    ShowWindow(zoom_, SW_HIDE);
    ShowWindow(popups_, SW_HIDE);
    ShowWindow(site_, SW_HIDE);
    site_info_popup_.Close();
  }
  UpdateIndicators();
  UpdateBookmarksBar();
  Layout();
  InvalidateRect(window_, nullptr, TRUE);
}

void BrowserWindow::ShowFullscreenHint(const wchar_t* text) {
  Tab* tab = ActiveTab();
  if (!tab) {
    return;
  }
  TabPanel::Content content;
  content.title = text;
  content.width = 300;
  // Over the page, inside its tab: Chromium's page would cover a panel next
  // to the tab.
  fullscreen_hint_ = std::make_unique<TabPanel>(
      tab->container(), theme_, std::move(content),
      [](const TabPanel::Answer&) {}, nullptr);
  SetTimer(window_, kFullscreenHintTimer, kFullscreenHintTime, nullptr);
}

int BrowserWindow::TabCountInProfile(const ProfileId& profile) const {
  int count = 0;
  for (const auto& [id, tab] : tabs_) {
    if (tab->profile() == profile && !tab->closing()) {
      ++count;
    }
  }
  return count;
}

void BrowserWindow::CloseTabsInProfile(const ProfileId& profile) {
  discarded_profiles_.insert(profile);  // Gone for good (005).
  std::erase_if(closed_snapshot_, [&profile](const ClosedTab& tab) {
    return tab.profile == profile;
  });
  std::vector<TabId> ids;
  for (const auto& [id, tab] : tabs_) {
    if (tab->profile() == profile) {
      ids.push_back(id);
    }
  }
  for (TabId id : ids) {
    CloseTab(id);
  }
}

bool BrowserWindow::UsesNetworkOfProfile(const ProfileId& profile) const {
  for (const auto& [id, tab] : tabs_) {
    if (tab->profile() == profile && !tab->closing() &&
        !tab->has_deferred_browser()) {
      return true;
    }
  }
  return false;
}

void BrowserWindow::ReloadFailedTabsInProfile(const ProfileId& profile) {
  for (const auto& [id, tab] : tabs_) {
    if (tab->profile() == profile) {
      tab->ReloadIfLoadFailed();
    }
  }
}

void BrowserWindow::TunnelsChanged() {
  ModelChanged();
  for (const auto& [id, tab] : tabs_) {
    tab->RefreshProxyError();
  }
}

void BrowserWindow::ShowTunnelDialog(TunnelDialog::Kind kind,
                                     std::wstring title,
                                     std::wstring message,
                                     std::wstring log,
                                     TunnelDialog::Done done) {
  if (tunnel_dialog_ || closing_) {
    done(std::nullopt);  // One at a time.
    return;
  }
  tunnel_dialog_ = std::make_unique<TunnelDialog>(
      window_, kind, std::move(title), std::move(message), std::move(log),
      [this, done = std::move(done)](std::optional<std::string> answer) {
        // Deleted from a task: this runs inside the dialog.
        std::shared_ptr<TunnelDialog> closed(tunnel_dialog_.release());
        CefPostTask(TID_UI, new FunctionTask([closed] {}));
        if (!closing_) {
          FocusActiveTab();
        }
        done(std::move(answer));
      });
  tunnel_dialog_->Show();
}

void BrowserWindow::ProfilesChanged() {
  model_.SetDefaultProfile(owner_.DefaultProfile());
  ModelChanged();
}

void BrowserWindow::LayoutStrip() {
  strip_.Layout(
      StripBounds(), GetDpiForWindow(window_), model_, kind_ == Kind::kNormal,
      [this](const ProfileId& profile) { return owner_.ProfileLook(profile); });
}

void BrowserWindow::ToggleGroup(const ProfileId& profile) {
  if (strip_.IsAutoCollapsed(profile)) {
    if (std::optional<TabId> last = model_.LastActiveTabOf(profile);
        last && model_.ActivateTab(*last)) {
      ModelChanged();
      FocusActiveTab();
    }
    return;
  }
  for (const TabStripModel::Group& group : model_.groups()) {
    if (group.profile == profile &&
        model_.SetGroupCollapsed(profile, !group.collapsed)) {
      ModelChanged();
      FocusActiveTab();
      return;
    }
  }
}

void BrowserWindow::OpenTabAfter(TabId after, const std::string& url) {
  const Tab* neighbour = FindTab(after);
  const ProfileId profile =
      neighbour ? neighbour->profile() : owner_.DefaultProfile();
  const TabId id = NextTabId();
  auto tab = std::make_unique<Tab>(*this, id, window_, profile);
  tab->SetBounds(ContentBounds());
  Tab* created = tab.get();
  tabs_[id] = std::move(tab);
  model_.InsertAfter(id, after, /*activate=*/true);
  created->CreateBrowser(url.empty() ? std::string("about:blank") : url,
                         owner_.RequestContext(profile));
  ModelChanged();
  FocusActiveTab();
}

void BrowserWindow::ShowTabMenu(TabId id, POINT screen_point) {
  Tab* tab = FindTab(id);
  if (!tab) {
    return;
  }
  using Scope = TabStripModel::CloseScope;
  const bool others = !model_.TabsToClose(id, Scope::kOthers).empty();
  const bool left = !model_.TabsToClose(id, Scope::kLeft).empty();
  const bool right = !model_.TabsToClose(id, Scope::kRight).empty();
  HMENU menu = CreatePopupMenu();
  auto add = [menu](UINT command, const wchar_t* title, bool enabled) {
    AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_GRAYED), command, title);
  };
  // Chrome's tab menu.
  add(kNewTabToTheRightCommand, L"New tab to the right", true);
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  add(kReloadTabCommand, L"Reload", true);
  add(kDuplicateTabCommand, L"Duplicate", !tab->internal());
  add(kPinTabCommand, model_.IsPinned(id) ? L"Unpin" : L"Pin", true);
  add(kMuteTabCommand, tab->muted() ? L"Unmute site" : L"Mute site", true);
  // Task manager (020).
  add(kPauseTabCommand, tab->paused() ? L"Resume" : L"Pause",
      tab->paused() || (tab->has_browser() && !tab->internal()));
  add(kShowInTaskManagerCommand, L"Show in task manager", true);
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  // Chrome's "Move tab to another window" (026).
  HMENU move = CreatePopupMenu();
  std::vector<BrowserWindow*> targets;
  AppendMoveMenu(move, kFirstMoveTabCommand, true, targets);
  AppendMenuW(menu, MF_POPUP | (is_normal() ? 0 : MF_GRAYED),
              reinterpret_cast<UINT_PTR>(move), L"Move tab to another window");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  add(kCloseTabCommand, MenuLabel(L"Close", "close_tab").c_str(), true);
  add(kCloseOtherTabsCommand, L"Close other tabs", others);
  add(kCloseTabsLeftCommand, L"Close tabs to the left", left);
  add(kCloseTabsRightCommand, L"Close tabs to the right", right);
  const UINT command = static_cast<UINT>(TrackPopupMenuEx(
      menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
      screen_point.x, screen_point.y, window_, nullptr));
  DestroyMenu(menu);  // With its submenu.
  // The tab may have closed while the menu was open.
  tab = FindTab(id);
  if (!tab || !command) {
    return;
  }
  if (command >= kFirstMoveTabCommand && command < kFirstMoveGroupCommand) {
    MoveTabsByMenu({id}, command, kFirstMoveTabCommand, targets);
    return;
  }
  auto close_all = [this](const std::vector<TabId>& ids) {
    for (TabId close : ids) {
      CloseTab(close);
    }
  };
  switch (command) {
    case kNewTabToTheRightCommand:
      OpenTabAfter(id, std::string());
      break;
    case kReloadTabCommand:
      tab->Reload();
      break;
    case kDuplicateTabCommand:
      OpenTabAfter(id, tab->url());
      break;
    case kPinTabCommand:
      model_.SetPinned(id, !model_.IsPinned(id));
      ModelChanged();
      break;
    case kMuteTabCommand:
      tab->SetMuted(!tab->muted());
      break;
    case kPauseTabCommand:
      tab->SetPaused(!tab->paused());
      break;
    case kShowInTaskManagerCommand:
      owner_.OpenTaskManager("tab-" + std::to_string(id));
      break;
    case kCloseTabCommand:
      CloseTab(id);
      break;
    case kCloseOtherTabsCommand:
      close_all(model_.TabsToClose(id, Scope::kOthers));
      break;
    case kCloseTabsLeftCommand:
      close_all(model_.TabsToClose(id, Scope::kLeft));
      break;
    case kCloseTabsRightCommand:
      close_all(model_.TabsToClose(id, Scope::kRight));
      break;
    default:
      break;
  }
}

void BrowserWindow::ShowBlockedPopups() {
  Tab* tab = ActiveTab();
  if (!tab || tab->blocked_popups().empty()) {
    return;
  }
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Pop-ups blocked on this page:");
  const std::vector<std::string> urls = tab->blocked_popups();
  for (size_t i = 0; i < urls.size(); ++i) {
    std::wstring title = Utf8ToWide(urls[i]);
    if (title.size() > 70) {
      title = title.substr(0, 67) + L"\u2026";
    }
    AppendMenuW(menu, MF_STRING,
                kFirstBlockedPopupCommand + static_cast<UINT>(i),
                title.c_str());
  }
  const CefRefPtr<CefBrowser> browser = tab->browser();
  const std::string origin = browser ? GetSiteInfo(browser).origin : "";
  if (!origin.empty()) {
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const std::wstring allow =
        L"Always allow pop-ups and redirects from " + Utf8ToWide(origin);
    AppendMenuW(menu, MF_STRING, kAllowPopupsCommand, allow.c_str());
  }
  RECT button = {};
  GetWindowRect(popups_, &button);
  const UINT command = static_cast<UINT>(TrackPopupMenuEx(
      menu, TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
      button.right, button.bottom, window_, nullptr));
  DestroyMenu(menu);
  // The tab may have gone while the menu was open.
  tab = ActiveTab();
  if (!tab || !command) {
    return;
  }
  if (command == kAllowPopupsCommand) {
    if (CefRefPtr<CefBrowser> current = tab->browser()) {
      SetSitePermission(current, origin, PermissionKind::kPopups,
                        PermissionSetting::kAllow);
    }
    tab->ClearBlockedPopups();
  } else if (command >= kFirstBlockedPopupCommand &&
             command - kFirstBlockedPopupCommand < urls.size()) {
    Tab* popup = InsertTabFromOpener(tab, true);
    popup->CreateBrowser(urls[command - kFirstBlockedPopupCommand],
                         owner_.RequestContext(popup->profile()));
    FocusActiveTab();
  }
}

void BrowserWindow::DrawIndicator(const DRAWITEMSTRUCT& item) {
  const bool pressed = (item.itemState & ODS_SELECTED) != 0;
  if (item.hwndItem == site_) {
    // The site's security: lock, warning (red for certificate errors) or
    // "i", as on macOS.
    SetDCBrushColor(item.hDC, pressed ? theme_.hover : theme_.field);
    FillRect(item.hDC, &item.rcItem,
             static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    const Tab* tab = ActiveTab();
    const CefRefPtr<CefBrowser> browser = tab ? tab->browser() : nullptr;
    const bool danger =
        browser && GetSiteInfo(browser).level == SecurityLevel::kDangerous;
    const std::wstring glyph = WindowText(item.hwndItem);
    HGDIOBJ previous = SelectObject(item.hDC, icon_font_);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, danger ? (theme_.dark ? RGB(0xFF, 0x7B, 0x72)
                                                 : RGB(0xC4, 0x2B, 0x1C))
                                  : theme_.text_dim);
    RECT area = item.rcItem;
    DrawTextW(item.hDC, glyph.c_str(), -1, &area,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(item.hDC, previous);
    return;
  }
  if (item.hwndItem == star_ || item.hwndItem == key_) {
    // Just the glyph: the star filled on a bookmarked page, the key while a
    // password waits to be saved, in the accent colour.
    SetDCBrushColor(item.hDC, pressed ? theme_.hover : theme_.field);
    FillRect(item.hDC, &item.rcItem,
             static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    const std::wstring glyph = WindowText(item.hwndItem);
    const bool accent = item.hwndItem == star_
                            ? glyph == kStarFilledGlyph
                            : ActiveTab() && ActiveTab()->password_icon() ==
                                                 PasswordIcon::kSavePending;
    HGDIOBJ previous = SelectObject(item.hDC, icon_font_);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC,
                 accent ? GetSysColor(COLOR_HIGHLIGHT) : theme_.text_dim);
    RECT area = item.rcItem;
    DrawTextW(item.hDC, glyph.c_str(), -1, &area,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(item.hDC, previous);
    return;
  }
  SetDCBrushColor(item.hDC, theme_.field);
  FillRect(item.hDC, &item.rcItem,
           static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  HGDIOBJ pen = SelectObject(item.hDC, GetStockObject(DC_PEN));
  HGDIOBJ brush = SelectObject(item.hDC, GetStockObject(DC_BRUSH));
  SetDCPenColor(item.hDC, theme_.separator);
  SetDCBrushColor(item.hDC, pressed ? theme_.hover : theme_.field);
  const int radius = item.rcItem.bottom - item.rcItem.top;
  RoundRect(item.hDC, item.rcItem.left, item.rcItem.top, item.rcItem.right,
            item.rcItem.bottom, radius, radius);
  SelectObject(item.hDC, brush);
  SelectObject(item.hDC, pen);
  const std::wstring text = WindowText(item.hwndItem);
  // The pop-up indicator is an icon, the zoom indicator text.
  HGDIOBJ previous = SelectObject(
      item.hDC, item.hwndItem == popups_ ? icon_font_ : text_font_);
  SetBkMode(item.hDC, TRANSPARENT);
  // The pop-up icon in orange, as on macOS.
  SetTextColor(item.hDC,
               item.hwndItem == popups_ ? RGB(0xE8, 0x6E, 0x00) : theme_.text);
  RECT area = item.rcItem;
  DrawTextW(item.hDC, text.c_str(), -1, &area,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  SelectObject(item.hDC, previous);
}

void BrowserWindow::UpdateSiteIcon() {
  const Tab* tab = ActiveTab();
  const CefRefPtr<CefBrowser> browser = tab ? tab->browser() : nullptr;
  const SecurityLevel level =
      browser ? GetSiteInfo(browser).level : SecurityLevel::kNone;
  const wchar_t* glyph = SiteInfoPopup::Glyph(level);
  if (WindowText(site_) != glyph) {
    SetWindowTextW(site_, glyph);
  }
  // The colour (red for certificate errors) may change with the same glyph.
  SetAccessibleName(site_, SiteInfoPopup::AccessibleName(level).c_str());
  InvalidateRect(site_, nullptr, FALSE);
}

void BrowserWindow::ShowSiteInfo() {
  Tab* tab = ActiveTab();
  const CefRefPtr<CefBrowser> browser = tab ? tab->browser() : nullptr;
  if (site_info_popup_.JustClosed() || !browser) {
    return;
  }
  RECT anchor = {};
  GetWindowRect(site_, &anchor);
  site_info_popup_.Show(
      window_, anchor, browser,
      owner_.ProxyRoute(tab->profile(),
                        browser->GetMainFrame()->GetURL().ToString()),
      theme_, text_font_, icon_font_);
}

void BrowserWindow::SiteInfoReload() {
  if (Tab* tab = ActiveTab()) {
    tab->Reload();
  }
}

void BrowserWindow::UpdateIndicators() {
  UpdateShield();
  UpdateDevToolsToggle();
  UpdateSiteIcon();
  const bool site_shown = !fullscreen_ && ActiveTab() != nullptr;
  Tab* tab = ActiveTab();
  const double level = tab ? tab->ZoomLevel() : 0.0;
  const bool shown = !fullscreen_ && IsZoomIndicatorShown(level);
  if (shown) {
    const int percent = ZoomPercentFromLevel(level);
    const std::wstring text = std::to_wstring(percent) + L" %";
    if (WindowText(zoom_) != text) {
      SetWindowTextW(zoom_, text.c_str());
      const std::wstring name =
          L"Zoom " + std::to_wstring(percent) + L" percent, reset";
      SetAccessibleName(zoom_, name.c_str());
      InvalidateRect(zoom_, nullptr, FALSE);
    }
  }
  const bool popups_shown =
      !fullscreen_ && tab && !tab->blocked_popups().empty();
  // The star (011): filled when the page is bookmarked by an item visible
  // in the tab's profile.
  const bool star_shown = !fullscreen_ && CanBookmark(tab);
  if (star_shown) {
    BookmarkStore* store = owner_.Bookmarks();
    const bool bookmarked =
        store &&
        !store->model().BookmarksWithUrl(tab->url(), tab->profile()).empty();
    const wchar_t* glyph = bookmarked ? kStarFilledGlyph : kStarGlyph;
    if (WindowText(star_) != glyph) {
      SetWindowTextW(star_, glyph);
      SetAccessibleName(star_, bookmarked ? L"Edit bookmark for this tab"
                                          : L"Bookmark this tab");
      InvalidateRect(star_, nullptr, FALSE);
    }
  }
  // The key (008): the site has saved logins, a password waits to be
  // saved, or Bitwarden is locked.
  const PasswordIcon key = tab ? tab->password_icon() : PasswordIcon::kHidden;
  const bool key_shown = !fullscreen_ && key != PasswordIcon::kHidden;
  if (key_shown) {
    const wchar_t* glyph = key == PasswordIcon::kLocked      ? kLockGlyph
                           : key == PasswordIcon::kUnlocking ? kUnlockingGlyph
                                                             : kKeyGlyph;
    const wchar_t* name = key == PasswordIcon::kSavePending ? L"Save password"
                          : key == PasswordIcon::kLocked ? L"Unlock Bitwarden"
                          : key == PasswordIcon::kUnlocking
                              ? L"Unlocking Bitwarden\u2026"
                              : L"Saved passwords";
    SetWindowTextW(key_, glyph);
    SetAccessibleName(key_, name);
    InvalidateRect(key_, nullptr, FALSE);
  }
  if (shown != HasVisibleStyle(zoom_) || site_shown != HasVisibleStyle(site_) ||
      popups_shown != HasVisibleStyle(popups_) ||
      star_shown != HasVisibleStyle(star_) ||
      key_shown != HasVisibleStyle(key_)) {
    ShowWindow(zoom_, shown ? SW_SHOWNA : SW_HIDE);
    ShowWindow(site_, site_shown ? SW_SHOWNA : SW_HIDE);
    ShowWindow(popups_, popups_shown ? SW_SHOWNA : SW_HIDE);
    ShowWindow(star_, star_shown ? SW_SHOWNA : SW_HIDE);
    ShowWindow(key_, key_shown ? SW_SHOWNA : SW_HIDE);
    Layout();
  }
}

void BrowserWindow::ShowAppMenu() {
  HMENU menu = CreatePopupMenu();
  // A waiting update first, as in Chrome.
  const UpdateMenuItem update = owner_.UpdateItem();
  const std::wstring update_version = Utf8ToWide(update.version);
  const std::wstring app_name = Utf8ToWide(kAppName);
  switch (update.kind) {
    case UpdateMenuItem::Kind::kNone:
      break;
    case UpdateMenuItem::Kind::kUpdate:
      AppendMenuW(menu, MF_STRING, kUpdateCommand,
                  (L"Update " + app_name + L" to " + update_version).c_str());
      break;
    case UpdateMenuItem::Kind::kDownloading:
      AppendMenuW(
          menu, MF_STRING | MF_GRAYED, 0,
          (L"Downloading " + app_name + L" " + update_version + L"\u2026")
              .c_str());
      break;
    case UpdateMenuItem::Kind::kRestart:
      AppendMenuW(menu, MF_STRING, kUpdateCommand,
                  (L"Restart to update " + app_name).c_str());
      break;
  }
  if (update.kind != UpdateMenuItem::Kind::kNone) {
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  }
  AppendMenuW(menu, MF_STRING, kNewTabCommand,
              MenuLabel(L"New tab", "new_tab").c_str());
  AppendMenuW(menu, MF_STRING, kNewWindowCommand,
              MenuLabel(L"New window", "new_window").c_str());
  // Profiles (005): a new tab in one, or the profile manager.
  HMENU profiles = CreatePopupMenu();
  const std::vector<ProfileInfo> profile_list = owner_.ProfileList();
  const ProfileId default_profile = owner_.DefaultProfile();
  for (size_t i = 0; i < profile_list.size(); ++i) {
    std::wstring title = L"New tab in " + Utf8ToWide(profile_list[i].name);
    if (profile_list[i].id == default_profile) {
      title += L" (default)";
    }
    AppendMenuW(profiles, MF_STRING,
                kFirstProfileCommand + static_cast<UINT>(i), title.c_str());
  }
  AppendMenuW(profiles, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(profiles, MF_STRING, kManageProfilesCommand,
              L"Manage profiles\u2026");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(profiles),
              L"Profiles");
  // History (013), as Chrome's: the history page, clearing it, recently
  // closed tabs and windows (newest first) and recently visited pages of
  // the active tab's profile.
  HMENU closed = CreatePopupMenu();
  AppendMenuW(closed, MF_STRING, kHistoryCommand,
              MenuLabel(L"History", "show_history").c_str());
  AppendMenuW(
      closed, MF_STRING, kClearBrowsingDataCommand,
      MenuLabel(L"Clear browsing data\u2026", "clear_browsing_data").c_str());
  AppendMenuW(closed, MF_SEPARATOR, 0, nullptr);
  std::vector<std::int64_t> closed_ids;
  const std::deque<ClosedEntry>& entries = owner_.RecentlyClosed();
  AppendMenuW(closed, MF_STRING | (entries.empty() ? MF_GRAYED : 0),
              kReopenClosedTabCommand,
              MenuLabel(L"Reopen closed tab", "reopen_closed_tab").c_str());
  for (const ClosedEntry& entry : entries) {
    const ClosedTab& first = entry.tabs.front();
    const std::wstring title =
        entry.is_window
            ? L"Window (" + std::to_wstring(entry.tabs.size()) +
                  (entry.tabs.size() == 1 ? L" tab)" : L" tabs)")
            : MenuText(first.title.empty() ? first.url : first.title);
    AppendMenuW(closed, MF_STRING,
                kFirstClosedCommand + static_cast<UINT>(closed_ids.size()),
                title.c_str());
    closed_ids.push_back(entry.id);
  }
  AppendMenuW(closed, MF_SEPARATOR, 0, nullptr);
  const Tab* active_tab = ActiveTab();
  const ProfileId recent_profile =
      active_tab ? active_tab->profile() : owner_.DefaultProfile();
  std::vector<std::string> recent_urls;
  if (const std::vector<HistoryMatch>* recent =
          owner_.RecentPages(recent_profile)) {
    AppendMenuW(
        closed, MF_STRING | MF_GRAYED, 0,
        recent->empty() ? L"No recently visited pages" : L"Recently visited");
    for (const HistoryMatch& page : *recent) {
      AppendMenuW(
          closed, MF_STRING,
          kFirstRecentPageCommand + static_cast<UINT>(recent_urls.size()),
          MenuText(page.title.empty() ? page.url : page.title).c_str());
      recent_urls.push_back(page.url);
    }
  } else {
    // Read from the history in the background; shown next time.
    AppendMenuW(closed, MF_STRING | MF_GRAYED, 0, L"Loading\u2026");
  }
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(closed), L"History");
  AppendMenuW(menu, MF_STRING, kDownloadsCommand,
              MenuLabel(L"Downloads", "show_downloads").c_str());
  AppendMenuW(menu, MF_STRING, kTaskManagerCommand,
              MenuLabel(L"Task manager", "task_manager").c_str());
  AppendMenuW(menu, MF_STRING, kDevToolsCommand,
              MenuLabel(L"Developer tools", "devtools").c_str());
  AppendMenuW(menu, MF_STRING, kUtilitiesCommand, L"Utilities");
  AppendMenuW(menu, MF_STRING, kCommandPaletteCommand,
              MenuLabel(L"Command palette\u2026", "command_palette").c_str());
  // Bookmarks (011), as Chrome's submenu: the actions, then the bar's
  // items and Other bookmarks visible in the active tab's profile.
  HMENU bookmarks = CreatePopupMenu();
  const bool can_bookmark = CanBookmark(ActiveTab());
  AppendMenuW(bookmarks, MF_STRING | (can_bookmark ? 0 : MF_GRAYED),
              kBookmarkThisTabCommand,
              MenuLabel(L"Bookmark this tab\u2026", "bookmark_page").c_str());
  AppendMenuW(
      bookmarks, MF_STRING, kBookmarkAllTabsCommand,
      MenuLabel(L"Bookmark all tabs\u2026", "bookmark_all_tabs").c_str());
  AppendMenuW(bookmarks, MF_STRING, kBookmarkManagerCommand,
              MenuLabel(L"Bookmark manager", "bookmark_manager").c_str());
  AppendMenuW(
      bookmarks,
      MF_STRING | (owner_.BookmarksBarAlwaysShown() ? MF_CHECKED : 0),
      kAlwaysShowBarCommand,
      MenuLabel(L"Always show bookmarks bar", "toggle_bookmarks_bar").c_str());
  std::vector<BookmarkId> bookmark_ids;
  if (owner_.Bookmarks()) {
    AppendMenuW(bookmarks, MF_SEPARATOR, 0, nullptr);
    AppendBookmarkMenu(bookmarks, BookmarkModel::kBarId, recent_profile,
                       bookmark_ids);
    HMENU other = CreatePopupMenu();
    AppendBookmarkMenu(other, BookmarkModel::kOtherId, recent_profile,
                       bookmark_ids);
    AppendMenuW(bookmarks, MF_POPUP, reinterpret_cast<UINT_PTR>(other),
                L"Other bookmarks");
  }
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(bookmarks),
              L"Bookmarks");
  // Passwords (008) and autofill (009), as Chrome's "Passwords and
  // autofill": the passwords page as a tab, Settings → Autofill.
  HMENU passwords = CreatePopupMenu();
  AppendMenuW(passwords, MF_STRING, kPasswordsCommand,
              MenuLabel(L"Passwords", "passwords").c_str());
  AppendMenuW(passwords, MF_STRING, kAutofillSettingsCommand,
              L"Addresses and more");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(passwords),
              L"Passwords and autofill");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kZoomInCommand,
              MenuLabel(L"Zoom in", "zoom_in").c_str());
  AppendMenuW(menu, MF_STRING, kZoomOutCommand,
              MenuLabel(L"Zoom out", "zoom_out").c_str());
  AppendMenuW(menu, MF_STRING, kZoomResetCommand,
              MenuLabel(L"Actual size", "zoom_reset").c_str());
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kPrintCommand,
              MenuLabel(L"Print\u2026", "print").c_str());
  AppendMenuW(menu, MF_STRING, kFindCommand,
              MenuLabel(L"Find\u2026", "find").c_str());
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kSettingsCommand,
              MenuLabel(L"Settings", "settings").c_str());
  AppendMenuW(menu, MF_STRING, kHelpCommand,
              MenuLabel(L"Brouk Help", "help").c_str());
  AppendMenuW(menu, MF_STRING, kCheckForUpdatesCommand,
              L"Check for updates\u2026");
  AppendMenuW(menu, MF_STRING, kLicencesCommand, L"Open-source licences");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kExitCommand, L"Exit");
  RECT button = {};
  GetWindowRect(menu_, &button);
  const UINT command = static_cast<UINT>(TrackPopupMenuEx(
      menu, TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
      button.right, button.bottom, window_, nullptr));
  DestroyMenu(menu);  // With its submenus.
  menu_icons_.clear();
  if (command >= kFirstClosedCommand &&
      command - kFirstClosedCommand < closed_ids.size()) {
    owner_.ReopenClosed(closed_ids[command - kFirstClosedCommand]);
    return;
  }
  if (command >= kFirstBookmarkCommand &&
      command - kFirstBookmarkCommand < bookmark_ids.size()) {
    OpenBookmark(bookmark_ids[command - kFirstBookmarkCommand],
                 BookmarkOpen::kCurrentTab);
    return;
  }
  if (command >= kFirstRecentPageCommand &&
      command - kFirstRecentPageCommand < recent_urls.size()) {
    OpenTab(recent_urls[command - kFirstRecentPageCommand], true,
            recent_profile);
    return;
  }
  if (command >= kFirstProfileCommand &&
      command - kFirstProfileCommand < profile_list.size()) {
    OpenTab(std::string(), true,
            profile_list[command - kFirstProfileCommand].id);
    return;
  }
  switch (command) {
    case kManageProfilesCommand:
      owner_.OpenProfileManager();
      break;
    case kNewTabCommand:
      OpenTab(std::string(), true);
      break;
    case kNewWindowCommand:
      owner_.OpenWindow(std::string(), ProfileId());
      break;
    case kHelpCommand:
      owner_.OpenHelp(std::string());
      break;
    case kCheckForUpdatesCommand:
      owner_.CheckForUpdates();
      break;
    case kUpdateCommand:
      if (update.kind == UpdateMenuItem::Kind::kRestart) {
        owner_.RestartToUpdate();
      } else {
        owner_.DownloadUpdate();
      }
      break;
    case kSettingsCommand:
      owner_.OpenSettings(std::string());
      break;
    case kZoomInCommand:
    case kZoomOutCommand:
    case kZoomResetCommand:
      if (Tab* tab = ActiveTab()) {
        tab->Zoom(command == kZoomInCommand    ? CEF_ZOOM_COMMAND_IN
                  : command == kZoomOutCommand ? CEF_ZOOM_COMMAND_OUT
                                               : CEF_ZOOM_COMMAND_RESET);
      }
      break;
    case kPrintCommand:
      if (Tab* tab = ActiveTab()) {
        tab->Print();
      }
      break;
    case kFindCommand:
      if (Tab* tab = ActiveTab()) {
        tab->ShowFindBar();
      }
      break;
    case kLicencesCommand:
      OpenInternalPage("brouk://credits/");
      break;
    case kExitCommand:
      owner_.CloseAllWindows();
      break;
    case kReopenClosedTabCommand:
      owner_.ReopenClosed(std::nullopt);
      break;
    case kHistoryCommand:
      OpenInternalPage("brouk://history/");
      break;
    case kClearBrowsingDataCommand:
      owner_.OpenClearBrowsingData();
      break;
    case kDownloadsCommand:
      ShowDownloads();
      break;
    case kTaskManagerCommand:
      owner_.OpenTaskManager(std::string());
      break;
    case kCommandPaletteCommand:
      ShowCommandPalette();
      break;
    case kBookmarkThisTabCommand:
      BookmarkPage();
      break;
    case kBookmarkAllTabsCommand:
      BookmarkAllTabs();
      break;
    case kBookmarkManagerCommand:
      ShowBookmarkManager();
      break;
    case kPasswordsCommand:
      OpenInternalPage("brouk://passwords/");
      break;
    case kDevToolsCommand:
      if (Tab* tab = ActiveTab()) {
        tab->SetDevToolsOn(!tab->devtools_on());
      }
      break;
    case kUtilitiesCommand:
      // The dev tools' Utilities (027), at the one shown last.
      if (Tab* tab = ActiveTab()) {
        tab->ShowDevToolsUtility(std::string(), std::nullopt);
      }
      break;
    case kAutofillSettingsCommand:
      owner_.OpenSettings("brouk://settings/#global:autofill");
      break;
    case kAlwaysShowBarCommand:
      ToggleBookmarksBar();
      break;
    default:
      break;
  }
}

void BrowserWindow::RefreshTheme() {
  for (const auto& [id, tab] : tabs_) {
    tab->ApplyColorScheme();
  }
  theme_ = CurrentTheme();
  ApplyThemeToFrame(window_, theme_);
  UpdateFonts();
  UpdateBookmarksBar();
  RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void BrowserWindow::SendRendererConfig(bool json_viewer) {
  for (const auto& [id, tab] : tabs_) {
    tab->SendRendererConfig(json_viewer);
  }
}

void BrowserWindow::OpenInternalPage(const std::string& url) {
  const std::optional<std::string> page = InternalPageOf(url);
  if (!page) {
    return;
  }
  if (*page == "help") {
    owner_.OpenHelp(std::string());
    return;
  }
  if (*page == "profiles") {
    owner_.OpenProfileManager();  // Its own window, as on macOS.
    return;
  }
  if (*page == "settings") {
    owner_.OpenSettings(url);  // Its own window, as on macOS.
    return;
  }
  // As Chrome opens chrome://history and the like: a tab already showing
  // the page is reused, otherwise it opens last, in the default profile's
  // group, as these pages are not tied to one profile.
  for (std::size_t i = 0; i < model_.count(); ++i) {
    Tab* open = FindTab(model_.id_at(i));
    if (open && open->internal() && !open->closing() &&
        InternalPageOf(open->url()) == page) {
      if (url.find('#') != std::string::npos && url != open->url()) {
        open->Navigate(url);  // Same page: only the fragment changes.
      }
      if (model_.ActivateTab(open->id())) {
        ModelChanged();
      }
      FocusActiveTab();
      return;
    }
  }
  Tab* active = ActiveTab();
  // An empty tab closes, as Chrome loads chrome:// pages there.
  const bool replace = active && IsBlank(active->url()) && !active->internal();
  const ProfileId from =
      active ? ProfileOfTab(active->id()) : model_.default_profile();
  const TabId id = NextTabId();
  std::unique_ptr<CefMessageRouterBrowserSide::Handler> handler =
      owner_.InternalPageHandler(*page, id);
  if (!handler) {
    return;  // Not on Windows yet.
  }
  auto created =
      std::make_unique<Tab>(*this, id, window_, model_.default_profile());
  created->SetBounds(ContentBounds());
  Tab* tab = created.get();
  tabs_[id] = std::move(created);
  opened_from_[id] = from;
  if (active && !replace) {
    model_.AppendFromOpener(id, active->id(), true);
  } else {
    model_.AppendTab(id, true);
  }
  tab->CreateInternalPage(url, std::move(handler), owner_.InternalContext());
  ModelChanged();
  if (replace) {
    replaced_tabs_.insert(active->id());
    CloseTab(active->id());
  }
  FocusActiveTab();
}

void BrowserWindow::OpenPageFromTab(TabId from,
                                    const ProfileId& requested,
                                    const std::string& url,
                                    bool new_tab,
                                    const std::wstring& source_name,
                                    bool bookmark) {
  Tab* source = FindTab(from);
  const bool exists = std::ranges::any_of(
      owner_.ProfileList(),
      [&requested](const ProfileInfo& p) { return p.id == requested; });
  const ProfileId profile = exists ? requested : ProfileOfTab(from);
  if (!source || source->closing() || source->profile() != profile) {
    // Another profile: its window is chosen as for a link (010), with the
    // picker's window step when its group is in several windows.
    if (LinkRoutingController* routing = owner_.Routing()) {
      routing->OpenUrlInProfile(url, profile, source_name, this, !new_tab,
                                bookmark);
      return;
    }
    OpenTab(url, !new_tab, profile, bookmark);
    if (!new_tab) {
      Activate();
    }
    return;
  }
  // The history tab cannot load web pages (internal context): a web tab
  // takes its place, or opens next to it.
  Tab* web = InsertTabFromOpener(source, !new_tab);
  web->CreateBrowser(url, owner_.RequestContext(profile));
  if (!new_tab) {
    replaced_tabs_.insert(from);
    CloseTab(from);
    FocusActiveTab();
  }
}

ProfileId BrowserWindow::ProfileOfTab(TabId id) {
  if (const auto opened = opened_from_.find(id); opened != opened_from_.end()) {
    return opened->second;
  }
  const Tab* tab = FindTab(id);
  return tab ? tab->profile() : owner_.DefaultProfile();
}

CefRefPtr<CefBrowser> BrowserWindow::AnyBrowserInProfile(
    const ProfileId& profile) const {
  for (const auto& [id, tab] : tabs_) {
    if (tab->profile() == profile && !tab->internal() && !tab->closing() &&
        tab->browser()) {
      return tab->browser();
    }
  }
  return nullptr;
}

HistoryService* BrowserWindow::TabHistory() {
  return owner_.History();
}

void BrowserWindow::OnTabHistoryChanged(Tab& tab) {
  owner_.OnHistoryChanged(tab.profile());
}

std::optional<SessionWindow> BrowserWindow::SessionState() const {
  if (kind_ != Kind::kNormal || closing_ || !window_ || model_.empty()) {
    return std::nullopt;
  }
  SessionWindow saved;
  for (std::size_t i = 0; i < model_.count(); ++i) {
    const TabId id = model_.id_at(i);
    auto it = tabs_.find(id);
    if (it == tabs_.end() || it->second->closing()) {
      continue;
    }
    const Tab& tab = *it->second;
    if (model_.active_id() == id) {
      saved.active = saved.tabs.size();
    }
    saved.tabs.push_back({.url = tab.url(),
                          .title = tab.title(),
                          .profile = tab.profile(),
                          .pinned = model_.IsPinned(id)});
  }
  if (saved.tabs.empty()) {
    return std::nullopt;
  }
  for (const TabStripModel::Group& group : model_.groups()) {
    if (group.collapsed) {
      saved.collapsed.push_back(group.profile);
    }
  }
  // The frame to go back to from maximised (and from full screen).
  WINDOWPLACEMENT placement = {};
  placement.length = sizeof(WINDOWPLACEMENT);
  if (fullscreen_) {
    placement = saved_placement_;
  } else if (!GetWindowPlacement(window_, &placement)) {
    return saved;
  }
  const RECT& normal = placement.rcNormalPosition;
  saved.x = normal.left;
  saved.y = normal.top;
  saved.width = normal.right - normal.left;
  saved.height = normal.bottom - normal.top;
  saved.maximized = placement.showCmd == SW_SHOWMAXIMIZED ||
                    (placement.showCmd == SW_SHOWMINIMIZED &&
                     (placement.flags & WPF_RESTORETOMAXIMIZED) != 0);
  return saved;
}

void BrowserWindow::Restore(const SessionWindow& saved) {
  if (saved.width > 0) {
    // Workspace coordinates (as GetWindowPlacement gives them), only if
    // still on a monitor: displays may have changed.
    const RECT frame = {saved.x, saved.y, saved.x + saved.width,
                        saved.y + saved.height};
    if (MonitorFromRect(&frame, MONITOR_DEFAULTTONULL)) {
      WINDOWPLACEMENT placement = {};
      placement.length = sizeof(WINDOWPLACEMENT);
      GetWindowPlacement(window_, &placement);
      placement.flags = 0;
      placement.showCmd = SW_HIDE;  // Shown by Show().
      placement.rcNormalPosition = frame;
      SetWindowPlacement(window_, &placement);
    }
  }
  if (saved.maximized) {
    show_command_ = SW_SHOWMAXIMIZED;
  }
  const std::vector<ProfileInfo>& profiles = owner_.ProfileList();
  std::optional<TabId> active;
  for (std::size_t i = 0; i < saved.tabs.size(); ++i) {
    const SessionTab& saved_tab = saved.tabs[i];
    // Tabs of a deleted profile open in the default profile.
    const bool exists = std::ranges::any_of(
        profiles,
        [&](const ProfileInfo& p) { return p.id == saved_tab.profile; });
    const ProfileId profile =
        exists ? saved_tab.profile : owner_.DefaultProfile();
    const TabId id = NextTabId();
    std::unique_ptr<CefMessageRouterBrowserSide::Handler> handler;
    if (IsInternalPageUrl(saved_tab.url)) {
      // Pages with their own window (help, settings) do not come back.
      const std::optional<std::string> page = InternalPageOf(saved_tab.url);
      handler = page ? owner_.InternalPageHandler(*page, id) : nullptr;
      if (!handler) {
        continue;
      }
    }
    auto tab = std::make_unique<Tab>(*this, id, window_, profile);
    tab->SetBounds(ContentBounds());
    Tab* created = tab.get();
    tabs_[id] = std::move(tab);
    model_.AppendTab(id, profile, false);
    if (saved_tab.pinned) {
      model_.SetPinned(id, true);
    }
    if (handler) {
      created->CreateInternalPage(saved_tab.url, std::move(handler),
                                  owner_.InternalContext());
    } else if (i == saved.active) {
      created->CreateBrowser(saved_tab.url, owner_.RequestContext(profile));
    } else {
      created->DeferBrowser(saved_tab.url, saved_tab.title,
                            owner_.RequestContext(profile));
    }
    if (i == saved.active || !active) {
      active = id;
    }
  }
  if (active) {
    model_.ActivateTab(*active);
  }
  for (const ProfileId& profile : saved.collapsed) {
    model_.SetGroupCollapsed(profile, true);
  }
  ModelChanged();
}

bool BrowserWindow::HasOnlyNewTab() const {
  if (tabs_.size() != 1) {
    return false;
  }
  const Tab& tab = *tabs_.begin()->second;
  return !tab.internal() && !tab.closing() && IsBlank(tab.url());
}

void BrowserWindow::ShowRestorePagesBar(std::function<void()> restore) {
  if (Tab* tab = ActiveTab()) {
    tab->ShowRestorePagesPanel(std::move(restore));
  }
}

Tab* BrowserWindow::FindTab(TabId id) {
  auto it = tabs_.find(id);
  return it == tabs_.end() ? nullptr : it->second.get();
}

Tab* BrowserWindow::ActiveTab() {
  const std::optional<TabId> active = model_.active_id();
  return active ? FindTab(*active) : nullptr;
}

void BrowserWindow::OpenTab(const std::string& url,
                            bool foreground,
                            const ProfileId& requested,
                            bool bookmark) {
  const ProfileId profile =
      requested.empty() ? owner_.DefaultProfile() : requested;
  if (IsInternalPageUrl(url)) {
    // From the command line or a link: brouk:// pages load only in their
    // own request context.
    if (std::optional<std::string> page = InternalPageOf(url)) {
      if (*page == "help") {
        owner_.OpenHelp(std::string());
        return;
      }
      if (*page == "profiles") {
        owner_.OpenProfileManager();
        return;
      }
      if (*page == "settings") {
        owner_.OpenSettings(url);
        return;
      }
      const TabId id = NextTabId();
      if (auto handler = owner_.InternalPageHandler(*page, id)) {
        auto tab = std::make_unique<Tab>(*this, id, window_, profile);
        tab->SetBounds(ContentBounds());
        Tab* created = tab.get();
        tabs_[id] = std::move(tab);
        model_.AppendTab(id, profile, foreground);
        created->CreateInternalPage(url, std::move(handler),
                                    owner_.InternalContext());
        ModelChanged();
        return;
      }
    }
  }
  const TabId id = NextTabId();
  auto tab = std::make_unique<Tab>(*this, id, window_, profile);
  tab->SetBounds(ContentBounds());
  Tab* created = tab.get();
  tabs_[id] = std::move(tab);
  model_.AppendTab(id, profile, foreground);
  if (bookmark) {
    created->MarkNextVisitBookmark();
  }
  created->CreateBrowser(url.empty() ? std::string("about:blank") : url,
                         owner_.RequestContext(profile));
  ModelChanged();
  if (foreground) {
    FocusActiveTab();
  }
}

Tab* BrowserWindow::InsertTabFromOpener(const Tab* opener, bool foreground) {
  const ProfileId profile =
      opener ? opener->profile() : owner_.DefaultProfile();
  const TabId id = NextTabId();
  auto tab = std::make_unique<Tab>(*this, id, window_, profile);
  tab->SetBounds(ContentBounds());
  Tab* created = tab.get();
  tabs_[id] = std::move(tab);
  if (opener && model_.IndexOf(opener->id())) {
    model_.InsertFromOpener(id, opener->id(), foreground);
  } else {
    model_.AppendTab(id, profile, foreground);
  }
  // A tab opened from a tab with developer tools on starts with them on
  // (006); they open once its browser exists.
  if (opener && opener->devtools_on()) {
    created->SetDevToolsOn(true);
  }
  ModelChanged();
  return created;
}

void BrowserWindow::RemoveUncreatedTab(TabId id) {
  model_.RemoveTab(id);
  tabs_.erase(id);
  if (tabs_.empty()) {
    PostMessageW(window_, WM_CLOSE, 0, 0);
    return;
  }
  ModelChanged();
}

void BrowserWindow::CloseTab(TabId id) {
  if (Tab* tab = FindTab(id); tab && !tab->closing()) {
    tab->Close();
  }
}

void BrowserWindow::ModelChanged() {
  CloseSuggestions();  // Another tab, or the list's tab changed.
  ClosePasswordList();
  const std::optional<TabId> active = model_.active_id();
  // Like Chrome, switching tabs ends a page's full screen.
  if (fullscreen_tab_ && fullscreen_tab_ != active) {
    if (Tab* tab = FindTab(*fullscreen_tab_)) {
      tab->ExitFullscreen();
    }
  }
  for (const auto& [id, tab] : tabs_) {
    tab->SetVisible(active == id);
  }
  // A restored tab gets its browser when first shown (015).
  if (Tab* tab = ActiveTab(); tab && tab->has_deferred_browser()) {
    tab->CreateDeferredBrowser();
  }
  owner_.OnSessionChanged();
  LayoutStrip();
  UpdateToolbar();
  UpdateSpinner();
  InvalidateStrip();
  UpdateBookmarksBar();  // Another tab or profile.
}

ClosedTab BrowserWindow::ClosedTabFor(const Tab& tab, std::size_t index) const {
  std::size_t start = index;
  for (const TabStripModel::Group& group : model_.groups()) {
    if (group.profile == tab.profile()) {
      start = group.start;
    }
  }
  return {.url = tab.url(),
          .title = tab.title(),
          .profile = tab.profile(),
          .pinned = model_.IsPinned(tab.id()),
          .window_id = window_id_,
          .position = index - start};
}

void BrowserWindow::RestoreClosedTab(const ClosedTab& closed, bool activate) {
  const TabId id = NextTabId();
  auto tab = std::make_unique<Tab>(*this, id, window_, closed.profile);
  tab->SetBounds(ContentBounds());
  Tab* created = tab.get();
  tabs_[id] = std::move(tab);
  model_.InsertInGroup(id, closed.profile, closed.position, activate);
  if (closed.pinned) {
    model_.SetPinned(id, true);
  }
  std::unique_ptr<CefMessageRouterBrowserSide::Handler> handler;
  if (const std::optional<std::string> page = InternalPageOf(closed.url)) {
    handler = owner_.InternalPageHandler(*page, id);
  }
  if (handler) {
    created->CreateInternalPage(closed.url, std::move(handler),
                                owner_.InternalContext());
  } else {
    created->CreateBrowser(
        IsInternalPageUrl(closed.url) ? std::string("about:blank") : closed.url,
        owner_.RequestContext(closed.profile));
  }
  ModelChanged();
  if (activate) {
    FocusActiveTab();
  }
}

void BrowserWindow::FocusActiveTab() {
  Tab* tab = ActiveTab();
  if (!tab) {
    return;
  }
  // New and blank tabs focus the address bar, others the page (Chrome).
  if (IsBlank(tab->url()) && kind_ == Kind::kNormal) {
    FocusAddressBar();
  } else {
    tab->Focus();
  }
}

void BrowserWindow::UpdateToolbar() {
  Tab* tab = ActiveTab();
  if (tab && tab->id() == password_prompt_tab_ && !closing_) {
    password_prompt_tab_ = 0;
    // After the switch has finished.
    std::weak_ptr<int> alive = alive_;
    const TabId id = tab->id();
    CefPostTask(TID_UI, new FunctionTask([this, alive, id] {
                  Tab* active = alive.lock() ? ActiveTab() : nullptr;
                  if (active && active->id() == id) {
                    active->ShowWaitingPasswordPrompt();
                  }
                }));
  }
  EnableWindow(back_, tab && tab->can_go_back());
  EnableWindow(forward_, tab && tab->can_go_forward());
  if (GetFocus() != address_) {
    ShowAddress();
  }
  UpdateIndicators();
  // "Page - Brouk", as Chrome's "Page - Google Chrome".
  std::wstring title = Utf8ToWide(kAppName);
  if (tab) {
    title = Utf8ToWide(tab->DisplayTitle()) + L" - " + title;
  }
  SetWindowTextW(window_, title.c_str());
}

void BrowserWindow::UpdateSpinner() {
  const bool loading = std::ranges::any_of(
      tabs_, [](const auto& entry) { return entry.second->loading(); });
  if (loading && !spinner_running_) {
    SetTimer(window_, kSpinnerTimer, kSpinnerInterval, nullptr);
    spinner_running_ = true;
  } else if (!loading && spinner_running_) {
    KillTimer(window_, kSpinnerTimer);
    spinner_running_ = false;
  }
}

void BrowserWindow::FocusAddressBar() {
  SetFocus(address_);
  SendMessageW(address_, EM_SETSEL, 0, -1);
}

void BrowserWindow::ShowAddress() {
  Tab* tab = ActiveTab();
  // A new, empty tab shows an empty address bar (Chrome).
  const std::string shown =
      tab && !IsBlank(tab->url()) ? tab->url() : std::string();
  setting_address_ = true;
  SetWindowTextW(address_, Utf8ToWide(shown).c_str());
  setting_address_ = false;
}

void BrowserWindow::SetAddressText(const std::wstring& text, int select_from) {
  setting_address_ = true;
  SetWindowTextW(address_, text.c_str());
  setting_address_ = false;
  const int end = static_cast<int>(text.size());
  SendMessageW(address_, EM_SETSEL, select_from < 0 ? end : select_from, end);
}

bool BrowserWindow::CopyAddressSelection(bool cut) {
  CEF_REQUIRE_UI_THREAD();
  const std::wstring text = WindowText(address_);
  DWORD start = 0;
  DWORD end = 0;
  SendMessageW(address_, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
               reinterpret_cast<LPARAM>(&end));
  if (start >= end || end > text.size()) {
    return false;
  }
  const std::string selected = WideToUtf8(text.substr(start, end - start));
  const Tab* tab = ActiveTab();
  const std::string adjusted = AddressTextForCopy(
      selected, WideToUtf8(text), tab ? tab->url() : std::string());
  if (adjusted == selected) {
    return false;
  }
  SetClipboardText(window_, Utf8ToWide(adjusted), /*secret=*/false);
  if (cut) {
    SendMessageW(address_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L""));
  }
  return true;
}

void BrowserWindow::OnAddressEdited() {
  if (setting_address_ || GetFocus() != address_ || kind_ == Kind::kPopup) {
    return;
  }
  const std::wstring text = WindowText(address_);
  DWORD start = 0;
  DWORD end = 0;
  SendMessageW(address_, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
               reinterpret_cast<LPARAM>(&end));
  allow_inline_ = start == end && end == text.size() &&
                  text.size() > typed_text_.size() &&
                  text.starts_with(typed_text_);
  typed_text_ = text;
  UpdateSuggestions();
}

void BrowserWindow::CloseSuggestions() {
  ++suggest_generation_;
  if (suggest_request_) {
    suggest_request_->Cancel();
    suggest_request_ = nullptr;
  }
  history_matches_.clear();
  search_suggestions_.clear();
  suggestion_rows_.clear();
  suggesting_ = false;
  if (suggestions_) {
    suggestions_->Hide();
  }
}

void BrowserWindow::UpdateSuggestions() {
  Tab* tab = ActiveTab();
  const std::string typed = WideToUtf8(typed_text_);
  if (!tab || typed.find_first_not_of(" \t") == std::string::npos) {
    CloseSuggestions();
    return;
  }
  const std::uint64_t generation = ++suggest_generation_;
  suggesting_ = true;
  history_matches_.clear();
  ShowSuggestions();
  std::weak_ptr<int> alive = alive_;
  HistoryService* history = owner_.History();
  if (history && owner_.HistorySuggestionsEnabled()) {
    history->Suggest(
        tab->profile(), typed, kMaxHistorySuggestions,
        [this, alive, generation](std::vector<HistoryMatch> m) {
          if (alive.expired() || generation != suggest_generation_) {
            return;
          }
          history_matches_ = std::move(m);
          ShowSuggestions();
        });
  }
  if (suggest_request_) {
    suggest_request_->Cancel();
    suggest_request_ = nullptr;
  }
  const std::string suggest_template = owner_.SearchSuggestTemplate();
  if (suggest_template.empty() || !ShouldFetchSearchSuggestions(typed)) {
    search_suggestions_.clear();
    return;
  }
  suggest_request_ = SearchSuggestRequest::Start(
      owner_.RequestContext(tab->profile()),
      BuildSearchUrl(typed, suggest_template),
      [this, alive, generation](std::vector<std::string> suggestions) {
        if (alive.expired() || generation != suggest_generation_) {
          return;
        }
        suggest_request_ = nullptr;
        search_suggestions_ = std::move(suggestions);
        ShowSuggestions();
      });
}

void BrowserWindow::ShowSuggestions() {
  if (!suggesting_ || GetFocus() != address_) {
    return;
  }
  const TabClientDelegate::SearchEngine engine = owner_.SearchEngine();
  const std::string typed = WideToUtf8(typed_text_);
  // Bookmarks visible in the tab's profile (011).
  std::vector<BookmarkMatch> bookmarks;
  BookmarkStore* store = owner_.Bookmarks();
  if (Tab* tab = ActiveTab();
      tab && store && owner_.BookmarkSuggestionsEnabled()) {
    const BookmarkModel& model = store->model();
    for (BookmarkId id : model.Search(typed, tab->profile(), 10)) {
      if (const BookmarkItem* item = model.Find(id)) {
        bookmarks.push_back({.name = item->name, .url = item->url});
      }
    }
  }
  suggestion_rows_ =
      BuildAddressSuggestions({.text = typed,
                               .search_template = engine.url_template,
                               .search_engine_name = engine.name,
                               .history = history_matches_,
                               .search_suggestions = search_suggestions_,
                               .bookmarks = bookmarks});
  if (!suggestions_) {
    suggestions_ = std::make_unique<SuggestionsPopup>(
        window_, [this](int row) { OpenSuggestionRow(row); });
  }
  RECT anchor = address_field_;
  MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
  suggestions_->Show(suggestion_rows_, anchor, theme_, text_font_, icon_font_);
  // The first row's inline completion: the rest of an address typed
  // before, selected so that typing on replaces it.
  if (allow_inline_ && !suggestion_rows_.empty() &&
      !suggestion_rows_.front().inline_completion.empty() &&
      WindowText(address_) == typed_text_) {
    SetAddressText(
        typed_text_ + Utf8ToWide(suggestion_rows_.front().inline_completion),
        static_cast<int>(typed_text_.size()));
  }
}

bool BrowserWindow::HandleSuggestionKey(int key, bool shift) {
  if (!suggestions_ || !suggestions_->visible() || suggestion_rows_.empty()) {
    return false;
  }
  if (key == VK_DOWN || key == VK_UP) {
    const int row =
        std::clamp(suggestions_->selected() + (key == VK_DOWN ? 1 : -1), 0,
                   suggestions_->count() - 1);
    suggestions_->Select(row);
    // The field shows the row's address or query; typed rows the typed
    // text.
    const AddressSuggestion& suggestion =
        suggestion_rows_[static_cast<std::size_t>(row)];
    switch (suggestion.kind) {
      case AddressSuggestion::Kind::kHistory:
      case AddressSuggestion::Kind::kBookmark:
        SetAddressText(Utf8ToWide(suggestion.url));
        break;
      case AddressSuggestion::Kind::kSearch:
        SetAddressText(Utf8ToWide(suggestion.text));
        break;
      case AddressSuggestion::Kind::kTypedUrl:
      case AddressSuggestion::Kind::kTypedSearch:
        SetAddressText(typed_text_);
        break;
    }
    return true;
  }
  if (key == VK_ESCAPE) {
    // The first Escape closes the list and drops the inline completion;
    // the next one restores the page's address.
    SetAddressText(typed_text_);
    CloseSuggestions();
    return true;
  }
  // Shift+Delete removes a history suggestion from the profile's history
  // (013), as in Chrome.
  const int row = suggestions_->selected();
  if (key == VK_DELETE && shift && row >= 0 && row < suggestions_->count() &&
      suggestion_rows_[static_cast<std::size_t>(row)].kind ==
          AddressSuggestion::Kind::kHistory) {
    const std::string url = suggestion_rows_[static_cast<std::size_t>(row)].url;
    Tab* tab = ActiveTab();
    if (HistoryService* history = owner_.History(); history && tab) {
      history->DeletePage(tab->profile(), url);
      owner_.OnHistoryChanged(tab->profile());
    }
    std::erase_if(history_matches_, [&url](const HistoryMatch& match) {
      return match.url == url;
    });
    SetAddressText(typed_text_);
    ShowSuggestions();
    return true;
  }
  return false;
}

void BrowserWindow::OpenSuggestionRow(int row) {
  if (row < 0 || row >= static_cast<int>(suggestion_rows_.size())) {
    return;
  }
  const AddressSuggestion suggestion =
      suggestion_rows_[static_cast<std::size_t>(row)];
  CloseSuggestions();
  if (suggestion.kind == AddressSuggestion::Kind::kBookmark) {
    if (Tab* tab = ActiveTab(); tab && !tab->internal()) {
      tab->MarkNextVisitBookmark();
    }
    NavigateActiveTab(suggestion.url, false);
    return;
  }
  // Addresses and history pages count as typed (Chrome); searches do not.
  NavigateActiveTab(suggestion.url,
                    suggestion.kind == AddressSuggestion::Kind::kTypedUrl ||
                        suggestion.kind == AddressSuggestion::Kind::kHistory);
}

void BrowserWindow::NavigateToAddressBarText() {
  if (!ActiveTab() || kind_ == Kind::kPopup) {
    return;
  }
  if (suggestions_ && suggestions_->visible() &&
      suggestions_->selected() >= 0) {
    OpenSuggestionRow(suggestions_->selected());
    return;
  }
  CloseSuggestions();
  const TabClientDelegate::SearchEngine engine = owner_.SearchEngine();
  const AddressInputResult input = ClassifyAddressInput(
      WideToUtf8(WindowText(address_)), engine.url_template);
  if (input.kind == AddressInputResult::Kind::kEmpty) {
    return;
  }
  // Typed addresses count for history ranking; searches do not (Chrome).
  NavigateActiveTab(input.url, input.kind == AddressInputResult::Kind::kUrl);
}

void BrowserWindow::NavigateActiveTab(const std::string& url, bool typed) {
  Tab* tab = ActiveTab();
  if (!tab) {
    return;
  }
  if (IsInternalPageUrl(url)) {
    OpenInternalPage(url);
    return;
  }
  if (tab->internal()) {
    // An internal page's tab cannot load web pages: a web tab takes its
    // place.
    const TabId internal = tab->id();
    Tab* web = InsertTabFromOpener(tab, true);
    if (typed) {
      web->MarkNextVisitTyped();
    }
    web->CreateBrowser(url, owner_.RequestContext(web->profile()));
    replaced_tabs_.insert(internal);
    CloseTab(internal);
    FocusActiveTab();
    return;
  }
  // An address typed (or chosen from the suggestions) in a new tab is
  // routed like a link (010); in a tab already in use it stays in its
  // profile.
  if (LinkRoutingController* routing = owner_.Routing();
      routing && tab->unused() &&
      routing->RouteUrl(url, LinkSource::kTypedNewTab, *this, tab->id(),
                        true)) {
    return;
  }
  if (typed) {
    tab->MarkNextVisitTyped();
  }
  tab->Navigate(url);
  tab->Focus();
}

std::vector<ProfileId> BrowserWindow::GroupProfiles() const {
  std::vector<ProfileId> profiles;
  for (const TabStripModel::Group& group : model_.groups()) {
    profiles.push_back(group.profile);
  }
  return profiles;
}

std::vector<TabStripModel::Group> BrowserWindow::TabGroups() const {
  return model_.groups();
}

std::wstring BrowserWindow::ActiveTabTitle() const {
  const std::optional<TabId> active = model_.active_id();
  const auto it = active ? tabs_.find(*active) : tabs_.end();
  if (it == tabs_.end() || it->second->unused()) {
    return L"New Tab";
  }
  const Tab& tab = *it->second;
  return Utf8ToWide(tab.title().empty() ? tab.url() : tab.title());
}

void BrowserWindow::LoadTypedUrlInTab(TabId id, const std::string& url) {
  if (Tab* tab = FindTab(id)) {
    tab->MarkNextVisitTyped();
    tab->Navigate(url);
    tab->Focus();
  }
}

void BrowserWindow::OpenUrlNextToTab(TabId opener_id,
                                     const std::string& url,
                                     const ProfileId& profile,
                                     bool foreground) {
  Tab* opener = FindTab(opener_id);
  if (!opener || opener->closing()) {
    OpenTab(url, foreground, profile);
    return;
  }
  Tab* tab = InsertTabFromOpener(opener, foreground);
  tab->CreateBrowser(url, owner_.RequestContext(tab->profile()));
  if (foreground) {
    FocusActiveTab();
  }
}

void BrowserWindow::CloseTabIfUnused(TabId id) {
  if (Tab* tab = FindTab(id); tab && tab->unused()) {
    CloseTab(id);
  }
}

bool BrowserWindow::RouteTabFirstNavigation(Tab& tab, const std::string& url) {
  LinkRoutingController* routing = owner_.Routing();
  if (!routing || !routing->RouteUrl(url, LinkSource::kNewTab, *this, tab.id(),
                                     ActiveTab() == &tab)) {
    return false;
  }
  // Called from inside the navigation: the tab closes afterwards.
  std::weak_ptr<int> alive = alive_;
  const TabId id = tab.id();
  CefPostTask(TID_UI, new FunctionTask([this, alive, id] {
                if (!alive.expired()) {
                  CloseTab(id);
                }
              }));
  return true;
}

bool BrowserWindow::HandleShortcut(int key,
                                   bool control,
                                   bool alt,
                                   bool shift) {
  CEF_REQUIRE_UI_THREAD();
  const ShortcutAction* action = ActionForKeyPress(
      owner_.Shortcuts(),
      WindowsKeyPress(key, TypedCharacter(key, shift), control, alt, shift));
  if (!action) {
    return false;
  }
  // A popup window (window.open() with a size) has no tabs and no toolbar:
  // only what acts on its page.
  static constexpr std::array<std::string_view, 15> kPopupActions = {
      "help",      "open_location", "reload",  "force_reload", "stop",
      "back",      "forward",       "print",   "full_screen",  "find",
      "find_next", "find_previous", "zoom_in", "zoom_out",     "zoom_reset"};
  if (kind_ == Kind::kPopup &&
      std::ranges::find(kPopupActions, action->id) == kPopupActions.end()) {
    return false;
  }
  RunAction(action->id);
  return true;
}

bool BrowserWindow::RunAction(std::string_view action) {
  CEF_REQUIRE_UI_THREAD();
  Tab* tab = ActiveTab();
  // Actions on the active tab; they do nothing without one.
  auto on_tab = [tab](auto&& run) {
    if (tab) {
      run(*tab);
    }
    return true;
  };
  auto switch_tab = [this](auto&& change) {
    change();
    ModelChanged();
    FocusActiveTab();
    return true;
  };
  auto close_scope = [this, tab](TabStripModel::CloseScope scope) {
    if (tab) {
      for (TabId id : model_.TabsToClose(tab->id(), scope)) {
        CloseTab(id);
      }
    }
    return true;
  };
  if (action == "new_tab") {
    OpenTab(std::string(), true);
  } else if (action == "new_window") {
    owner_.OpenWindow(std::string(), ProfileId());
  } else if (action == "open_location") {
    FocusAddressBar();
  } else if (action == "print") {
    return on_tab([](Tab& t) { t.Print(); });
  } else if (action == "close_window") {
    PostMessageW(window_, WM_CLOSE, 0, 0);
  } else if (action == "close_tab") {
    return on_tab([this](Tab& t) { CloseTab(t.id()); });
  } else if (action == "settings") {
    owner_.OpenSettings(std::string());
  } else if (action == "find") {
    return on_tab([](Tab& t) { t.ShowFindBar(); });
  } else if (action == "find_next" || action == "find_previous") {
    const bool forward = action == "find_next";
    return on_tab([forward](Tab& t) { t.FindNext(forward); });
  } else if (action == "command_palette") {
    ShowCommandPalette();
  } else if (action == "stop") {
    return on_tab([](Tab& t) { t.Stop(); });
  } else if (action == "reload") {
    return on_tab([](Tab& t) { t.Reload(); });
  } else if (action == "force_reload") {
    return on_tab([](Tab& t) { t.ReloadIgnoringCache(); });
  } else if (action == "zoom_in" || action == "zoom_out" ||
             action == "zoom_reset") {
    const cef_zoom_command_t zoom = action == "zoom_in" ? CEF_ZOOM_COMMAND_IN
                                    : action == "zoom_out"
                                        ? CEF_ZOOM_COMMAND_OUT
                                        : CEF_ZOOM_COMMAND_RESET;
    return on_tab([zoom](Tab& t) { t.Zoom(zoom); });
  } else if (action == "full_screen") {
    if (fullscreen_tab_) {
      // Leaves the page's full screen, and with it the window's.
      if (Tab* fullscreen_tab = FindTab(*fullscreen_tab_)) {
        fullscreen_tab->ExitFullscreen();
      }
    } else {
      fullscreen_for_page_ = false;
      SetFullscreen(!fullscreen_);
      if (fullscreen_) {
        const std::wstring keys = ShortcutText("full_screen");
        const std::wstring hint = L"Press " +
                                  (keys.empty() ? std::wstring(L"Esc") : keys) +
                                  L" to exit full screen";
        ShowFullscreenHint(hint.c_str());
      }
    }
  } else if (action == "devtools") {
    return on_tab([](Tab& t) { t.SetDevToolsOn(!t.devtools_on()); });
  } else if (action == "devtools_console") {
    return on_tab([](Tab& t) { t.ShowDevToolsConsole(); });
  } else if (action == "devtools_inspect") {
    return on_tab([](Tab& t) { t.StartDevToolsElementPicker(); });
  } else if (action == "devtools_utilities") {
    return on_tab(
        [](Tab& t) { t.ShowDevToolsUtility(std::string(), std::nullopt); });
  } else if (action == "back") {
    return on_tab([](Tab& t) { t.GoBack(); });
  } else if (action == "forward") {
    return on_tab([](Tab& t) { t.GoForward(); });
  } else if (action == "home") {
    // The new tab page, as on macOS.
    if (tab) {
      NavigateActiveTab("about:blank", false);
      FocusAddressBar();
    }
  } else if (action == "reopen_closed_tab") {
    owner_.ReopenClosed(std::nullopt);
  } else if (action == "show_history") {
    OpenInternalPage("brouk://history/");
  } else if (action == "clear_browsing_data") {
    owner_.OpenClearBrowsingData();
  } else if (action == "bookmark_page") {
    BookmarkPage();
  } else if (action == "bookmark_all_tabs") {
    BookmarkAllTabs();
  } else if (action == "bookmark_manager") {
    ShowBookmarkManager();
  } else if (action == "toggle_bookmarks_bar") {
    ToggleBookmarksBar();
  } else if (action == "passwords") {
    OpenInternalPage("brouk://passwords/");
  } else if (action == "show_downloads") {
    ShowDownloads();
  } else if (action == "task_manager") {
    owner_.OpenTaskManager(std::string());
  } else if (action == "next_tab") {
    return switch_tab([this] { model_.ActivateNext(); });
  } else if (action == "previous_tab") {
    return switch_tab([this] { model_.ActivatePrevious(); });
  } else if (action.starts_with("select_tab_") && action.size() == 12 &&
             action.back() >= '1' && action.back() <= '8') {
    const int number = action.back() - '0';
    return switch_tab(
        [this, number] { model_.ActivateByShortcutNumber(number); });
  } else if (action == "select_last_tab") {
    return switch_tab([this] { model_.ActivateByShortcutNumber(9); });
  } else if (action == "new_tab_right") {
    return on_tab([this](Tab& t) { OpenTabAfter(t.id(), std::string()); });
  } else if (action == "duplicate_tab") {
    return on_tab([this](Tab& t) {
      if (!t.internal()) {
        OpenTabAfter(t.id(), t.url());
      }
    });
  } else if (action == "move_tab_new_window") {
    return on_tab([this](Tab& t) {
      RECT frame = {};
      GetWindowRect(window_, &frame);
      OffsetRect(&frame, Scale(30), Scale(30));
      MoveTabsToNewWindow({t.id()}, frame);
    });
  } else if (action == "pin_tab") {
    return on_tab([this](Tab& t) {
      model_.SetPinned(t.id(), !model_.IsPinned(t.id()));
      ModelChanged();
    });
  } else if (action == "mute_tab") {
    return on_tab([](Tab& t) { t.SetMuted(!t.muted()); });
  } else if (action == "close_other_tabs") {
    return close_scope(TabStripModel::CloseScope::kOthers);
  } else if (action == "close_tabs_left") {
    return close_scope(TabStripModel::CloseScope::kLeft);
  } else if (action == "close_tabs_right") {
    return close_scope(TabStripModel::CloseScope::kRight);
  } else if (action == "site_info") {
    ShowSiteInfo();
  } else if (action == "manage_profiles") {
    owner_.OpenProfileManager();
  } else if (action == "help") {
    owner_.OpenHelp(std::string());
  } else {
    return false;
  }
  return true;
}

std::wstring BrowserWindow::ShortcutText(std::string_view action) {
  const ShortcutMap& shortcuts = owner_.Shortcuts();
  auto it = shortcuts.find(action);
  if (it == shortcuts.end() || it->second.empty()) {
    return {};
  }
  return Utf8ToWide(DisplayShortcut(it->second.front()));
}

std::wstring BrowserWindow::MenuLabel(std::wstring_view label,
                                      std::string_view action) {
  std::wstring text(label);
  if (const std::wstring keys = ShortcutText(action); !keys.empty()) {
    text += L"\t" + keys;
  }
  return text;
}

void BrowserWindow::OnTabChanged(Tab& tab) {
  owner_.OnSessionChanged();
  if (model_.active_id() == tab.id()) {
    UpdateToolbar();
    // A new tab got a page, or back: the bar comes or goes (011).
    if (BookmarksBarShown() != bookmarks_bar_shown_) {
      UpdateBookmarksBar();
    }
  }
  UpdateSpinner();
  InvalidateStrip();
}

void BrowserWindow::OnTabClosed(Tab& tab) {
  const TabId id = tab.id();
  auto it = tabs_.find(id);
  if (it == tabs_.end()) {
    return;
  }
  if (fullscreen_tab_ == id) {
    OnTabFullscreenChanged(tab, false);
  }
  // A tab closed on its own can be reopened; a window closing as a whole
  // is kept as one entry (WM_DESTROY). The last tab of a window counts as
  // a tab (Chrome).
  const bool replaced = replaced_tabs_.erase(id) > 0;
  opened_from_.erase(id);
  if (const std::optional<std::size_t> index = model_.IndexOf(id);
      index && !replaced && !closing_ && kind_ == Kind::kNormal &&
      !discarded_profiles_.contains(tab.profile())) {
    owner_.OnTabClosedToReopen(ClosedTabFor(tab, *index));
  }
  model_.RemoveTab(id);
  // Deleted from a task: this is called from inside the tab.
  std::shared_ptr<Tab> closed(it->second.release());
  tabs_.erase(it);
  closed->SetVisible(false);
  CefPostTask(TID_UI, new FunctionTask([closed] {}));
  if (tabs_.empty()) {
    // The last tab closes its window, as in Chrome.
    closing_ = true;
    PostMessageW(window_, WM_CLOSE, 0, 0);
    return;
  }
  ModelChanged();
  if (!closing_) {
    FocusActiveTab();
  }
}

void BrowserWindow::OnTabCloseCancelled(Tab& tab) {
  replaced_tabs_.erase(tab.id());
  if (closing_) {
    // The window stays open with this tab. Those that closed already become
    // tabs closed on their own, so each can be reopened.
    closing_ = false;
    for (std::size_t i = 0; i < closed_snapshot_.size(); ++i) {
      if (!tabs_.contains(closed_snapshot_ids_[i])) {
        owner_.OnTabClosedToReopen(std::move(closed_snapshot_[i]));
      }
    }
    closed_snapshot_.clear();
    closed_snapshot_ids_.clear();
  }
  owner_.OnWindowCloseCancelled(*this);
}

std::optional<PopupHost> BrowserWindow::OnTabPopup(
    Tab& opener,
    const PopupRequest& request) {
  // Popups that were created are no longer pending.
  std::erase_if(pending_popups_, [this](const auto& entry) {
    BrowserWindow* window = entry.second.first;
    if (!owner_.IsOpenWindow(window)) {
      return true;
    }
    Tab* tab = window->FindTab(entry.second.second);
    return !tab || tab->has_browser();
  });
  // Links that open a new tab (target=_blank) are routed (010); popups a
  // script opens as a window are not, so sign-in popups keep their opener.
  // CEF cannot tell a link from window.open() without features, so those
  // are routed too. A tab opened blank is routed at its first page.
  const bool blank =
      request.target_url.empty() || request.target_url == "about:blank";
  const bool foreground = request.disposition != CEF_WOD_NEW_BACKGROUND_TAB;
  if (LinkRoutingController* routing = owner_.Routing();
      routing && !request.wants_popup_window && !blank &&
      routing->RouteUrl(request.target_url, LinkSource::kNewTab, *this,
                        opener.id(), foreground)) {
    return std::nullopt;
  }
  // window.open() with size features opens a popup window (Chrome); other
  // popups become tabs next to their opener.
  BrowserWindow* target = this;
  if (request.wants_popup_window) {
    target = owner_.OpenPopupWindow(request.width > 0 ? request.width : 640,
                                    request.height > 0 ? request.height : 480);
    if (!target) {
      return std::nullopt;
    }
  }
  Tab* tab = target->InsertTabFromOpener(&opener, foreground);
  if (blank && !request.wants_popup_window) {
    tab->RouteFirstNavigation();
  }
  pending_popups_[{opener.id(), request.popup_id}] = {target, tab->id()};
  return tab->PopupHostForBrowser();
}

void BrowserWindow::OnTabPopupAborted(Tab& opener, int popup_id) {
  auto it = pending_popups_.find({opener.id(), popup_id});
  if (it == pending_popups_.end()) {
    return;
  }
  const auto [window, tab] = it->second;
  pending_popups_.erase(it);
  if (owner_.IsOpenWindow(window)) {
    window->RemoveUncreatedTab(tab);
  }
}

void BrowserWindow::OpenUrlFromTab(Tab& opener,
                                   const std::string& url,
                                   OpenDisposition disposition) {
  // Ctrl-click, middle-click, "Open link in new tab": routed (010).
  if (LinkRoutingController* routing = owner_.Routing();
      routing &&
      routing->RouteUrl(url, LinkSource::kNewTab, *this, opener.id(),
                        disposition != OpenDisposition::kNewBackgroundTab)) {
    return;
  }
  if (disposition == OpenDisposition::kNewWindow) {
    owner_.OpenWindow(url, opener.profile());
    return;
  }
  const bool foreground = disposition == OpenDisposition::kNewForegroundTab;
  Tab* tab = InsertTabFromOpener(&opener, foreground);
  tab->CreateBrowser(url, owner_.RequestContext(tab->profile()));
  if (foreground) {
    FocusActiveTab();
  }
}

bool BrowserWindow::OnTabKey(const CefKeyEvent& event) {
  if (event.type != KEYEVENT_RAWKEYDOWN) {
    return false;
  }
  return HandleShortcut(event.windows_key_code,
                        (event.modifiers & EVENTFLAG_CONTROL_DOWN) != 0,
                        (event.modifiers & EVENTFLAG_ALT_DOWN) != 0,
                        (event.modifiers & EVENTFLAG_SHIFT_DOWN) != 0);
}

TabClientDelegate::SearchEngine BrowserWindow::TabSearchEngine() {
  return owner_.SearchEngine();
}

LRESULT BrowserWindow::OnNcCalcSize(WPARAM wparam, LPARAM lparam) {
  if (wparam && fullscreen_) {
    return 0;  // No frame: the client area is the whole window.
  }
  if (!wparam || kind_ == Kind::kPopup) {
    return DefWindowProcW(window_, WM_NCCALCSIZE, wparam, lparam);
  }
  // The system computes the frame with its title bar; the client area then
  // takes the title bar's place, keeping the side and bottom borders.
  auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
  const LONG top = params->rgrc[0].top;
  const LRESULT result = DefWindowProcW(window_, WM_NCCALCSIZE, wparam, lparam);
  params->rgrc[0].top = top;
  if (IsZoomed(window_)) {
    // A maximised window reaches beyond the screen by its border.
    params->rgrc[0].top += ResizeBorderHeight();
  }
  return result;
}

LRESULT BrowserWindow::OnNcHitTest(LPARAM lparam) {
  if (fullscreen_) {
    return HTCLIENT;
  }
  const LRESULT system = DefWindowProcW(window_, WM_NCHITTEST, 0, lparam);
  if (system != HTCLIENT || kind_ == Kind::kPopup) {
    return system;  // Side and bottom borders, or a normal title bar.
  }
  POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
  ScreenToClient(window_, &point);
  RECT client = {};
  GetClientRect(window_, &client);
  if (!IsZoomed(window_)) {
    // The top border is inside our client area.
    const int border = ResizeBorderHeight();
    if (point.y < border) {
      if (point.x < border * 2) {
        return HTTOPLEFT;
      }
      if (point.x >= client.right - border * 2) {
        return HTTOPRIGHT;
      }
      return HTTOP;
    }
  }
  if (point.y < StripBounds().bottom) {
    switch (strip_.HitTest(point).part) {
      case TabStrip::Part::kMinimize:
        return HTMINBUTTON;
      case TabStrip::Part::kMaximize:
        return HTMAXBUTTON;  // Windows 11 shows snap layouts on it.
      case TabStrip::Part::kClose:
        return HTCLOSE;
      case TabStrip::Part::kTab:
      case TabStrip::Part::kTabClose:
      case TabStrip::Part::kTabAudio:
      case TabStrip::Part::kNewTab:
      case TabStrip::Part::kGroupLabel:
        return HTCLIENT;
      case TabStrip::Part::kNone:
        return HTCAPTION;  // Drags the window; double-click maximises.
    }
  }
  return HTCLIENT;
}

void BrowserWindow::OnNcButton(UINT message, WPARAM hit_code) {
  TabStrip::Part part = TabStrip::Part::kNone;
  switch (hit_code) {
    case HTMINBUTTON:
      part = TabStrip::Part::kMinimize;
      break;
    case HTMAXBUTTON:
      part = TabStrip::Part::kMaximize;
      break;
    case HTCLOSE:
      part = TabStrip::Part::kClose;
      break;
    default:
      break;
  }
  switch (message) {
    case WM_NCMOUSEMOVE:
      if (hover_.part != part) {
        hover_ = {part, 0};
        InvalidateStrip();
      }
      if (!tracking_mouse_) {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE | TME_NONCLIENT,
                                 window_, 0};
        tracking_mouse_ = TrackMouseEvent(&track) != FALSE;
      }
      break;
    case WM_NCLBUTTONDOWN:
      pressed_ = {part, 0};
      InvalidateStrip();
      break;
    case WM_NCLBUTTONUP:
      if (part != TabStrip::Part::kNone && pressed_.part == part) {
        if (part == TabStrip::Part::kMinimize) {
          ShowWindow(window_, SW_MINIMIZE);
        } else if (part == TabStrip::Part::kMaximize) {
          ShowWindow(window_, IsZoomed(window_) ? SW_RESTORE : SW_MAXIMIZE);
        } else {
          PostMessageW(window_, WM_CLOSE, 0, 0);
        }
      }
      pressed_ = {};
      InvalidateStrip();
      break;
    default:
      break;
  }
}

std::optional<ProfileId> BrowserWindow::DropTarget(POINT point) const {
  if (!drag_tab_ || !dragging_) {
    return std::nullopt;
  }
  const std::optional<ProfileId> group = strip_.GroupAt(point);
  const ProfileId* own = model_.ProfileOf(*drag_tab_);
  if (!group || !own || *group == *own) {
    return std::nullopt;
  }
  return group;
}

void BrowserWindow::MoveTabToProfile(TabId id, const ProfileId& profile) {
  Tab* tab = FindTab(id);
  if (!tab || tab->closing() || tab->profile() == profile) {
    return;
  }
  const std::wstring name = Utf8ToWide(owner_.ProfileLook(profile).name);
  BrowserWindowOwner& owner = owner_;
  // The question's answer comes later: the window may have closed by then.
  tab->AskMoveToProfile(name, [this, &owner, id, profile](bool move) {
    if (!move || !owner.IsOpenWindow(this)) {
      return;
    }
    Tab* moved = FindTab(id);
    if (!moved || moved->closing()) {
      return;
    }
    const std::string url =
        IsBlank(moved->url()) ? std::string() : moved->url();
    OpenTab(url, true, profile);
    replaced_tabs_.insert(id);
    CloseTab(id);
  });
}

// Moving tabs between windows (026).

std::vector<TabId> BrowserWindow::TabIdsInProfile(
    const ProfileId& profile) const {
  std::vector<TabId> ids;
  for (const TabStripModel::Group& group : model_.groups()) {
    if (group.profile == profile) {
      for (std::size_t i = group.start; i < group.start + group.count; ++i) {
        ids.push_back(model_.id_at(i));
      }
    }
  }
  return ids;
}

std::size_t BrowserWindow::PositionInGroup(TabId id) const {
  const std::optional<std::size_t> index = model_.IndexOf(id);
  const ProfileId* profile = model_.ProfileOf(id);
  if (!index || !profile) {
    return 0;
  }
  for (const TabStripModel::Group& group : model_.groups()) {
    if (group.profile == *profile) {
      return *index - group.start;
    }
  }
  return 0;
}

std::vector<BrowserWindow::MovedTab> BrowserWindow::DetachTabs(
    const std::vector<TabId>& ids) {
  std::vector<MovedTab> moved;
  const std::optional<TabId> active = model_.active_id();
  for (TabId id : ids) {
    auto it = tabs_.find(id);
    if (it == tabs_.end() || it->second->closing()) {
      continue;
    }
    Tab& tab = *it->second;
    if (fullscreen_tab_ == id) {
      tab.ExitFullscreen();
      OnTabFullscreenChanged(tab, false);
    }
    if (password_prompt_tab_ == id) {
      password_prompt_tab_ = 0;
    }
    if (password_list_tab_ == id) {
      ClosePasswordList();
    }
    MovedTab entry;
    entry.pinned = model_.IsPinned(id);
    entry.was_active = active == id;
    if (auto from = opened_from_.find(id); from != opened_from_.end()) {
      entry.opened_from = from->second;
      opened_from_.erase(from);
    }
    model_.RemoveTab(id);
    tab.SetVisible(false);
    entry.tab = std::move(it->second);
    tabs_.erase(it);
    moved.push_back(std::move(entry));
  }
  const bool active_moved = std::ranges::any_of(
      moved, [](const MovedTab& entry) { return entry.was_active; });
  if (active_moved && password_prompt_) {
    ClosePasswordPrompt();
  }
  if (!moved.empty() && !tabs_.empty()) {
    ModelChanged();
    if (active_moved) {
      FocusActiveTab();
    }
  }
  return moved;
}

void BrowserWindow::AttachTabs(std::vector<MovedTab> tabs,
                               std::size_t position,
                               std::size_t group_index) {
  if (tabs.empty()) {
    return;
  }
  TabId chosen = tabs.front().tab->id();
  for (const MovedTab& entry : tabs) {
    if (entry.was_active) {
      chosen = entry.tab->id();
    }
  }
  // Each tab goes right after the one moved before it on its side of the
  // pinned tabs, so the tabs keep their order.
  std::optional<TabId> last_pinned;
  std::optional<TabId> last_unpinned;
  for (MovedTab& entry : tabs) {
    Tab& tab = *entry.tab;
    const TabId id = tab.id();
    tab.MoveToWindow(*this, window_);
    tab.SetBounds(ContentBounds());
    if (entry.opened_from) {
      opened_from_[id] = *entry.opened_from;
    }
    std::optional<TabId>& previous = entry.pinned ? last_pinned : last_unpinned;
    const std::size_t at = previous ? PositionInGroup(*previous) + 1 : position;
    tabs_[id] = std::move(entry.tab);
    model_.InsertMovedTab(id, tabs_[id]->profile(), at, entry.pinned,
                          group_index, id == chosen);
    previous = id;
  }
  ModelChanged();
  FocusActiveTab();
}

void BrowserWindow::CloseIfEmpty() {
  if (tabs_.empty() && !closing_) {
    closing_ = true;
    PostMessageW(window_, WM_CLOSE, 0, 0);
  }
}

void BrowserWindow::MoveTabsTo(const std::vector<TabId>& ids,
                               BrowserWindow& target,
                               std::size_t position,
                               std::size_t group_index) {
  if (&target == this || ids.empty() || target.closing()) {
    return;
  }
  std::vector<MovedTab> moved = DetachTabs(ids);
  if (moved.empty()) {
    return;
  }
  target.AttachTabs(std::move(moved), position, group_index);
  target.Activate();
  CloseIfEmpty();
}

void BrowserWindow::MoveTabsToNewWindow(const std::vector<TabId>& ids,
                                        const RECT& frame) {
  // A window's only tabs stay where they are: moving them to a new window
  // would only replace the window.
  if (ids.empty() || ids.size() >= model_.count()) {
    return;
  }
  BrowserWindow* target = owner_.OpenWindowForMovedTabs(frame);
  if (!target) {
    return;
  }
  target->AttachTabs(DetachTabs(ids), 0, 0);
  target->Show();
  target->Activate();
  CloseIfEmpty();
}

void BrowserWindow::AppendMoveMenu(HMENU menu,
                                   UINT new_window_command,
                                   bool new_window_item,
                                   std::vector<BrowserWindow*>& targets) {
  if (new_window_item) {
    AppendMenuW(menu, MF_STRING | (model_.count() > 1 ? 0 : MF_GRAYED),
                new_window_command, L"New window");
  }
  for (BrowserWindow* window : owner_.NormalWindows()) {
    if (window == this) {
      continue;
    }
    // Named by the active tab, with how many more it has (Chrome).
    std::wstring title = window->ActiveTabTitle();
    if (title.size() > 60) {
      title = title.substr(0, 57) + L"…";
    }
    if (const std::size_t more = window->model_.count(); more > 1) {
      title += L" and " + std::to_wstring(more - 1) + L" more";
    }
    if (targets.empty() && new_window_item) {
      AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING,
                new_window_command + 1 + static_cast<UINT>(targets.size()),
                title.c_str());
    targets.push_back(window);
  }
}

void BrowserWindow::MoveTabsByMenu(const std::vector<TabId>& ids,
                                   UINT command,
                                   UINT new_window_command,
                                   const std::vector<BrowserWindow*>& targets) {
  if (command == new_window_command) {
    RECT frame = {};
    GetWindowRect(window_, &frame);
    OffsetRect(&frame, Scale(30), Scale(30));
    MoveTabsToNewWindow(ids, frame);
    return;
  }
  const std::size_t index = command - new_window_command - 1;
  if (index < targets.size() && owner_.IsOpenWindow(targets[index])) {
    MoveTabsTo(ids, *targets[index]);
  }
}

void BrowserWindow::ShowGroupMenu(const ProfileId& profile,
                                  POINT screen_point) {
  const std::vector<TabId> ids = TabIdsInProfile(profile);
  if (ids.empty()) {
    return;
  }
  HMENU menu = CreatePopupMenu();
  HMENU move = CreatePopupMenu();
  std::vector<BrowserWindow*> targets;
  AppendMoveMenu(move, kFirstMoveGroupCommand, false, targets);
  // Chrome's group menu: "Move group to new window".
  AppendMenuW(menu, MF_STRING | (ids.size() < model_.count() ? 0 : MF_GRAYED),
              kFirstMoveGroupCommand, L"Move group to new window");
  AppendMenuW(menu, MF_POPUP | (targets.empty() ? MF_GRAYED : 0),
              reinterpret_cast<UINT_PTR>(move),
              L"Move group to another window");
  // The profile's SSH tunnel (017).
  using Command = BrowserWindowOwner::TunnelCommand;
  const int tunnel = owner_.ProfileLook(profile).tunnel;
  if (tunnel >= 0) {
    const bool running = tunnel == 1 || tunnel == 2;  // Connecting, connected.
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    auto item = [&](Command command, const wchar_t* text) {
      AppendMenuW(menu, MF_STRING,
                  kFirstTunnelCommand + static_cast<UINT>(command), text);
    };
    if (running) {
      item(Command::kDisconnect, L"Disconnect SSH tunnel");
      item(Command::kReconnect, L"Reconnect SSH tunnel");
    } else {
      item(Command::kConnect, L"Connect SSH tunnel");
    }
    item(Command::kShowLog, L"Show SSH tunnel log");
  }
  const UINT command = static_cast<UINT>(TrackPopupMenuEx(
      menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
      screen_point.x, screen_point.y, window_, nullptr));
  DestroyMenu(menu);  // With its submenu.
  if (command >= kFirstTunnelCommand &&
      command <= kFirstTunnelCommand + static_cast<UINT>(Command::kShowLog)) {
    owner_.TunnelAction(
        profile, static_cast<Command>(command - kFirstTunnelCommand), *this);
  } else if (command) {
    MoveTabsByMenu(TabIdsInProfile(profile), command, kFirstMoveGroupCommand,
                   targets);
  }
}

HBITMAP BrowserWindow::SnapshotStrip(const RECT& part) {
  const RECT strip = StripBounds();
  HDC dc = GetDC(window_);
  HDC buffer = CreateCompatibleDC(dc);
  HBITMAP whole = CreateCompatibleBitmap(dc, strip.right, strip.bottom);
  HGDIOBJ previous = SelectObject(buffer, whole);
  PaintStrip(buffer);
  const int width = part.right - part.left;
  const int height = part.bottom - part.top;
  HDC cut = CreateCompatibleDC(dc);
  HBITMAP image = CreateCompatibleBitmap(dc, width, height);
  HGDIOBJ previous_cut = SelectObject(cut, image);
  BitBlt(cut, 0, 0, width, height, buffer, part.left, part.top, SRCCOPY);
  SelectObject(cut, previous_cut);
  DeleteDC(cut);
  SelectObject(buffer, previous);
  DeleteObject(whole);
  DeleteDC(buffer);
  ReleaseDC(window_, dc);
  return image;
}

void BrowserWindow::StartDragOut(std::vector<TabId> ids,
                                 const ProfileId& profile,
                                 bool group,
                                 const RECT& part,
                                 POINT point) {
  if (ids.empty() || kind_ != Kind::kNormal) {
    return;
  }
  DragOut drag;
  drag.move_window = ids.size() >= model_.count();
  drag.ids = std::move(ids);
  drag.profile = profile;
  drag.group = group;
  POINT screen = point;
  ClientToScreen(window_, &screen);
  if (drag.move_window) {
    if (IsZoomed(window_)) {
      // A maximised window is restored under the mouse first (Chrome).
      ShowWindow(window_, SW_RESTORE);
      RECT restored = {};
      GetWindowRect(window_, &restored);
      const int width = restored.right - restored.left;
      SetWindowPos(window_, nullptr, screen.x - width / 2, screen.y - point.y,
                   0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    GetWindowRect(window_, &drag.start_frame);
    drag.grab = {screen.x - drag.start_frame.left,
                 screen.y - drag.start_frame.top};
  } else {
    const SIZE size = {part.right - part.left, part.bottom - part.top};
    drag.grab = {point.x - part.left, point.y - part.top};
    drag.image = std::make_unique<TabDragImage>(
        SnapshotStrip(part), size,
        POINT{screen.x - drag.grab.x, screen.y - drag.grab.y});
  }
  drag_tab_.reset();
  drag_group_.reset();
  pressed_ = {};
  dragging_ = false;
  drag_out_ = std::move(drag);
  // Escape reaches the window, not the page, while dragging.
  SetFocus(window_);
  if (GetCapture() != window_) {
    SetCapture(window_);
  }
  InvalidateStrip();
}

BrowserWindow* BrowserWindow::WindowAt(POINT screen, bool skip_self) const {
  const HWND image =
      drag_out_ && drag_out_->image ? drag_out_->image->hwnd() : nullptr;
  for (HWND window = GetTopWindow(nullptr); window;
       window = GetWindow(window, GW_HWNDNEXT)) {
    if (window == image || (skip_self && window == window_) ||
        !IsWindowVisible(window) || IsIconic(window) ||
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TRANSPARENT) != 0) {
      continue;
    }
    // Windows of suspended apps are "visible" but hidden by the system.
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked,
                                        sizeof(cloaked))) &&
        cloaked) {
      continue;
    }
    RECT frame = {};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS,
                                     &frame, sizeof(frame)))) {
      GetWindowRect(window, &frame);
    }
    if (!PtInRect(&frame, screen)) {
      continue;
    }
    for (BrowserWindow* browser : owner_.NormalWindows()) {
      if (browser->hwnd() == window) {
        return browser;
      }
    }
    return nullptr;  // Another window is in front.
  }
  return nullptr;
}

std::optional<TabStrip::DropPlace> BrowserWindow::DragOver(
    POINT screen,
    const ProfileId& profile,
    const std::vector<TabId>& excluded,
    bool group) {
  POINT point = screen;
  ScreenToClient(window_, &point);
  if (kind_ != Kind::kNormal || fullscreen_ || !strip_.InDropArea(point)) {
    HideDropMark();
    return std::nullopt;
  }
  const TabStrip::DropPlace place =
      strip_.DropPlaceAt(point.x, profile, model_, excluded, group);
  if (drop_mark_ != place.mark_x) {
    drop_mark_ = place.mark_x;
    InvalidateStrip();
  }
  return place;
}

void BrowserWindow::HideDropMark() {
  if (drop_mark_) {
    drop_mark_.reset();
    InvalidateStrip();
  }
}

void BrowserWindow::ContinueDragOut(POINT screen) {
  if (!drag_out_) {
    return;
  }
  DragOut& drag = *drag_out_;
  if (drag.move_window) {
    SetWindowPos(window_, nullptr, screen.x - drag.grab.x,
                 screen.y - drag.grab.y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  } else if (drag.image) {
    drag.image->MoveTo({screen.x - drag.grab.x, screen.y - drag.grab.y});
  }
  // The front window under the mouse decides; its strip takes the tabs,
  // the rest of it does not.
  BrowserWindow* over = WindowAt(screen, drag.move_window);
  std::optional<TabStrip::DropPlace> place;
  if (over) {
    place = over->DragOver(screen, drag.profile,
                           over == this ? drag.ids : std::vector<TabId>(),
                           drag.group);
  }
  if (drag.target && drag.target != over && owner_.IsOpenWindow(drag.target)) {
    drag.target->HideDropMark();
  }
  drag.target = place ? over : nullptr;
  if (place) {
    drag.place = *place;
  }
}

void BrowserWindow::EndDragOut(bool drop) {
  if (!drag_out_) {
    return;
  }
  // Taken first: releasing the mouse comes back here (WM_CAPTURECHANGED).
  DragOut drag = std::move(*drag_out_);
  drag_out_.reset();
  if (GetCapture() == window_) {
    ReleaseCapture();
  }
  drag.image.reset();
  BrowserWindow* target =
      drag.target && owner_.IsOpenWindow(drag.target) ? drag.target : nullptr;
  if (target) {
    target->HideDropMark();
  }
  InvalidateStrip();
  if (!drop) {
    if (drag.move_window) {
      SetWindowPos(window_, nullptr, drag.start_frame.left,
                   drag.start_frame.top, 0, 0,
                   SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    FocusActiveTab();
    return;
  }
  if (!target) {
    // Dropped outside any strip: a moved window stays where it is, other
    // tabs open in a new window under the mouse, of this window's size.
    if (!drag.move_window) {
      POINT screen = {};
      GetCursorPos(&screen);
      WINDOWPLACEMENT placement = {};
      placement.length = sizeof(placement);
      GetWindowPlacement(window_, &placement);
      const RECT& normal = placement.rcNormalPosition;
      const int left = screen.x - Scale(150);
      const int top = screen.y - Scale(kStripHeight) / 2;
      MoveTabsToNewWindow(drag.ids,
                          {left, top, left + normal.right - normal.left,
                           top + normal.bottom - normal.top});
    } else {
      FocusActiveTab();
    }
    return;
  }
  const TabStrip::DropPlace& place = drag.place;
  if (target == this) {
    if (drag.group) {
      model_.MoveGroup(drag.profile, place.group_index);
      ModelChanged();
    } else if (place.other_profile) {
      MoveTabToProfile(drag.ids.front(), *place.other_profile);
    } else {
      for (const TabStripModel::Group& group : model_.groups()) {
        if (group.profile == drag.profile) {
          model_.MoveTab(drag.ids.front(), group.start + place.position);
        }
      }
      ModelChanged();
    }
    FocusActiveTab();
    return;
  }
  MoveTabsTo(drag.ids, *target, place.position, place.group_index);
  if (!drag.group && place.other_profile && drag.ids.size() == 1) {
    target->MoveTabToProfile(drag.ids.front(), *place.other_profile);
  }
}

void BrowserWindow::OnMouse(UINT message, POINT point) {
  TabStrip::Hit hit = strip_.HitTest(point);
  // A tab dragged over another profile's group: that group's label is
  // highlighted, where the tab goes when dropped.
  if (const std::optional<ProfileId> target = DropTarget(point)) {
    hit = {TabStrip::Part::kGroupLabel, 0, *target};
  }
  switch (message) {
    case WM_MOUSEMOVE: {
      if (!tracking_mouse_) {
        TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, window_, 0};
        tracking_mouse_ = TrackMouseEvent(&track) != FALSE;
      }
      POINT screen = point;
      ClientToScreen(window_, &screen);
      if (drag_out_) {
        ContinueDragOut(screen);
        break;
      }
      const int threshold =
          GetSystemMetricsForDpi(SM_CXDRAG, GetDpiForWindow(window_));
      const bool moved_far = std::abs(point.x - drag_start_.x) > threshold ||
                             std::abs(point.y - drag_start_.y) > threshold;
      if (drag_tab_ && (dragging_ || moved_far) &&
          (model_.count() == 1 || !strip_.InDropArea(point))) {
        // Out of the strip, or the window's only tab: the tab leaves the
        // strip (026); the only tab takes its window along (Chrome).
        if (const std::optional<RECT> rect = strip_.TabRect(*drag_tab_)) {
          const ProfileId* profile = model_.ProfileOf(*drag_tab_);
          StartDragOut({*drag_tab_}, profile ? *profile : ProfileId(), false,
                       *rect, point);
          ContinueDragOut(screen);
          break;
        }
      }
      if (drag_group_ && (dragging_ || moved_far)) {
        const ProfileId profile = *drag_group_;
        const std::vector<TabId> ids = TabIdsInProfile(profile);
        const std::optional<RECT> label = strip_.GroupLabelRect(profile);
        if (!ids.empty() && label &&
            (ids.size() >= model_.count() || !strip_.InDropArea(point))) {
          StartDragOut(ids, profile, true, *label, point);
          ContinueDragOut(screen);
          break;
        }
        dragging_ = true;
        // Within the strip the group moves as the mouse passes the middle
        // of another group; the default profile's stays last.
        if (!strip_.IsLastGroup(profile)) {
          const TabStrip::DropPlace place =
              strip_.DropPlaceAt(point.x, profile, model_, ids, true);
          if (model_.MoveGroup(profile, place.group_index)) {
            ModelChanged();
          }
        }
      }
      if (drag_tab_) {
        // A tab moves once the mouse has moved far enough (the system's
        // drag threshold).
        if (!dragging_ && std::abs(point.x - drag_start_.x) > threshold) {
          dragging_ = true;
        }
        if (dragging_) {
          const std::optional<TabId> target = strip_.TabAtX(point.x);
          const std::optional<std::size_t> index =
              target ? model_.IndexOf(*target) : std::nullopt;
          if (index && target != drag_tab_ &&
              model_.MoveTab(*drag_tab_, *index)) {
            ModelChanged();
          }
        }
      }
      if (!(hover_ == hit)) {
        hover_ = hit;
        InvalidateStrip();
        if (tooltip_) {
          // The next tip asks for its text again (TTN_GETDISPINFO).
          SendMessageW(tooltip_, TTM_POP, 0, 0);
          SendMessageW(tooltip_, TTM_UPDATE, 0, 0);
        }
      }
      break;
    }
    case WM_LBUTTONDOWN:
      if (hit.part == TabStrip::Part::kTab) {
        if (model_.ActivateTab(hit.tab)) {
          ModelChanged();
          FocusActiveTab();
        }
        drag_tab_ = hit.tab;
        drag_start_ = point;
        SetCapture(window_);
      } else if (hit.part == TabStrip::Part::kTabClose ||
                 hit.part == TabStrip::Part::kTabAudio ||
                 hit.part == TabStrip::Part::kNewTab ||
                 hit.part == TabStrip::Part::kGroupLabel) {
        if (hit.part == TabStrip::Part::kGroupLabel) {
          drag_group_ = hit.profile;  // Dragging the label moves the group.
          drag_start_ = point;
        }
        pressed_ = hit;
        SetCapture(window_);
        InvalidateStrip();
      }
      break;
    case WM_LBUTTONUP: {
      if (drag_out_) {
        EndDragOut(true);
        break;
      }
      const TabStrip::Hit pressed = pressed_;
      const std::optional<TabId> dropped = drag_tab_;
      const std::optional<ProfileId> target = DropTarget(point);
      const bool group_dragged = drag_group_ && dragging_;
      pressed_ = {};
      drag_tab_.reset();
      drag_group_.reset();
      dragging_ = false;
      if (GetCapture() == window_) {
        ReleaseCapture();
      }
      if (dropped && target) {
        MoveTabToProfile(*dropped, *target);
      } else if (pressed == hit && hit.part == TabStrip::Part::kTabClose) {
        CloseTab(hit.tab);
      } else if (pressed == hit && hit.part == TabStrip::Part::kTabAudio) {
        // The speaker mutes or unmutes the tab (Chrome, 003).
        if (Tab* tab = FindTab(hit.tab)) {
          tab->SetMuted(!tab->muted());
        }
      } else if (pressed == hit && hit.part == TabStrip::Part::kNewTab) {
        OpenTab(std::string(), true, hit.profile);
      } else if (pressed == hit && hit.part == TabStrip::Part::kGroupLabel &&
                 !group_dragged) {
        ToggleGroup(hit.profile);
      }
      InvalidateStrip();
      break;
    }
    case WM_RBUTTONUP:
      if (hit.part == TabStrip::Part::kTab ||
          hit.part == TabStrip::Part::kTabClose ||
          hit.part == TabStrip::Part::kTabAudio) {
        POINT screen = point;
        ClientToScreen(window_, &screen);
        ShowTabMenu(hit.tab, screen);
      } else if (hit.part == TabStrip::Part::kGroupLabel) {
        POINT screen = point;
        ClientToScreen(window_, &screen);
        ShowGroupMenu(hit.profile, screen);
      }
      break;
    case WM_MBUTTONUP:
      // Middle-click closes a tab (Chrome).
      if (hit.part == TabStrip::Part::kTab ||
          hit.part == TabStrip::Part::kTabClose ||
          hit.part == TabStrip::Part::kTabAudio) {
        CloseTab(hit.tab);
      }
      break;
    default:
      break;
  }
}

// static
LRESULT CALLBACK BrowserWindow::WindowProc(HWND window,
                                           UINT message,
                                           WPARAM wparam,
                                           LPARAM lparam) {
  auto* self = reinterpret_cast<BrowserWindow*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (!self) {
    return DefWindowProcW(window, message, wparam, lparam);
  }
  return self->HandleMessage(message, wparam, lparam);
}

// static
LRESULT CALLBACK BrowserWindow::AddressProc(HWND window,
                                            UINT message,
                                            WPARAM wparam,
                                            LPARAM lparam,
                                            UINT_PTR /*id*/,
                                            DWORD_PTR data) {
  auto* self = reinterpret_cast<BrowserWindow*>(data);
  switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
      const int key = static_cast<int>(wparam);
      if (self->HandleSuggestionKey(key, KeyDown(VK_SHIFT))) {
        return 0;
      }
      if (key == VK_RETURN) {
        self->NavigateToAddressBarText();
        return 0;
      }
      if (key == VK_ESCAPE) {
        self->ShowAddress();
        SendMessageW(window, EM_SETSEL, 0, -1);
        return 0;
      }
      if (self->HandleShortcut(key, KeyDown(VK_CONTROL), KeyDown(VK_MENU),
                               KeyDown(VK_SHIFT))) {
        return 0;
      }
      break;
    }
    case WM_CHAR:
      // Enter, Escape and Ctrl+Tab are handled above; without this the edit
      // beeps.
      if (wparam == L'\r' || wparam == 0x1B || wparam == L'\t') {
        return 0;
      }
      // Ctrl+C and Ctrl+X.
      if ((wparam == 0x03 || wparam == 0x18) &&
          self->CopyAddressSelection(wparam == 0x18)) {
        return 0;
      }
      break;
    case WM_COPY:
    case WM_CUT:
      if (self->CopyAddressSelection(message == WM_CUT)) {
        return 0;
      }
      break;
    case WM_KILLFOCUS:
      self->CloseSuggestions();
      self->typed_text_.clear();
      self->ShowAddress();
      break;
    case WM_NCDESTROY:
      RemoveWindowSubclass(window, &BrowserWindow::AddressProc, 0);
      break;
    default:
      break;
  }
  return DefSubclassProc(window, message, wparam, lparam);
}

LRESULT BrowserWindow::HandleMessage(UINT message,
                                     WPARAM wparam,
                                     LPARAM lparam) {
  switch (message) {
    case WM_NCCALCSIZE:
      return OnNcCalcSize(wparam, lparam);
    case WM_NCHITTEST:
      return OnNcHitTest(lparam);
    case WM_NCMOUSEMOVE:
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONUP:
      if (kind_ == Kind::kNormal &&
          (wparam == HTMINBUTTON || wparam == HTMAXBUTTON ||
           wparam == HTCLOSE)) {
        OnNcButton(message, wparam);
        return 0;  // The system must not draw its own buttons.
      }
      if (message == WM_NCMOUSEMOVE && hover_.part != TabStrip::Part::kNone) {
        hover_ = {};
        InvalidateStrip();
      }
      break;
    case WM_NCMOUSELEAVE:
    case WM_MOUSELEAVE:
      tracking_mouse_ = false;
      hover_ = {};
      if (message == WM_NCMOUSELEAVE) {
        pressed_ = {};
      }
      InvalidateStrip();
      return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_MBUTTONUP:
    case WM_RBUTTONUP:
      OnMouse(message, {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)});
      return 0;
    case WM_NOTIFY:
      if (const auto* header = reinterpret_cast<const NMHDR*>(lparam);
          tooltip_ && header->hwndFrom == tooltip_ &&
          header->code == TTN_GETDISPINFOW) {
        auto* info = reinterpret_cast<NMTTDISPINFOW*>(lparam);
        tooltip_text_.clear();
        if (hover_.part == TabStrip::Part::kTab) {
          if (const Tab* tab = FindTab(hover_.tab)) {
            tooltip_text_ = Utf8ToWide(tab->DisplayTitle());
            if (tab->paused()) {
              tooltip_text_ += L" \u2013 Paused";
            }
          }
        } else if (hover_.part == TabStrip::Part::kTabClose) {
          tooltip_text_ = L"Close tab";
        } else if (hover_.part == TabStrip::Part::kTabAudio) {
          const Tab* tab = FindTab(hover_.tab);
          tooltip_text_ = tab && tab->muted() ? L"Unmute tab" : L"Mute tab";
        } else {
          tooltip_text_ = strip_.ToolTip(hover_);
        }
        // An empty text shows no tip.
        info->lpszText = tooltip_text_.data();
        return 0;
      }
      break;
    case WM_CAPTURECHANGED:
      EndDragOut(false);
      drag_tab_.reset();
      drag_group_.reset();
      dragging_ = false;
      return 0;
    case WM_KEYDOWN:
      if (drag_out_ && wparam == VK_ESCAPE) {
        EndDragOut(false);
        return 0;
      }
      break;
    case WM_ERASEBKGND:
      return 1;  // Painted in WM_PAINT.
    case WM_PAINT:
      Paint();
      return 0;
    case WM_SIZE:
      CloseSuggestions();
      ClosePasswordList();
      Layout();
      owner_.OnSessionChanged();
      return 0;
    case WM_MOVE:
      CloseSuggestions();
      ClosePasswordList();
      adblock_popup_.Close();
      owner_.OnSessionChanged();
      return 0;
    case WM_ACTIVATE:
      active_ = LOWORD(wparam) != WA_INACTIVE;
      InvalidateStrip();
      if (!active_) {
        CloseSuggestions();
        ClosePasswordList();
        HWND focus = GetFocus();
        saved_focus_ = focus && IsChild(window_, focus) ? focus : nullptr;
      } else if (HWND focus = GetFocus(); focus && IsChild(window_, focus)) {
        // Activated again while the focus is still inside (the window was
        // already in front): leave it where it is. DefWindowProc would move
        // it to the window and from there to the page.
        return 0;
      }
      break;
    case WM_SETFOCUS:
      // Back to where the user was, as in Chrome. The page itself is
      // focused through its browser.
      if (Tab* tab = ActiveTab(); saved_focus_ && IsWindow(saved_focus_) &&
                                  IsWindowVisible(saved_focus_) &&
                                  IsWindowEnabled(saved_focus_) &&
                                  !(tab && tab->IsPageWindow(saved_focus_))) {
        SetFocus(saved_focus_);
        saved_focus_ = nullptr;
      } else if (tab) {
        tab->Focus();
      }
      return 0;
    case WM_TIMER:
      if (wparam == kFullscreenHintTimer) {
        KillTimer(window_, kFullscreenHintTimer);
        fullscreen_hint_.reset();
        return 0;
      }
      if (wparam == kSpinnerTimer) {
        ++spinner_step_;
        InvalidateStrip();
        return 0;
      }
      if (wparam == kZoomCheckTimer) {
        KillTimer(window_, kZoomCheckTimer);
        UpdateIndicators();
        return 0;
      }
      break;
    case WM_SETTINGCHANGE:
      // Light or dark app mode changed.
      if (lparam && std::wstring_view(reinterpret_cast<const wchar_t*>(
                        lparam)) == L"ImmersiveColorSet") {
        RefreshTheme();
      }
      break;
    case WM_DPICHANGED: {
      const auto* suggested = reinterpret_cast<const RECT*>(lparam);
      SetWindowPos(window_, nullptr, suggested->left, suggested->top,
                   suggested->right - suggested->left,
                   suggested->bottom - suggested->top,
                   SWP_NOZORDER | SWP_NOACTIVATE);
      UpdateFonts();
      for (const auto& [id, tab] : tabs_) {
        tab->UpdateFaviconSize();
      }
      Layout();
      return 0;
    }
    case WM_DRAWITEM:
      if (const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
          item->hwndItem == zoom_ || item->hwndItem == popups_ ||
          item->hwndItem == star_ || item->hwndItem == key_ ||
          item->hwndItem == site_) {
        DrawIndicator(*item);
      } else if (item->hwndItem == downloads_) {
        DrawDownloadsButton(*item);
      } else if (item->hwndItem == shield_) {
        DrawShieldButton(*item);
      } else if (item->hwndItem == devtools_) {
        DrawDevToolsToggle(*item);
      } else {
        DrawToolbarButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
      }
      return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {  // A read-only edit asks for "static" colours.
      HDC dc = reinterpret_cast<HDC>(wparam);
      SetTextColor(dc, theme_.text);
      SetBkColor(dc, theme_.field);
      return reinterpret_cast<LRESULT>(field_brush_);
    }
    case WM_COMMAND:
      if (reinterpret_cast<HWND>(lparam) == address_ &&
          HIWORD(wparam) == EN_CHANGE) {
        OnAddressEdited();
        return 0;
      }
      if (Tab* tab = ActiveTab()) {
        switch (LOWORD(wparam)) {
          case kBackId:
            tab->GoBack();
            return 0;
          case kForwardId:
            tab->GoForward();
            return 0;
          case kReloadId:
            tab->Reload();
            return 0;
          case kZoomId:
            tab->Zoom(CEF_ZOOM_COMMAND_RESET);
            return 0;
          case kPopupsId:
            ShowBlockedPopups();
            return 0;
          case kMenuId:
            ShowAppMenu();
            return 0;
          case kDownloadsId:
            ShowDownloadsPopup();
            return 0;
          case kStarId:
            BookmarkPage();
            return 0;
          case kKeyId:
            tab->PasswordKeyIconClicked();
            return 0;
          case kSiteId:
            ShowSiteInfo();
            return 0;
          case kShieldId:
            ShowAdblockPopup();
            return 0;
          case kDevToolsId:
            tab->SetDevToolsOn(!tab->devtools_on());
            return 0;
          default:
            break;
        }
      }
      break;
    case WM_GETMINMAXINFO: {
      auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
      info->ptMinTrackSize.x = Scale(400);
      info->ptMinTrackSize.y = Scale(300);
      return 0;
    }
    case WM_CLOSE: {
      // Each page decides first (unload handlers, "leave site?"); the
      // window closes with its last tab (OnTabClosed).
      if (tabs_.empty()) {
        DestroyWindow(window_);
        return 0;
      }
      if (!closing_) {
        if (!owner_.OnWindowClosing(*this)) {
          return 0;  // The user kept downloads running.
        }
        closed_snapshot_.clear();
        closed_snapshot_ids_.clear();
        for (std::size_t i = 0; i < model_.count() && is_normal(); ++i) {
          const Tab* tab = FindTab(model_.id_at(i));
          if (tab && !tab->closing() &&
              !discarded_profiles_.contains(tab->profile())) {
            closed_snapshot_.push_back(ClosedTabFor(*tab, i));
            closed_snapshot_ids_.push_back(tab->id());
          }
        }
      }
      if (bitwarden_dialog_) {
        bitwarden_dialog_->Cancel();  // Before the tab asking for it goes.
      }
      if (sign_in_dialog_) {
        sign_in_dialog_->Cancel();
      }
      closing_ = true;
      std::vector<TabId> ids;
      for (const auto& [id, tab] : tabs_) {
        ids.push_back(id);
      }
      for (TabId id : ids) {
        CloseTab(id);
      }
      return 0;
    }
    case WM_DESTROY: {
      KillTimer(window_, kSpinnerTimer);
      HWND window = window_;
      window_ = nullptr;
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      if (!closed_snapshot_.empty()) {
        owner_.OnWindowClosedToReopen(window_id_, std::move(closed_snapshot_));
        closed_snapshot_.clear();
      }
      owner_.OnWindowDestroyed(this);
      return 0;
    }
    default:
      break;
  }
  return DefWindowProcW(window_, message, wparam, lparam);
}

}  // namespace brouk::win
