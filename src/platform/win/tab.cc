#include "platform/win/tab.h"

#include <shellapi.h>
#include <shlwapi.h>

#include <algorithm>
#include <cwctype>
#include <memory>
#include <utility>

#include "brouk/app_info.h"
#include "cef/color_scheme.h"
#include "cef/devtools_call.h"
#include "cef/function_task.h"
#include "core/adblock_policy.h"
#include "core/external_protocol.h"
#include "core/permissions.h"
#include "include/cef_task.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_helpers.h"
#include "platform/win/controls.h"
#include "platform/win/desktop_sources.h"
#include "platform/win/image_clipboard.h"
#include "platform/win/qr_reader.h"
#include "platform/win/theme.h"
#include "platform/win/user_verification.h"
#include "platform/win/wide_string.h"

namespace brouk::win {

namespace {

constexpr wchar_t kContainerClass[] = L"BroukTabContainer";

// Glyphs of the "Segoe MDL2 Assets" icon font.
constexpr wchar_t kWarningGlyph[] = L"\uE7BA";
constexpr wchar_t kShieldGlyph[] = L"\uEA18";  // Shield.

// The permission prompt's icon for each permission (Segoe MDL2 Assets).
const wchar_t* PermissionGlyph(PermissionKind kind) {
  switch (kind) {
    case PermissionKind::kCamera:
    case PermissionKind::kCameraPanTiltZoom:
      return L"\uE714";
    case PermissionKind::kMicrophone:
      return L"\uE720";
    case PermissionKind::kScreenShare:
      return L"\uE7F4";
    case PermissionKind::kLocation:
      return L"\uE81D";
    case PermissionKind::kNotifications:
      return L"\uEA8F";
    case PermissionKind::kClipboard:
      return L"\uE77F";
    case PermissionKind::kAutomaticDownloads:
      return L"\uE896";
    default:
      return L"\uE785";
  }
}

// The name of the app Windows opens `scheme` links with ("Mail"), or empty
// if none is registered.
std::wstring ExternalAppName(const std::string& scheme) {
  if (scheme.empty()) {
    return {};
  }
  wchar_t name[MAX_PATH] = {};
  DWORD size = MAX_PATH;
  if (FAILED(AssocQueryStringW(ASSOCF_IS_PROTOCOL, ASSOCSTR_FRIENDLYAPPNAME,
                               Utf8ToWide(scheme).c_str(), L"open", name,
                               &size))) {
    return {};
  }
  return name;
}

bool RegisterContainerClass(WNDPROC procedure) {
  static const bool registered = [procedure] {
    WNDCLASSEXW container_class = {};
    container_class.cbSize = sizeof(container_class);
    container_class.lpfnWndProc = procedure;
    container_class.hInstance = GetModuleHandleW(nullptr);
    container_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    container_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    container_class.lpszClassName = kContainerClass;
    return RegisterClassExW(&container_class) != 0;
  }();
  return registered;
}

}  // namespace

Tab::Tab(TabHost& host, TabId id, HWND parent, ProfileId profile)
    : host_(&host), id_(id), profile_(std::move(profile)) {
  client_ = new TabClient(this);
  // Downloads (014) go to the app's list; passwords (008) are the profile's.
  client_->SetDownloads(host_->TabDownloads(), profile_);
  client_->SetPasswords(host_->TabPasswords(), profile_);
  client_->SetProxyLogins(host_->TabProxyLogins(), profile_);
  client_->SetAutofill(host_->TabAutofill());
  client_->SetAdblock(host_->TabAdblock(), profile_);
  if (RegisterContainerClass(&Tab::ContainerProc)) {
    container_ = CreateWindowExW(0, kContainerClass, L"",
                                 WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                                 nullptr, GetModuleHandleW(nullptr), nullptr);
  }
  if (container_) {
    SetWindowLongPtrW(container_, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(this));
  }
}

Tab::~Tab() {
  // Normally detached when the browser closed; a browser that never came
  // must not call back into a deleted tab.
  if (client_) {
    client_->DetachDelegate();
  }
  if (internal_client_) {
    internal_client_->DetachDelegate();
  }
  // The panels' windows go before the container they are in.
  for (auto* panel :
       {&js_dialog_, &unresponsive_, &external_protocol_, &screen_picker_,
        &sad_tab_, &proxy_error_, &permission_prompt_, &move_question_,
        &restore_pages_, &paused_bar_, &blocked_page_, &picked_rule_}) {
    panel->reset();
  }
  find_bar_.reset();
  if (container_) {
    SetWindowLongPtrW(container_, GWLP_USERDATA, 0);
    DestroyWindow(container_);
  }
}

// static
LRESULT CALLBACK Tab::ContainerProc(HWND window,
                                    UINT message,
                                    WPARAM wparam,
                                    LPARAM lparam) {
  if (message == WM_SIZE) {
    if (auto* tab =
            reinterpret_cast<Tab*>(GetWindowLongPtrW(window, GWLP_USERDATA))) {
      tab->OnContainerSize();
    }
    return 0;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

void Tab::CreateBrowser(const std::string& url,
                        CefRefPtr<CefRequestContext> context) {
  CEF_REQUIRE_UI_THREAD();
  PopupHost host = PopupHostForBrowser();
  CefWindowInfo info;
  info.SetAsChild(host.parent_view, host.bounds);
  info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  CefBrowserSettings settings;
  url_ = url;
  CefBrowserHost::CreateBrowser(info, client_, url, settings, nullptr, context);
}

void Tab::CreateInternalPage(
    const std::string& url,
    std::unique_ptr<CefMessageRouterBrowserSide::Handler> handler,
    CefRefPtr<CefRequestContext> context) {
  CEF_REQUIRE_UI_THREAD();
  // The web client is not used for this tab.
  client_->DetachDelegate();
  client_ = nullptr;
  internal_client_ = new InternalPageClient(this, std::move(handler));
  RECT bounds = {};
  GetClientRect(container_, &bounds);
  CefWindowInfo info;
  info.SetAsChild(container_, CefRect(0, 0, bounds.right, bounds.bottom));
  info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  CefBrowserSettings settings;
  url_ = url;
  CefBrowserHost::CreateBrowser(info, internal_client_, url, settings, nullptr,
                                context);
}

void Tab::DeferBrowser(const std::string& url,
                       const std::string& title,
                       CefRefPtr<CefRequestContext> context) {
  url_ = url;
  title_ = title;
  deferred_context_ = context;
}

void Tab::CreateDeferredBrowser() {
  CEF_REQUIRE_UI_THREAD();
  if (!deferred_context_) {
    return;
  }
  CefRefPtr<CefRequestContext> context = std::move(deferred_context_);
  CreateBrowser(url_, context);
}

void Tab::ShowRestorePagesPanel(std::function<void()> restore) {
  TabPanel::Content content;
  content.placement = TabPanel::Placement::kTopLeft;
  content.width = 340;
  content.title = L"Restore pages?";
  content.message =
      Utf8ToWide(std::string(kAppName) + " didn't shut down correctly.");
  content.buttons = {L"Restore"};
  content.close_button = true;
  content.escape_answer = TabPanel::kClosed;
  std::weak_ptr<int> alive = alive_;
  restore_pages_ =
      MakePanel(std::move(content), [this, alive, restore = std::move(restore)](
                                        const TabPanel::Answer& answer) {
        if (!alive.expired() && restore_pages_ && restore_pages_->answered()) {
          ClosePanel(restore_pages_);
        }
        if (answer.button == 0) {
          restore();
        }
      });
  UpdatePanels(false);
}

std::string Tab::DisplayTitle() const {
  if (url_.empty() || url_ == "about:blank") {
    return "New Tab";
  }
  return title_.empty() ? url_ : title_;
}

PopupHost Tab::PopupHostForBrowser() {
  RECT bounds = {};
  GetClientRect(container_, &bounds);
  PopupHost host;
  host.parent_view = container_;
  host.bounds = CefRect(0, 0, bounds.right, bounds.bottom);
  host.client = client_;
  return host;
}

HWND Tab::BrowserWindowHandle() const {
  return browser_ ? browser_->GetHost()->GetWindowHandle() : nullptr;
}

bool Tab::IsPageWindow(HWND window) const {
  HWND browser = BrowserWindowHandle();
  return browser && (window == browser || IsChild(browser, window));
}

void Tab::OnContainerSize() {
  // The browser's window fills its tab's container; the panels keep their
  // place over it.
  RECT bounds = {};
  GetClientRect(container_, &bounds);
  if (HWND browser = BrowserWindowHandle()) {
    SetWindowPos(browser, nullptr, 0, 0, bounds.right, bounds.bottom,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  }
  for (TabPanel* panel :
       {js_dialog_.get(), unresponsive_.get(), external_protocol_.get(),
        screen_picker_.get(), sad_tab_.get(), proxy_error_.get(),
        permission_prompt_.get(), blocked_page_.get(), picked_rule_.get()}) {
    if (panel) {
      panel->Place();
    }
  }
  if (find_bar_) {
    find_bar_->Place();
  }
}

bool Tab::ForwardShortcut(int key, bool control, bool alt, bool shift) {
  CefKeyEvent event;
  event.type = KEYEVENT_RAWKEYDOWN;
  event.windows_key_code = key;
  event.modifiers = (control ? EVENTFLAG_CONTROL_DOWN : 0) |
                    (alt ? EVENTFLAG_ALT_DOWN : 0) |
                    (shift ? EVENTFLAG_SHIFT_DOWN : 0);
  return host_->OnTabKey(event);
}

std::unique_ptr<TabPanel> Tab::MakePanel(TabPanel::Content content,
                                         TabPanel::Done done) {
  // Browser shortcuts work while a panel has the focus, as in the page.
  auto shortcuts = [this](int key, bool control, bool alt, bool shift) {
    return ForwardShortcut(key, control, alt, shift);
  };
  return std::make_unique<TabPanel>(container_, CurrentTheme(),
                                    std::move(content), std::move(done),
                                    shortcuts);
}

TabPanel* Tab::ModalPanel() const {
  for (TabPanel* panel :
       {unresponsive_.get(), js_dialog_.get(), external_protocol_.get(),
        screen_picker_.get(), move_question_.get()}) {
    if (panel && !panel->answered()) {
      return panel;
    }
  }
  return nullptr;
}

bool Tab::FocusInTab() const {
  HWND focus = GetFocus();
  return !focus || focus == container_ || IsChild(container_, focus);
}

void Tab::UpdatePanels(bool refocus) {
  // A disabled window and its children get no mouse or keyboard input.
  if (HWND browser = BrowserWindowHandle()) {
    EnableWindow(browser, ModalPanel() == nullptr);
  }
  // A hidden tab's dialog waits for the user to switch to it, as in Chrome.
  if (refocus && IsWindowVisible(container_)) {
    Focus();
  }
}

void Tab::ClosePanel(std::unique_ptr<TabPanel>& panel) {
  if (!panel) {
    return;
  }
  const bool refocus = FocusInTab();
  panel.reset();
  UpdatePanels(refocus);
}

void Tab::SetBounds(const RECT& bounds) {
  bounds_ = bounds;
  LayoutWithDock();
}

// Page and dock side by side (or the page alone), with the dock's size
// kept between 120 DIPs and the page's.
void Tab::LayoutWithDock() {
  RECT page = bounds_;
  const bool docked = dock_ && dock_position_ != "window";
  if (docked) {
    const int dpi = static_cast<int>(GetDpiForWindow(container_));
    const int min = MulDiv(120, dpi, 96);
    const bool bottom = dock_position_ == "bottom";
    const int total =
        bottom ? bounds_.bottom - bounds_.top : bounds_.right - bounds_.left;
    const int size = std::clamp(MulDiv(dock_size_, dpi, 96), min,
                                std::max(min, total - min));
    RECT dock = bounds_;
    if (bottom) {
      dock.top = std::max(bounds_.top, bounds_.bottom - size);
      page.bottom = dock.top;
    } else if (dock_position_ == "right") {
      dock.left = std::max(bounds_.left, bounds_.right - size);
      page.right = dock.left;
    } else {
      dock.right = std::min(bounds_.right, bounds_.left + size);
      page.left = dock.right;
    }
    SetWindowPos(dock_->hwnd(), HWND_TOP, dock.left, dock.top,
                 dock.right - dock.left, dock.bottom - dock.top,
                 SWP_NOACTIVATE);
  }
  SetWindowPos(container_, nullptr, page.left, page.top, page.right - page.left,
               page.bottom - page.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Tab::MoveToWindow(TabHost& host, HWND parent) {
  host_ = &host;
  SetVisible(false);
  SetParent(container_, parent);
  // A docked dock goes along; one in its own window stays there.
  PlaceDock();
  UpdateFaviconSize();
  if (browser_) {
    browser_->GetHost()->NotifyMoveOrResizeStarted();
  }
}

void Tab::SetVisible(bool visible) {
  // Chromium notices a hidden window and stops rendering the tab (CEF's
  // WasHidden is only for windowless browsers).
  ShowWindow(container_, visible ? SW_SHOWNA : SW_HIDE);
  if (dock_ && dock_position_ != "window") {
    ShowWindow(dock_->hwnd(), visible ? SW_SHOWNA : SW_HIDE);
  }
}

void Tab::UpdateFaviconSize() {
  favicon_ = Favicon::FromPng(favicon_png_, host_->FaviconSize());
}

void Tab::Navigate(const std::string& url) {
  SetPaused(false);  // A paused page (020) runs again once it is left.
  blocked_page_.reset();
  if (has_deferred_browser()) {
    url_ = url;
    CreateDeferredBrowser();
    return;
  }
  if (!browser_) {
    pending_url_ = url;
    return;
  }
  browser_->GetMainFrame()->LoadURL(url);
}

void Tab::GoBack() {
  SetPaused(false);
  if (browser_) {
    browser_->GoBack();
  }
}

void Tab::GoForward() {
  SetPaused(false);
  if (browser_) {
    browser_->GoForward();
  }
}

void Tab::ReloadIfLoadFailed() {
  if (browser_ && client_ && client_->main_load_failed() &&
      !browser_->IsLoading()) {
    browser_->Reload();
  }
}

void Tab::Reload() {
  SetPaused(false);
  if (browser_) {
    browser_->Reload();
  }
}

void Tab::ReloadIgnoringCache() {
  SetPaused(false);
  if (browser_) {
    browser_->ReloadIgnoreCache();
  }
}

void Tab::Stop() {
  if (browser_) {
    browser_->StopLoad();
  }
}

void Tab::Focus() {
  if (TabPanel* panel = ModalPanel()) {
    panel->Focus();
  } else if (sad_tab_ && !sad_tab_->answered()) {
    sad_tab_->Focus();
  } else if (proxy_error_ && !proxy_error_->answered()) {
    proxy_error_->Focus();
  } else if (browser_) {
    browser_->GetHost()->SetFocus(true);
  }
}

void Tab::ShowFindBar() {
  if (!find_bar_) {
    find_bar_ = std::make_unique<FindBar>(container_, CurrentTheme(), *this);
  }
  find_bar_->Focus();
}

void Tab::FindNext(bool forward) {
  if (!find_bar_ || find_bar_->text().empty()) {
    ShowFindBar();
    return;
  }
  if (browser_) {
    finding_from_bar_ = find_bar_->HasFocus();
    browser_->GetHost()->Find(WideToUtf8(find_bar_->text()), forward,
                              /*matchCase=*/false, /*findNext=*/true);
  }
}

void Tab::OnFindTextChanged() {
  const std::string text = find_bar_ ? WideToUtf8(find_bar_->text()) : "";
  if (!browser_) {
    return;
  }
  if (text.empty()) {
    browser_->GetHost()->StopFinding(/*clearSelection=*/true);
    find_bar_->SetResult(0, 0);
    return;
  }
  finding_from_bar_ = find_bar_->HasFocus();
  // As Chrome's find bar: a new text starts a new search (Chromium sees
  // the text changed) and makes the first match the current one ("1/6");
  // without it all matches are only highlighted ("0/6").
  browser_->GetHost()->Find(text, /*forward=*/true, /*matchCase=*/false,
                            /*findNext=*/true);
}

void Tab::OnFindNext(bool forward) {
  FindNext(forward);
}

void Tab::OnFindClose() {
  // Not from inside the bar's own window procedure, which calls this.
  std::weak_ptr<int> alive = alive_;
  CefPostTask(TID_UI, new FunctionTask([this, alive] {
                if (alive.expired() || !find_bar_) {
                  return;
                }
                const bool refocus = FocusInTab();
                find_bar_.reset();
                if (browser_) {
                  browser_->GetHost()->StopFinding(/*clearSelection=*/true);
                }
                if (refocus && IsWindowVisible(container_)) {
                  Focus();
                }
              }));
}

bool Tab::OnFindShortcut(int key, bool control, bool alt, bool shift) {
  return ForwardShortcut(key, control, alt, shift);
}

void Tab::Zoom(cef_zoom_command_t command) {
  if (browser_ && browser_->GetHost()->CanZoom(command)) {
    browser_->GetHost()->Zoom(command);
    host_->OnTabChanged(*this);
  }
}

double Tab::ZoomLevel() const {
  return browser_ ? browser_->GetHost()->GetZoomLevel() : 0.0;
}

void Tab::Print() {
  if (browser_) {
    browser_->GetHost()->Print();
  }
}

void Tab::ExitFullscreen() {
  if (browser_ && browser_->GetHost()->IsFullscreen()) {
    browser_->GetHost()->ExitFullscreen(/*will_cause_resize=*/true);
  }
}

void Tab::SetMuted(bool muted) {
  muted_ = muted;
  if (browser_) {
    browser_->GetHost()->SetAudioMuted(muted);
  }
  host_->OnTabChanged(*this);
}

void Tab::Close() {
  closing_ = true;
  if (dock_) {
    dock_->Close();  // The tab goes once the dock has closed too.
  }
  if (browser_) {
    browser_->GetHost()->CloseBrowser(false);
  }
  if (has_deferred_browser()) {
    // A restored tab never shown has no page to ask: it just goes.
    deferred_context_ = nullptr;
    std::weak_ptr<int> alive = alive_;
    CefPostTask(TID_UI, new FunctionTask([this, alive] {
                  if (!alive.expired()) {
                    host_->OnTabClosed(*this);
                  }
                }));
  }
  // Without a browser yet, OnBrowserCreated closes it as soon as it exists.
}

void Tab::OnBrowserCreated(CefRefPtr<CefBrowser> browser) {
  browser_ = browser;
  // A popup's browser is created by CEF in the bounds it was given then.
  RECT bounds = {};
  GetClientRect(container_, &bounds);
  SetWindowPos(BrowserWindowHandle(), nullptr, 0, 0, bounds.right,
               bounds.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
  if (closing_) {
    browser_->GetHost()->CloseBrowser(false);
    return;
  }
  if (!PageColorScheme().empty()) {
    EmulateColorScheme(browser_, PageColorScheme());
  }
  if (!pending_url_.empty()) {
    browser_->GetMainFrame()->LoadURL(pending_url_);
    pending_url_.clear();
  }
  host_->OnTabBrowserCreated(*this);
  if (devtools_when_created_) {
    devtools_when_created_ = false;
    OpenDock(inspect_when_created_);
  }
}

void Tab::OnTitleChanged(const std::string& title) {
  title_ = title;
  if (dock_frame_) {
    dock_frame_->SetTitle(L"Developer Tools \u2013 " +
                          Utf8ToWide(title_.empty() ? url_ : title_));
  }
  if (HistoryService* history = host_->TabHistory();
      history && !internal() && !url_.empty()) {
    history->SetTitle(profile_, url_, title_);
  }
  host_->OnTabChanged(*this);
}

void Tab::OnAddressChanged(const std::string& url) {
  // Like Chrome, the list of blocked popups belongs to the page shown.
  auto without_fragment = [](const std::string& address) {
    return address.substr(0, address.find('#'));
  };
  if (without_fragment(url) != without_fragment(url_)) {
    blocked_popups_.clear();
  }
  url_ = url;
  host_->OnTabChanged(*this);
}

// For history (013): how the visit started.
void Tab::OnPageVisited(const std::string& url,
                        const std::string& title,
                        cef_transition_type_t transition) {
  blocked_page_.reset();  // Another page is shown.
  VisitTransition kind = VisitTransition::kOther;
  const int source = transition & TT_SOURCE_MASK;
  if (next_visit_typed_) {
    kind = VisitTransition::kTyped;
  } else if (next_visit_bookmark_) {
    kind = VisitTransition::kBookmark;
  } else if (source == TT_RELOAD) {
    kind = VisitTransition::kReload;
  } else if (source == TT_AUTO_BOOKMARK) {
    kind = VisitTransition::kBookmark;
  } else if (source == TT_LINK || source == TT_FORM_SUBMIT) {
    kind = VisitTransition::kLink;
  }
  next_visit_typed_ = false;
  next_visit_bookmark_ = false;
  HistoryService* history = host_->TabHistory();
  if (!history || internal()) {
    return;
  }
  // A page that forwarded here by itself (meta refresh, script) is not
  // kept: only the end of a redirect chain is. The chain keeps how it
  // started (typed, link...).
  if ((transition & TT_CLIENT_REDIRECT_FLAG) && !last_visit_url_.empty() &&
      last_visit_url_ != url) {
    history->RemoveRedirectSource(profile_, last_visit_url_);
    kind = last_visit_kind_;
  }
  last_visit_url_ = url;
  last_visit_kind_ = kind;
  history->RecordVisit(profile_, url, title, kind);
  host_->OnTabHistoryChanged(*this);
}

void Tab::OnLoadingStateChanged(bool is_loading,
                                bool can_go_back,
                                bool can_go_forward) {
  if (is_loading && sad_tab_) {
    // A new load (Reload) replaces the crash page.
    sad_tab_.reset();
  }
  if (!is_loading && proxy_error_ && !(client_ && client_->proxy_failed())) {
    // A page loaded, or failed for another reason.
    proxy_error_.reset();
  }
  if (is_loading && !loading_ && js_dialog_ && !js_dialog_->answered() &&
      js_dialog_while_idle_) {
    // A navigation (the address bar, back) cancels the page's dialog, as
    // in Chrome; the page waits in it and would hold the navigation up. A
    // "leave site?" dialog comes while loading and stays.
    js_dialog_->Cancel();
  }
  loading_ = is_loading;
  can_go_back_ = can_go_back;
  can_go_forward_ = can_go_forward;
  // A new tab page starts at 100 %: Chromium keeps one zoom for every
  // about:blank page, so zooming one new tab zoomed all later ones.
  if (!is_loading && browser_ && (url_.empty() || url_ == "about:blank") &&
      browser_->GetHost()->GetZoomLevel() != 0.0) {
    browser_->GetHost()->SetZoomLevel(0.0);
  }
  host_->OnTabChanged(*this);
}

void Tab::OnFaviconChanged(const std::string& icon_url,
                           const std::vector<std::uint8_t>& png) {
  if (HistoryService* history = host_->TabHistory();
      history && !internal() && !url_.empty()) {
    history->SetFavicon(profile_, url_, icon_url, png);
    host_->OnTabFaviconStored(*this);
  }
  favicon_png_ = png;
  UpdateFaviconSize();
  host_->OnTabChanged(*this);
}

std::optional<PopupHost> Tab::OnBeforePopup(const PopupRequest& request) {
  return host_->OnTabPopup(*this, request);
}

void Tab::OnPopupBlocked(const std::string& target_url) {
  constexpr size_t kMaxBlockedPopups = 20;
  if (blocked_popups_.size() < kMaxBlockedPopups) {
    blocked_popups_.push_back(target_url);
  }
  host_->OnTabChanged(*this);
}

void Tab::ClearBlockedPopups() {
  blocked_popups_.clear();
  host_->OnTabChanged(*this);
}

void Tab::OnPopupAborted(int popup_id) {
  host_->OnTabPopupAborted(*this, popup_id);
}

void Tab::OnCloseReady() {
  // The browser lives in a child window of ours (TabClient::DoClose returns
  // true): destroying that window completes the close, then OnBrowserClosed.
  if (HWND window = BrowserWindowHandle()) {
    DestroyWindow(window);
  }
}

int Tab::renderer_pid() const {
  if (client_) {
    return client_->renderer_pid();
  }
  return internal_client_ ? internal_client_->renderer_pid() : 0;
}

std::int64_t Tab::received_bytes() const {
  return client_ ? client_->received_bytes() : 0;
}

void Tab::SetPaused(bool paused) {
  CEF_REQUIRE_UI_THREAD();
  if (paused == paused_ ||
      (paused && (!browser_ || internal() || sad_tab_ || unloading_))) {
    return;
  }
  paused_ = paused;
  if (paused) {
    // A paused tab stays paused when shown (unlike Chrome), with a bar
    // that says so (020).
    TabPanel::Content content;
    content.placement = TabPanel::Placement::kTopCenter;
    content.width = 380;
    content.title = L"This page is paused";
    content.message =
        L"The task manager paused it: its scripts, timers and "
        L"media are stopped.";
    content.buttons = {L"Resume"};
    std::weak_ptr<int> alive = alive_;
    paused_bar_ =
        MakePanel(std::move(content), [this, alive](const TabPanel::Answer&) {
          if (!alive.expired()) {
            // From a task: this runs inside the panel.
            CefPostTask(TID_UI, new FunctionTask([this, alive] {
                          if (!alive.expired()) {
                            SetPaused(false);
                          }
                        }));
          }
        });
  } else {
    paused_bar_.reset();
  }
  if (browser_) {
    // Not Page.setWebLifecycleState "frozen" as on macOS: on Windows it
    // leaves the page marked hidden after "active", and a hidden page takes
    // no keys (also after a reload). Instead the page's media stop and its
    // scripts are switched off (timers and events run no code), and back.
    constexpr char kPauseMedia[] =
        "for (const m of document.querySelectorAll('audio, video')) "
        "{ if (!m.paused) { m.__broukPaused = true; m.pause(); } }";
    constexpr char kResumeMedia[] =
        "for (const m of document.querySelectorAll('audio, video')) "
        "{ if (m.__broukPaused) { delete m.__broukPaused; m.play(); } }";
    auto evaluate = [this](const char* code) {
      CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
      params->SetString("expression", code);
      CallDevToolsMethod(browser_, "Runtime.evaluate", params,
                         [](bool, const std::string&) {});
    };
    CefRefPtr<CefDictionaryValue> scripts = CefDictionaryValue::Create();
    scripts->SetBool("value", paused);
    if (paused) {
      evaluate(kPauseMedia);
    }
    CallDevToolsMethod(browser_, "Emulation.setScriptExecutionDisabled",
                       scripts, [](bool, const std::string&) {});
    if (!paused) {
      evaluate(kResumeMedia);
    }
  }
  host_->OnTabChanged(*this);
}

void Tab::Unload() {
  CEF_REQUIRE_UI_THREAD();
  if (!browser_ || internal() || closing_ || unloading_) {
    return;
  }
  SetPaused(false);
  SetDevToolsOn(false);
  unloading_ = true;
  unload_context_ = browser_->GetHost()->GetRequestContext();
  // As Chrome discards a tab: no "leave site?" question.
  browser_->GetHost()->CloseBrowser(true);
}

void Tab::OnBrowserClosed() {
  if (unloading_ && !closing_) {
    // Unloaded (020): the tab stays, like a restored tab that loads when
    // shown; a new client for the browser it gets then.
    unloading_ = false;
    if (client_) {
      client_->DetachDelegate();
    }
    browser_ = nullptr;
    client_ = new TabClient(this);
    client_->SetDownloads(host_->TabDownloads(), profile_);
    client_->SetPasswords(host_->TabPasswords(), profile_);
    client_->SetProxyLogins(host_->TabProxyLogins(), profile_);
    client_->SetAutofill(host_->TabAutofill());
    client_->SetAdblock(host_->TabAdblock(), profile_);
    deferred_context_ = std::move(unload_context_);
    loading_ = false;
    audible_ = false;
    camera_ = false;
    microphone_ = false;
    sad_tab_.reset();
    proxy_error_.reset();
    host_->OnTabChanged(*this);
    return;
  }
  if (client_) {
    client_->DetachDelegate();
    client_ = nullptr;
  }
  if (internal_client_) {
    internal_client_->DetachDelegate();
    internal_client_ = nullptr;
  }
  browser_ = nullptr;
  closing_ = true;
  browser_closed_ = true;
  if (dock_ && !dock_->closed()) {
    return;  // DockClosed finishes, once the dock's browsers are gone.
  }
  // May delete this tab later; nothing here touches it afterwards.
  host_->OnTabClosed(*this);
}

void Tab::ShowJsDialog(const JsDialogRequest& request, JsDialogDone done) {
  using Kind = JsDialogRequest::Kind;
  TabPanel::Content content;
  if (request.kind == Kind::kBeforeUnload) {
    // Like Chrome, the page's own text is not shown (it could mislead).
    content.title = request.is_reload ? L"Reload site?" : L"Leave site?";
    content.message = L"Changes you made may not be saved.";
    content.buttons = {request.is_reload ? L"Reload" : L"Leave", L"Cancel"};
  } else {
    content.title = request.origin.empty()
                        ? std::wstring(L"This page says")
                        : Utf8ToWide(request.origin) + L" says";
    content.message = Utf8ToWide(request.message);
    content.buttons = {L"OK"};
    if (request.kind != Kind::kAlert) {
      content.buttons.emplace_back(L"Cancel");
    }
  }
  if (request.kind == Kind::kPrompt) {
    content.input = Utf8ToWide(request.default_prompt_text);
    content.input_name = L"Your answer";
  }
  if (request.offer_suppression) {
    content.checkbox = L"Prevent this page from creating additional dialogs";
  }
  // Escape cancels; an alert has only OK.
  content.escape_answer = request.kind == Kind::kAlert ? 0 : 1;
  std::weak_ptr<int> alive = alive_;
  js_dialog_while_idle_ = !loading_;
  js_dialog_ = MakePanel(
      std::move(content),
      [this, alive, done = std::move(done)](const TabPanel::Answer& answer) {
        if (!alive.expired() && js_dialog_ && js_dialog_->answered()) {
          ClosePanel(js_dialog_);
        }
        done(answer.button == 0, WideToUtf8(answer.input), answer.checked);
      });
  UpdatePanels(true);
}

void Tab::OnLeaveSiteCancelled() {
  if (!closing_) {
    return;  // Only a navigation was cancelled.
  }
  closing_ = false;
  host_->OnTabCloseCancelled(*this);
}

void Tab::DismissJsDialog() {
  ClosePanel(js_dialog_);
}

void Tab::OnRendererGone(RendererGoneReason reason,
                         const std::string& error_code) {
  ClosePanel(js_dialog_);
  ClosePanel(unresponsive_);
  TabPanel::Content content;
  content.placement = TabPanel::Placement::kFill;
  content.width = 480;
  content.icon = kWarningGlyph;
  content.title = L"Aw, Snap!";
  content.message =
      reason == RendererGoneReason::kOutOfMemory
          ? L"The page ran out of memory while displaying this webpage."
          : L"Something went wrong while displaying this webpage.";
  content.detail = Utf8ToWide(error_code);
  content.buttons = {L"Reload"};
  std::weak_ptr<int> alive = alive_;
  const bool refocus = FocusInTab();
  sad_tab_ = MakePanel(std::move(content),
                       [this, alive](const TabPanel::Answer& /*answer*/) {
                         if (!alive.expired()) {
                           Reload();
                         }
                       });
  if (refocus && IsWindowVisible(container_)) {
    sad_tab_->Focus();
  }
  loading_ = false;
  host_->OnTabChanged(*this);
}

// Brouk's page for a page that could not load because the profile's proxy
// or SSH tunnel cannot be reached (017), over Chromium's: which proxy, Try
// Again, and for a tunnel Connect and Show Log.
void Tab::OnProxyConnectionFailed(const std::string& url) {
  const bool refocus = FocusInTab();
  proxy_error_.reset();
  std::optional<ProxyErrorPage> page = host_->TabProxyErrorPage(*this, url);
  if (!page) {
    return;
  }
  proxy_error_url_ = url;
  TabPanel::Content content;
  content.placement = TabPanel::Placement::kFill;
  content.width = 480;
  content.icon = kWarningGlyph;
  content.title = Utf8ToWide(page->title);
  content.message = Utf8ToWide(page->message);
  content.buttons = {L"Try Again"};
  if (page->tunnel) {
    content.buttons.emplace_back(L"Connect");
    content.buttons.emplace_back(L"Show Log");
  }
  std::weak_ptr<int> alive = alive_;
  proxy_error_ = MakePanel(
      std::move(content), [this, alive](const TabPanel::Answer& answer) {
        if (alive.expired()) {
          return;
        }
        if (answer.button == 0) {
          Reload();
          return;
        }
        // The panel hid itself: it comes back, as the page still failed.
        RefreshProxyError(/*force=*/true);
        if (answer.button == 1 || answer.button == 2) {
          host_->TabTunnelAction(*this, answer.button == 1);
        }
      });
  if (refocus && IsWindowVisible(container_)) {
    proxy_error_->Focus();
  }
}

void Tab::RefreshProxyError(bool force) {
  if (proxy_error_ || force) {
    OnProxyConnectionFailed(std::string(proxy_error_url_));
  }
}

// Chrome's "Page unresponsive" question, over the tab.
void Tab::OnRendererUnresponsive(UnresponsiveDone done) {
  const std::wstring name = Utf8ToWide(title_.empty() ? url_ : title_);
  TabPanel::Content content;
  content.title = L"Page unresponsive";
  content.message = L"\u201C" + name +
                    L"\u201D is not responding. You can wait for it to "
                    L"become responsive or exit the page.";
  content.buttons = {L"Wait", L"Exit page"};
  content.escape_answer = 0;
  std::weak_ptr<int> alive = alive_;
  unresponsive_ = MakePanel(
      std::move(content),
      [this, alive, done = std::move(done)](const TabPanel::Answer& answer) {
        if (!alive.expired() && unresponsive_ && unresponsive_->answered()) {
          ClosePanel(unresponsive_);
        }
        done(/*exit_page=*/answer.button == 1);
      });
  UpdatePanels(true);
}

void Tab::OnRendererResponsive() {
  ClosePanel(unresponsive_);
}

void Tab::ShowPermissionPrompt(const PermissionRequest& request,
                               PermissionDone done) {
  permission_requests_.push_back({request, std::move(done)});
  if (!permission_prompt_) {
    ShowNextPermissionPrompt();
  }
}

// The prompt at the top left of the page, under the address bar, as in
// Chrome (012). It does not block the page.
void Tab::ShowNextPermissionPrompt() {
  permission_prompt_.reset();
  if (permission_requests_.empty()) {
    return;
  }
  const PermissionRequest& request = permission_requests_.front().request;
  TabPanel::Content content;
  content.placement = TabPanel::Placement::kTopLeft;
  content.width = 340;
  content.title = Utf8ToWide(PermissionPromptTitle(request.origin));
  content.close_button = true;
  for (PermissionKind kind : request.kinds) {
    content.lines.push_back(
        {PermissionGlyph(kind), Utf8ToWide(PermissionDescription(kind))});
  }
  std::vector<PermissionChoice> choices;
  for (const PermissionButton& button : PermissionButtons(request.kinds)) {
    content.buttons.push_back(Utf8ToWide(button.title));
    choices.push_back(button.choice);
  }
  content.first_is_default = false;
  content.stacked_buttons = true;
  content.escape_answer = TabPanel::kClosed;
  std::weak_ptr<int> alive = alive_;
  const std::uint64_t id = request.id;
  permission_prompt_ = MakePanel(
      std::move(content),
      [this, alive, id, choices](const TabPanel::Answer& answer) {
        if (alive.expired() || permission_requests_.empty() ||
            permission_requests_.front().request.id != id) {
          return;  // The tab closed, or the request went away meanwhile.
        }
        PermissionDone done = std::move(permission_requests_.front().done);
        permission_requests_.pop_front();
        const bool refocus = FocusInTab();
        ShowNextPermissionPrompt();
        UpdatePanels(refocus);
        const auto index = static_cast<size_t>(answer.button);
        done(answer.button >= 0 && index < choices.size()
                 ? choices[index]
                 : PermissionChoice::kDismiss);
      });
}

void Tab::DismissPermissionPrompt(std::uint64_t id) {
  if (!permission_requests_.empty() &&
      permission_requests_.front().request.id == id) {
    const bool refocus = FocusInTab();
    permission_requests_.pop_front();
    ShowNextPermissionPrompt();
    UpdatePanels(refocus);
    return;
  }
  std::erase_if(permission_requests_, [id](const PendingPermission& pending) {
    return pending.request.id == id;
  });
}

// Chrome's "Open <app>?" question. Links to schemes no app handles do
// nothing, as in Chrome.
void Tab::AskOpenExternalProtocol(const ExternalProtocolRequest& request,
                                  ExternalProtocolDone done) {
  const std::wstring app = ExternalAppName(request.scheme);
  if (app.empty()) {
    done(false, false);
    return;
  }
  const std::wstring origin = Utf8ToWide(request.origin);
  TabPanel::Content content;
  content.title = L"Open " + app + L"?";
  content.message =
      origin.empty() ? std::wstring(L"A link wants to open this application.")
                     : origin + L" wants to open this application.";
  if (request.can_remember) {
    content.checkbox = L"Always allow " + origin + L" to open " +
                       Utf8ToWide(request.scheme) +
                       L": links in the associated app";
  }
  content.buttons = {L"Open " + app, L"Cancel"};
  content.escape_answer = 1;
  std::weak_ptr<int> alive = alive_;
  external_protocol_ = MakePanel(
      std::move(content),
      [this, alive, done = std::move(done)](const TabPanel::Answer& answer) {
        if (!alive.expired() && external_protocol_ &&
            external_protocol_->answered()) {
          ClosePanel(external_protocol_);
        }
        const bool open = answer.button == 0;
        done(open, open && answer.checked);
      });
  UpdatePanels(true);
}

void Tab::ApplyColorScheme() {
  EmulateColorScheme(browser_, PageColorScheme());
}

void Tab::SendRendererConfig(bool json_viewer) {
  if (browser_ && client_) {
    TabClient::SendRendererConfig(browser_, json_viewer);
  }
}

void Tab::AskMoveToProfile(const std::wstring& profile_name,
                           std::function<void(bool move)> done) {
  if (move_question_ || closing_) {
    return;  // Already asked; the first answer counts.
  }
  TabPanel::Content content;
  content.title = L"Move this tab to \u201C" + profile_name + L"\u201D?";
  content.message = L"The page reloads in the " + profile_name +
                    L" profile. You may need to sign in again there, and "
                    L"anything typed into the page is lost.";
  content.buttons = {L"Move", L"Cancel"};
  content.escape_answer = 1;
  std::weak_ptr<int> alive = alive_;
  move_question_ = MakePanel(
      std::move(content),
      [this, alive, done = std::move(done)](const TabPanel::Answer& answer) {
        if (!alive.expired() && move_question_ && move_question_->answered()) {
          ClosePanel(move_question_);
        }
        done(answer.button == 0);
      });
  UpdatePanels(true);
}

// Opens the link with the app Windows has for it. The URL comes from a
// page: it is escaped for the shell, and only schemes with a registered
// app are handed over (never a drive letter or a file).
void Tab::OpenExternalUrl(const std::string& url) {
  const std::optional<std::string> shell_url = ExternalUrlForShell(url);
  if (!shell_url || ExternalAppName(SchemeOf(url)).empty()) {
    return;
  }
  // A URL for its registered app, not a program or a command line (as
  // NSWorkspace openURL on macOS).
  ShellExecuteW(  // nosemgrep: cpp-process-spawn
      nullptr, L"open", Utf8ToWide(*shell_url).c_str(), nullptr, nullptr,
      SW_SHOWNORMAL);
}

void Tab::OnFullscreenModeChanged(bool fullscreen) {
  host_->OnTabFullscreenChanged(*this, fullscreen);
}

void Tab::OnAudibleChanged(bool audible) {
  audible_ = audible;
  host_->OnTabChanged(*this);
}

void Tab::OnMediaAccessChanged(bool video, bool audio) {
  camera_ = video;
  microphone_ = audio;
  host_->OnTabChanged(*this);
}

// Windows has no system picker that names Chromium's sources, so Brouk
// lists the screens and windows itself (Chrome's picker, without the
// thumbnails).
void Tab::ChooseDesktopSource(DesktopSourceDone done) {
  // Only the tab the user is looking at may open the picker.
  if ((screen_picker_ && !screen_picker_->answered()) ||
      !IsWindowVisible(container_)) {
    done(std::nullopt);
    return;
  }
  constexpr size_t kMaxWindows = 12;
  const std::vector<DesktopSourceOption> options =
      ListDesktopSources(kMaxWindows);
  TabPanel::Content content;
  content.title = L"Choose what to share";
  content.message =
      L"The site will be able to see the contents of your "
      L"screen or of the window you choose.";
  std::vector<DesktopSource> sources;
  for (const DesktopSourceOption& option : options) {
    content.buttons.push_back(option.title);
    sources.push_back(option.source);
  }
  content.buttons.emplace_back(L"Cancel");
  content.first_is_default = false;
  content.stacked_buttons = true;
  content.escape_answer = static_cast<int>(sources.size());
  std::weak_ptr<int> alive = alive_;
  screen_picker_ = MakePanel(
      std::move(content), [this, alive, sources, done = std::move(done)](
                              const TabPanel::Answer& answer) {
        if (!alive.expired() && screen_picker_ && screen_picker_->answered()) {
          ClosePanel(screen_picker_);
        }
        const auto index = static_cast<size_t>(answer.button);
        done(answer.button >= 0 && index < sources.size()
                 ? std::optional<DesktopSource>(sources[index])
                 : std::nullopt);
      });
  UpdatePanels(true);
}

void Tab::OnFindResult(int count, int active, bool final_update) {
  if (!find_bar_) {
    return;
  }
  find_bar_->SetResult(active, count);
  if (finding_from_bar_ && IsPageWindow(GetFocus())) {
    find_bar_->Refocus();
  }
  if (final_update) {
    finding_from_bar_ = false;
  }
}

void Tab::OpenUrl(const std::string& url, OpenDisposition disposition) {
  host_->OpenUrlFromTab(*this, url, disposition);
}

bool Tab::RouteFirstNavigation(const std::string& url) {
  return host_->RouteTabFirstNavigation(*this, url);
}

void Tab::CopyImageToClipboard(const std::vector<std::uint8_t>& png) {
  SetClipboardImage(container_, png);
}

TabClientDelegate::SearchEngine Tab::CurrentSearchEngine() {
  return host_->TabSearchEngine();
}

// "Inspect" in a web page's context menu (006): the dock, at the element.
void Tab::InspectElement(int x, int y) {
  InspectElementAt({x, y});
}

// "Inspect" in one of Brouk's pages shown in a tab: DevTools in a window of
// its own, as on macOS (our own tools need a web page and its profile).
void Tab::OnInspectElement(int x, int y) {
  if (browser_) {
    host_->InspectPage(browser_, Utf8ToWide(title_.empty() ? url_ : title_),
                       POINT{x, y});
  }
}

void Tab::SetDevToolsOn(bool on) {
  CEF_REQUIRE_UI_THREAD();
  if (on == devtools_on_ || (on && closing_)) {
    return;
  }
  if (on && internal()) {
    // Brouk's pages: Chromium's DevTools only, in a window of its own.
    if (browser_) {
      host_->InspectPage(browser_, Utf8ToWide(title_.empty() ? url_ : title_),
                         std::nullopt);
    }
    return;
  }
  devtools_on_ = on;
  if (on) {
    OpenDock(std::nullopt);
  } else {
    devtools_when_created_ = false;
    if (dock_) {
      dock_->Close();  // DockClosed finishes.
    }
  }
  host_->OnTabDevToolsChanged(*this);
}

void Tab::InspectElementAt(POINT point) {
  if (dock_) {
    dock_->InspectAt(point);
    return;
  }
  if (internal() || closing_) {
    return;
  }
  devtools_on_ = true;
  OpenDock(point);
  host_->OnTabDevToolsChanged(*this);
}

void Tab::ShowUtility(const std::string& utility, const std::string& text) {
  ShowDevToolsUtility(utility, text);
}

void Tab::ShowDevToolsUtility(const std::string& utility,
                              std::optional<std::string> text) {
  if (internal()) {
    return;
  }
  SetDevToolsOn(true);
  if (dock_) {
    dock_->ShowUtility(utility, std::move(text));
  }
}

void Tab::ShowDevToolsConsole() {
  SetDevToolsOn(true);
  if (dock_) {
    dock_->ShowPanel("console");
  }
}

void Tab::StartDevToolsElementPicker() {
  SetDevToolsOn(true);
  if (dock_) {
    dock_->EnterInspectElementMode();
  }
}

void Tab::OpenDock(std::optional<POINT> inspect) {
  if (dock_) {
    return;
  }
  if (!browser_) {
    devtools_when_created_ = true;
    inspect_when_created_ = inspect;
    return;
  }
  dock_position_ = host_->TabDockPosition();
  dock_size_ = host_->TabDockSize();
  rules_affected_page_ = false;
  dock_ = std::make_unique<DevToolsDock>(
      GetParent(container_), browser_, inspect, host_->TabDevToolsContext(),
      host_->TabDevToolsPreferences(), /*own_tools=*/true, *this);
  dock_->SetPosition(dock_position_);
  dock_->SetSecretHeaderNames(host_->TabSecretHeaderNames());
  dock_->SetSecurityCheck(host_->TabSecurityCheck(profile_));
  dock_->ApplyRequestRules(host_->TabRequestRules(profile_).set);
  PlaceDock();
}

void Tab::SetDockPlace(const std::string& position, int size) {
  const bool moved = position != dock_position_;
  dock_position_ = position;
  dock_size_ = size;
  if (!dock_) {
    return;
  }
  dock_->SetPosition(position);
  if (moved) {
    PlaceDock();
  } else {
    LayoutWithDock();
  }
}

// Puts the dock next to the page or into its own window.
void Tab::PlaceDock() {
  if (!dock_) {
    return;
  }
  if (dock_position_ == "window") {
    if (!dock_frame_) {
      std::weak_ptr<int> alive = alive_;
      dock_frame_ = std::make_unique<DevToolsFrame>(
          GetAncestor(container_, GA_ROOT), [this, alive] {
            if (!alive.expired()) {
              SetDevToolsOn(false);
            }
          });
    }
    dock_frame_->SetTitle(L"Developer Tools \u2013 " +
                          Utf8ToWide(title_.empty() ? url_ : title_));
    dock_frame_->Show(dock_->hwnd());
  } else {
    dock_->SetParentWindow(GetParent(container_));
    dock_frame_.reset();
    ShowWindow(dock_->hwnd(),
               IsWindowVisible(container_) ? SW_SHOWNA : SW_HIDE);
  }
  LayoutWithDock();
}

void Tab::RequestRulesChanged(const RequestRuleSet& rules) {
  if (dock_) {
    dock_->ApplyRequestRules(rules);
  }
}

void Tab::DockClosed(DevToolsDock& dock) {
  if (&dock != dock_.get()) {
    return;
  }
  // Deleted from a task: this runs inside the dock.
  std::shared_ptr<DevToolsDock> closed(dock_.release());
  std::shared_ptr<DevToolsFrame> frame(dock_frame_.release());
  ShowWindow(closed->hwnd(), SW_HIDE);
  CefPostTask(TID_UI, new FunctionTask([closed, frame] {}));
  LayoutWithDock();
  if (devtools_on_) {
    devtools_on_ = false;
    host_->OnTabDevToolsChanged(*this);
  }
  if (browser_closed_) {
    // The tab's browser closed first: the tab goes now (later, posted).
    std::weak_ptr<int> alive = alive_;
    CefPostTask(TID_UI, new FunctionTask([this, alive] {
                  if (!alive.expired()) {
                    host_->OnTabClosed(*this);
                  }
                }));
  }
}

void Tab::DockWantsPosition(const std::string& position) {
  host_->SetTabDockPosition(position);
}

void Tab::DockResized(int size, bool done) {
  const int dpi = static_cast<int>(GetDpiForWindow(container_));
  dock_size_ = MulDiv(size, 96, dpi);
  LayoutWithDock();
  if (done) {
    host_->SetTabDockSize(dock_size_);
  }
}

bool Tab::DockKey(const CefKeyEvent& event) {
  return host_->OnTabKey(event);
}

void Tab::DockOpenUrl(const std::string& url) {
  // A link in DevTools opens next to the tab, in its profile.
  host_->OpenUrlFromTab(*this, url, OpenDisposition::kNewForegroundTab);
}

ToolsHost::Rules Tab::DockRequestRules() {
  return host_->TabRequestRules(profile_);
}

std::optional<Error> Tab::DockSetRequestRules(RequestRuleSet rules) {
  return host_->SetTabRequestRules(profile_, std::move(rules));
}

void Tab::DockRulesAffectedPage() {
  if (!rules_affected_page_) {
    rules_affected_page_ = true;
    host_->OnTabDevToolsChanged(*this);
  }
}

void Tab::DockInspectTools(CefRefPtr<CefBrowser> tools, int x, int y) {
  host_->InspectPage(tools, L"Brouk tools", POINT{x, y});
}

void Tab::DockBrowserCount(int delta) {
  host_->TabBrowserCount(delta);
}

bool Tab::AskWhereToSaveDownloads() {
  return host_->TabAskWhereToSaveDownloads();
}

DownloadTarget Tab::ReserveDownloadPath(const std::string& suggested) {
  return host_->TabReserveDownloadPath(suggested, profile_);
}

void Tab::ReleaseDownloadPath(const std::string& path) {
  host_->TabReleaseDownloadPath(path);
}

void Tab::OnAdblockRequest(const AdblockRequestInfo& info) {
  constexpr std::size_t kMaxRequests = 5000;
  if (info.main_frame) {
    // A new page: its count starts over.
    adblock_requests_.clear();
    adblock_blocked_ = 0;
  }
  if (adblock_requests_.size() < kMaxRequests) {
    adblock_requests_.push_back(info);
  }
  if (info.blocked) {
    ++adblock_blocked_;
  }
  host_->OnTabAdblockChanged(*this);
}

// The ad blocker blocked the page itself (007): which list did, with
// "Go back" and "Allow this site", over the tab as on macOS.
void Tab::OnPageBlocked(const AdblockRequestInfo& info) {
  TabPanel::Content content;
  content.placement = TabPanel::Placement::kFill;
  content.width = 480;
  content.icon = kShieldGlyph;
  content.title = Utf8ToWide(std::string(kAppName) + " blocked this page");
  content.message = Utf8ToWide(info.host) + L" is blocked by the list \u201C" +
                    Utf8ToWide(host_->TabAdblockListName(info.list_id)) +
                    L"\u201D.";
  content.detail = L"Rule: " + Utf8ToWide(info.rule);
  content.buttons = {L"Go back", L"Allow this site"};
  std::weak_ptr<int> alive = alive_;
  const std::string url = info.url;
  const bool refocus = FocusInTab();
  blocked_page_ = MakePanel(std::move(content),
                            [this, alive, url](const TabPanel::Answer& answer) {
                              if (alive.expired()) {
                                return;
                              }
                              blocked_page_.reset();
                              if (answer.button == 1) {
                                // Off for the site in the tab's profile, then
                                // the page loads.
                                host_->AllowAdblockSiteFromTab(*this, url);
                              } else if (can_go_back_ && browser_) {
                                browser_->GoBack();
                              }
                            });
  if (refocus && IsWindowVisible(container_)) {
    blocked_page_->Focus();
  }
}

void Tab::StartElementPicker() {
  if (client_ && browser_) {
    client_->StartElementPicker(browser_);
  }
}

// The picked element's rule, shown for a last check (and editing) before
// it goes to My filters (007), as on macOS.
void Tab::OnElementPicked(const std::string& url, const std::string& selector) {
  const std::string host = HostOfUrl(url);
  if (host.empty()) {
    return;
  }
  TabPanel::Content content;
  content.title = L"Block this element?";
  content.message =
      L"This rule goes to My filters (Settings \u2192 Ad blocking). You can "
      L"change it first.";
  content.input = Utf8ToWide(host + "##" + selector);
  content.input_name = L"Rule";
  content.buttons = {L"Block", L"Cancel"};
  content.escape_answer = 1;
  std::weak_ptr<int> alive = alive_;
  picked_rule_ = MakePanel(std::move(content),
                           [this, alive](const TabPanel::Answer& answer) {
                             if (alive.expired()) {
                               return;
                             }
                             picked_rule_.reset();
                             std::wstring rule = answer.input;
                             while (!rule.empty() && iswspace(rule.back())) {
                               rule.pop_back();
                             }
                             while (!rule.empty() && iswspace(rule.front())) {
                               rule.erase(rule.begin());
                             }
                             if (answer.button != 0 || rule.empty() ||
                                 rule.find(L'\n') != std::wstring::npos) {
                               return;
                             }
                             host_->AddTabAdblockRule(*this, WideToUtf8(rule));
                           });
  picked_rule_->Focus();
}

bool Tab::OnUnhandledKeyEvent(const CefKeyEvent& event,
                              CefEventHandle /*os_event*/) {
  // Escape the page did not use closes the find bar, as in Chrome.
  if (event.type == KEYEVENT_RAWKEYDOWN &&
      event.windows_key_code == VK_ESCAPE &&
      (event.modifiers & (EVENTFLAG_CONTROL_DOWN | EVENTFLAG_ALT_DOWN |
                          EVENTFLAG_SHIFT_DOWN)) == 0 &&
      find_bar_) {
    OnFindClose();
    return true;
  }
  return host_->OnTabKey(event);
}

bool Tab::KeepsFocusOnNavigation() {
  return host_->TabKeepsFocusOnNavigation(*this);
}

void Tab::ShowPasswordMenu(const PasswordMenu& menu, PasswordMenuDone done) {
  HWND browser = BrowserWindowHandle();
  if (menu.at_key_icon) {
    host_->ShowTabPasswordList(*this, menu.items, std::nullopt,
                               std::move(done));
    return;
  }
  if (!browser || !IsWindowVisible(container_)) {
    done(-1);
    return;
  }
  // The page gives the field's box in DIPs from the top left of its view.
  const double scale = GetDpiForWindow(browser) / 96.0;
  POINT origin = {0, 0};
  ClientToScreen(browser, &origin);
  const RECT field = {
      origin.x + static_cast<LONG>(menu.x * scale),
      origin.y + static_cast<LONG>(menu.y * scale),
      origin.x + static_cast<LONG>((menu.x + menu.width) * scale),
      origin.y + static_cast<LONG>((menu.y + menu.height) * scale)};
  host_->ShowTabPasswordList(*this, menu.items, field, std::move(done));
}

void Tab::HidePasswordMenu() {
  host_->HideTabPasswordList(*this);
}

void Tab::ShowPasswordPrompt(const PasswordPrompt& prompt,
                             PasswordPromptDone done) {
  host_->ShowTabPasswordPrompt(*this, prompt, std::move(done));
}

void Tab::OnPasswordIconChanged(PasswordIcon icon) {
  if (icon != password_icon_) {
    password_icon_ = icon;
    host_->OnTabPasswordIconChanged(*this);
  }
}

void Tab::PasswordKeyIconClicked() {
  if (client_) {
    client_->OnPasswordKeyIconClicked();
  }
}

void Tab::ShowWaitingPasswordPrompt() {
  if (client_) {
    client_->ShowWaitingPasswordPrompt();
  }
}

void Tab::OpenPasswordsPage() {
  host_->OpenTabPasswordsPage(*this);
}

void Tab::CopyTextToClipboard(const std::string& text, bool secret) {
  // 2FA codes and passwords (008): kept out of the clipboard history.
  SetClipboardText(container_, Utf8ToWide(text), secret);
}

bool Tab::HandlePasswordMenuKey(int windows_key_code) {
  return host_->TabPasswordListKey(*this, windows_key_code);
}

void Tab::DecodeQrCodes(std::vector<std::uint8_t> png, QrDone done) {
  // Off the UI thread: reading a large page takes a moment.
  auto image = std::make_shared<std::vector<std::uint8_t>>(std::move(png));
  CefPostTask(TID_FILE_USER_BLOCKING, new FunctionTask([image, done] {
                std::vector<std::string> texts = ReadQrCodes(*image);
                CefPostTask(TID_UI,
                            new FunctionTask([texts, done] { done(texts); }));
              }));
}

void Tab::ShowPasswordMessage(const std::string& title,
                              const std::string& text) {
  // From a task: the message box runs its own message loop, which must not
  // run inside the page's message.
  HWND owner = GetAncestor(container_, GA_ROOT);
  const std::wstring caption = Utf8ToWide(title);
  const std::wstring message = Utf8ToWide(text);
  CefPostTask(TID_UI, new FunctionTask([owner, caption, message] {
                MessageBoxW(IsWindow(owner) ? owner : nullptr, message.c_str(),
                            caption.c_str(), MB_OK | MB_ICONINFORMATION);
              }));
}

void Tab::AskBitwardenPassword(const BitwardenPasswordRequest& request,
                               BitwardenPasswordSubmit submit,
                               std::function<void()> cancelled) {
  host_->AskTabBitwardenPassword(*this, request, std::move(submit),
                                 std::move(cancelled));
}

void Tab::ConfirmWithTouchId(const std::string& reason, TouchIdDone done) {
  // Windows Hello in place of Touch ID, without the Windows password: the
  // fallback is Bitwarden's master password (008).
  VerifyWithHello(
      GetAncestor(container_, GA_ROOT),
      Utf8ToWide(std::string(kAppName) + " is trying to " + reason + "."),
      [done](HelloResult result) {
        done(result == HelloResult::kPassed      ? TouchIdResult::kPassed
             : result == HelloResult::kCancelled ? TouchIdResult::kCancelled
                                                 : TouchIdResult::kUnavailable);
      });
}

void Tab::ShowHttpAuthDialog(const HttpAuthDialog& dialog, HttpAuthDone done) {
  host_->ShowTabSignInDialog(*this, dialog, std::move(done));
}

void Tab::ShowAutofillPrompt(const AutofillPrompt& prompt,
                             AutofillPromptDone done) {
  host_->ShowTabAutofillPrompt(*this, prompt, std::move(done));
}

void Tab::OpenAutofillSettings() {
  host_->OpenTabAutofillSettings(*this);
}

}  // namespace brouk::win
