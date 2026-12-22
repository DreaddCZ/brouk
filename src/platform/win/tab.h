#ifndef BROUK_PLATFORM_WIN_TAB_H_
#define BROUK_PLATFORM_WIN_TAB_H_

#include <windows.h>

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cef/devtools_preferences.h"
#include "cef/devtools_tools_handler.h"
#include "cef/history_service.h"
#include "cef/internal_page_client.h"
#include "cef/proxy_login_service.h"
#include "cef/tab_client.h"
#include "core/proxy_settings.h"
#include "core/tab_strip_model.h"
#include "include/cef_browser.h"
#include "include/cef_request_context.h"
#include "platform/win/devtools_dock.h"
#include "platform/win/devtools_frame.h"
#include "platform/win/favicon.h"
#include "platform/win/find_bar.h"
#include "platform/win/tab_panel.h"

namespace brouk::win {

class Tab;

// What a tab tells the window it is in. UI thread.
class TabHost {
 public:
  // Title, address, icon, loading or navigation state changed.
  virtual void OnTabChanged(Tab& tab) = 0;
  // The browser is gone (after Close() or a page that closed itself). The
  // host deletes the tab, later (not from inside this call).
  virtual void OnTabClosed(Tab& tab) = 0;
  // After Close() the user stayed on the page ("Leave site?"): the tab stays
  // and may be closed again.
  virtual void OnTabCloseCancelled(Tab& tab) = 0;
  // The page opens a popup or a link in a new tab: where to put it, or
  // nullopt to block it (TabClientDelegate::OnBeforePopup).
  virtual std::optional<PopupHost> OnTabPopup(Tab& opener,
                                              const PopupRequest& request) = 0;
  virtual void OnTabPopupAborted(Tab& opener, int popup_id) = 0;
  // A context menu or shortcut opens `url` in a new tab or window.
  virtual void OpenUrlFromTab(Tab& opener,
                              const std::string& url,
                              OpenDisposition disposition) = 0;
  // The page entered or left HTML full screen (video, presentation).
  virtual void OnTabFullscreenChanged(Tab& tab, bool fullscreen) = 0;
  // A key the page did not handle (shortcuts). True if handled.
  virtual bool OnTabKey(const CefKeyEvent& event) = 0;
  virtual TabClientDelegate::SearchEngine TabSearchEngine() = 0;
  // The tab icon's size in pixels at the window's current DPI.
  virtual int FaviconSize() = 0;
  // History (013): where visits are recorded (null before it exists), and
  // that the tab's profile's history changed (the Recently visited menu).
  virtual HistoryService* TabHistory() = 0;
  virtual void OnTabHistoryChanged(Tab& tab) = 0;
  // The tab's page icon went into its profile's history (bookmark icons).
  virtual void OnTabFaviconStored(Tab& tab) = 0;
  // Whether the address bar keeps the keyboard when the tab's page loads
  // (the user is typing there, as on a new tab), instead of the page
  // taking it.
  virtual bool TabKeepsFocusOnNavigation(const Tab& tab) = 0;
  // The tab's browser exists now (CEF gives it the keyboard focus).
  virtual void OnTabBrowserCreated(Tab& tab) = 0;
  // Downloads (014): the app's list (null before it exists), whether every
  // download asks where to save, and a unique path in `profile`'s download
  // folder (released when the download ends).
  virtual DownloadService* TabDownloads() = 0;
  virtual bool TabAskWhereToSaveDownloads() = 0;
  virtual DownloadTarget TabReserveDownloadPath(const std::string& suggested,
                                                const ProfileId& profile) = 0;
  virtual void TabReleaseDownloadPath(const std::string& path) = 0;
  // Passwords (008): the app's manager (null before it exists).
  virtual PasswordManager* TabPasswords() = 0;
  // Saved proxy sign-ins (017; null before they exist).
  virtual std::shared_ptr<ProxyLoginService> TabProxyLogins() = 0;
  // Brouk's page for a page of `tab` that could not load because its
  // profile's proxy cannot be reached (017); nullopt keeps Chromium's.
  virtual std::optional<ProxyErrorPage> TabProxyErrorPage(
      Tab& tab,
      const std::string& url) = 0;
  // Connect (true) or Show log (false) on that page.
  virtual void TabTunnelAction(Tab& tab, bool connect) = 0;
  // The drop-down under a login field (`field`, screen pixels) or, without
  // one, under the key icon; one list per window. HideTabPasswordList
  // closes it if it is `tab`'s; TabPasswordListKey gives it a key typed in
  // the page and says whether the list used it.
  virtual void ShowTabPasswordList(Tab& tab,
                                   const std::vector<PasswordMenuItem>& items,
                                   const std::optional<RECT>& field,
                                   PasswordMenuDone done) = 0;
  virtual void HideTabPasswordList(Tab& tab) = 0;
  virtual bool TabPasswordListKey(Tab& tab, int key) = 0;
  // The save prompt under the key icon, and the key icon's look.
  virtual void ShowTabPasswordPrompt(Tab& tab,
                                     const PasswordPrompt& prompt,
                                     PasswordPromptDone done) = 0;
  virtual void OnTabPasswordIconChanged(Tab& tab) = 0;
  virtual void OpenTabPasswordsPage(Tab& tab) = 0;
  // Link routing (010): the first page of a new tab opened blank (a
  // popup), routed like a link; true when routing took it (the tab closes).
  virtual bool RouteTabFirstNavigation(Tab& tab, const std::string& url) = 0;
  // Ad blocking (007): the app's service (null before it exists); the
  // tab's blocked count or requests changed; a list's name; "Allow this
  // site" on the blocked page (then `url` loads again); a rule for My
  // filters from the element picker (the tab reloads after).
  virtual AdblockService* TabAdblock() = 0;
  virtual void OnTabAdblockChanged(Tab& tab) = 0;
  virtual std::string TabAdblockListName(const std::string& list_id) = 0;
  virtual void AllowAdblockSiteFromTab(Tab& tab, const std::string& url) = 0;
  virtual void AddTabAdblockRule(Tab& tab, const std::string& rule) = 0;
  // Developer tools (006): where DevTools runs (the internal pages'
  // context) and keeps its settings; the dock's place and size (in DIPs),
  // shared by all tabs and kept in the settings; the secret header names;
  // a profile's request rules; the tab's dev tools went on or off (the
  // toolbar's toggle); browsers opened (+1) or closed (-1), as Brouk quits
  // after all have closed; DevTools in a window of its own for one of
  // Brouk's pages (`at`: the element to select).
  virtual CefRefPtr<CefRequestContext> TabDevToolsContext() = 0;
  virtual DevToolsPreferences* TabDevToolsPreferences() = 0;
  virtual std::string TabDockPosition() = 0;
  virtual int TabDockSize() = 0;
  virtual void SetTabDockPosition(const std::string& position) = 0;
  virtual void SetTabDockSize(int size) = 0;
  virtual std::string TabSecretHeaderNames() = 0;
  virtual ToolsHost::SecurityCheckConfig TabSecurityCheck(
      const ProfileId& profile) = 0;
  virtual ToolsHost::Rules TabRequestRules(const ProfileId& profile) = 0;
  virtual std::optional<Error> SetTabRequestRules(const ProfileId& profile,
                                                  RequestRuleSet rules) = 0;
  virtual void OnTabDevToolsChanged(Tab& tab) = 0;
  virtual void TabBrowserCount(int delta) = 0;
  virtual void InspectPage(CefRefPtr<CefBrowser> page,
                           const std::wstring& title,
                           std::optional<POINT> at) = 0;
  // Form autofill (009): the app's manager (null before it exists), the
  // offer to save a submitted form, and Settings → Autofill.
  virtual AutofillManager* TabAutofill() = 0;
  virtual void ShowTabAutofillPrompt(Tab& tab,
                                     const AutofillPrompt& prompt,
                                     AutofillPromptDone done) = 0;
  virtual void OpenTabAutofillSettings(Tab& tab) = 0;
  // Bitwarden's master password dialog (008), modal to the window.
  virtual void AskTabBitwardenPassword(Tab& tab,
                                       const BitwardenPasswordRequest& request,
                                       BitwardenPasswordSubmit submit,
                                       std::function<void()> cancelled) = 0;
  // A site's sign-in dialog (HTTP authentication), modal to the window.
  virtual void ShowTabSignInDialog(Tab& tab,
                                   const HttpAuthDialog& dialog,
                                   HttpAuthDone done) = 0;

 protected:
  virtual ~TabHost() = default;
};

class Tab final : public TabClientDelegate,
                  public InternalPageDelegate,
                  public FindBar::Delegate,
                  public DevToolsDock::Delegate {
 public:
  // Creates the tab's (hidden) container window in `parent`, for a tab of
  // `profile` (005).
  Tab(TabHost& host, TabId id, HWND parent, ProfileId profile);
  ~Tab() override;
  Tab(const Tab&) = delete;
  Tab& operator=(const Tab&) = delete;

  // Starts the tab's browser with `url`.
  void CreateBrowser(const std::string& url,
                     CefRefPtr<CefRequestContext> context);
  // Starts the tab's browser with an internal page (brouk://..., such as
  // the licences, 023), answered by `handler`, in the internal pages'
  // request context.
  void CreateInternalPage(
      const std::string& url,
      std::unique_ptr<CefMessageRouterBrowserSide::Handler> handler,
      CefRefPtr<CefRequestContext> context);
  // Where CEF creates a popup's browser for this tab instead
  // (TabHost::OnTabPopup).
  PopupHost PopupHostForBrowser();
  // A restored tab (015): shows `title` and gets its browser when first
  // shown (CreateDeferredBrowser), to keep startup fast.
  void DeferBrowser(const std::string& url,
                    const std::string& title,
                    CefRefPtr<CefRequestContext> context);
  bool has_deferred_browser() const { return deferred_context_ != nullptr; }
  void CreateDeferredBrowser();
  // Chrome's "Restore pages?" after a crash (015); `restore` runs on
  // Restore.
  void ShowRestorePagesPanel(std::function<void()> restore);
  // The next visit was typed in the address bar (013: CEF has no "typed"
  // transition of its own).
  void MarkNextVisitTyped() { next_visit_typed_ = true; }
  // Task manager (020): Pause freezes the page (scripts, timers, media)
  // until Resume, with a bar over it; Unload closes its browser but keeps
  // the tab, which loads again when shown, like a restored tab.
  void SetPaused(bool paused);
  void Unload();
  bool paused() const { return paused_; }
  const std::vector<std::uint8_t>& favicon_png() const { return favicon_png_; }
  bool audible() const { return audible_; }
  bool uses_camera() const { return camera_; }
  bool uses_microphone() const { return microphone_; }
  bool crashed() const { return sad_tab_ != nullptr; }
  int renderer_pid() const;
  std::int64_t received_bytes() const;
  // The next visit opens a bookmark (011).
  void MarkNextVisitBookmark() { next_visit_bookmark_ = true; }
  void SetBounds(const RECT& bounds);
  void SetVisible(bool visible);
  // Moving the tab to another window (026): its page, panels and dev tools
  // go into `parent` (hidden until shown there), and `host` gets its
  // events. The page keeps running.
  void MoveToWindow(TabHost& host, HWND parent);
  // The icon again at a new size (the window's DPI changed).
  void UpdateFaviconSize();
  void Navigate(const std::string& url);
  void GoBack();
  void GoForward();
  void Reload();
  // Reloads the page if it failed to load and nothing is loading (the
  // profile's SSH tunnel just connected, 017).
  void ReloadIfLoadFailed();
  // Brouk's page for a proxy that cannot be reached (017), if shown, says
  // the tunnel's state again (it changed). `force`: shown again after a
  // button hid it.
  void RefreshProxyError(bool force = false);
  // Reload without the cache (Ctrl+Shift+R), and stop loading (003).
  void ReloadIgnoringCache();
  void Stop();
  // Focuses the page, or a dialog over it.
  void Focus();
  // Find in page (012): opens the find bar and focuses it (Ctrl+F); the
  // next or previous match (F3), or the bar if there is nothing to find.
  void ShowFindBar();
  void FindNext(bool forward);
  // Zoom in, out or back to 100 % (Ctrl+Plus, Ctrl+Minus, Ctrl+0), and the
  // current zoom level (0 is 100 %).
  void Zoom(cef_zoom_command_t command);
  double ZoomLevel() const;
  // The system's print dialog for the page (Ctrl+P).
  void Print();
  // Leaves the page's HTML full screen, if it is in it.
  void ExitFullscreen();
  // Mutes or unmutes the tab's sound ("Mute Tab").
  void SetMuted(bool muted);
  // Settings the page's renderer follows (the JSON viewer, 006).
  void SendRendererConfig(bool json_viewer);
  // The theme setting changed (004): the page's prefers-color-scheme
  // follows.
  void ApplyColorScheme();
  bool muted() const { return muted_; }
  // Moving the tab to another profile (005) reloads its page there and
  // loses what was typed into it: asks first, in a panel over the page.
  // `done(true)` when the user chose to move it; not called if the tab
  // closes first.
  void AskMoveToProfile(const std::wstring& profile_name,
                        std::function<void(bool move)> done);
  // Runs the page's unload handlers and closes the browser; OnTabClosed
  // follows. A page may cancel ("leave site?").
  void Close();
  bool has_browser() const { return browser_ != nullptr; }
  CefRefPtr<CefBrowser> browser() const { return browser_; }
  // Popups the popup blocker stopped on the page shown (Chrome's "Pop-ups
  // blocked" in the address bar), and forgetting them.
  const std::vector<std::string>& blocked_popups() const {
    return blocked_popups_;
  }
  void ClearBlockedPopups();
  // Whether `window` is the page's (the browser's window or one inside it).
  bool IsPageWindow(HWND window) const;
  bool closing() const { return closing_; }
  // Shows an internal page (CreateInternalPage), which cannot navigate to
  // web pages.
  bool internal() const { return internal_client_ != nullptr; }

  TabId id() const { return id_; }
  // Whether keyboard focus is in this tab (its page or a panel), or nowhere.
  bool FocusInTab() const;
  const ProfileId& profile() const { return profile_; }
  HWND container() const { return container_; }
  const std::string& title() const { return title_; }
  // What the tab strip and the window title show: "New Tab" for an empty
  // tab (Chrome), else the page's title, else its address.
  std::string DisplayTitle() const;
  const std::string& url() const { return url_; }
  const Favicon& favicon() const { return favicon_; }
  bool loading() const { return loading_; }
  bool can_go_back() const { return can_go_back_; }
  bool can_go_forward() const { return can_go_forward_; }

  // TabClientDelegate and InternalPageDelegate:
  void OnBrowserCreated(CefRefPtr<CefBrowser> browser) override;
  void OnCloseReady() override;
  void OnBrowserClosed() override;
  void OnTitleChanged(const std::string& title) override;
  bool OnUnhandledKeyEvent(const CefKeyEvent& event,
                           CefEventHandle os_event) override;

  // InternalPageDelegate:
  void OnInspectElement(int x, int y) override;

  // FindBar::Delegate:
  void OnFindTextChanged() override;
  void OnFindNext(bool forward) override;
  void OnFindClose() override;
  bool OnFindShortcut(int key, bool control, bool alt, bool shift) override;

  // TabClientDelegate:
  void OnAddressChanged(const std::string& url) override;
  void OnPageVisited(const std::string& url,
                     const std::string& title,
                     cef_transition_type_t transition) override;
  void OnLoadingStateChanged(bool is_loading,
                             bool can_go_back,
                             bool can_go_forward) override;
  void OnFaviconChanged(const std::string& icon_url,
                        const std::vector<std::uint8_t>& png) override;
  std::optional<PopupHost> OnBeforePopup(const PopupRequest& request) override;
  void OnPopupBlocked(const std::string& target_url) override;
  void OnPopupAborted(int popup_id) override;
  void ShowJsDialog(const JsDialogRequest& request, JsDialogDone done) override;
  void DismissJsDialog() override;
  void OnLeaveSiteCancelled() override;
  void OnProxyConnectionFailed(const std::string& url) override;
  void OnRendererGone(RendererGoneReason reason,
                      const std::string& error_code) override;
  void OnRendererUnresponsive(UnresponsiveDone done) override;
  void OnRendererResponsive() override;
  void ShowPermissionPrompt(const PermissionRequest& request,
                            PermissionDone done) override;
  void DismissPermissionPrompt(std::uint64_t id) override;
  void AskOpenExternalProtocol(const ExternalProtocolRequest& request,
                               ExternalProtocolDone done) override;
  void OpenExternalUrl(const std::string& url) override;
  void OnFullscreenModeChanged(bool fullscreen) override;
  void OnAudibleChanged(bool audible) override;
  void OnMediaAccessChanged(bool video, bool audio) override;
  void ChooseDesktopSource(DesktopSourceDone done) override;
  void OnFindResult(int count, int active, bool final_update) override;
  void OpenUrl(const std::string& url, OpenDisposition disposition) override;
  bool RouteFirstNavigation(const std::string& url) override;
  void CopyImageToClipboard(const std::vector<std::uint8_t>& png) override;
  SearchEngine CurrentSearchEngine() override;
  void InspectElement(int x, int y) override;
  void ShowUtility(const std::string& utility,
                   const std::string& text) override;
  bool AskWhereToSaveDownloads() override;
  DownloadTarget ReserveDownloadPath(const std::string& suggested) override;
  void ReleaseDownloadPath(const std::string& path) override;
  void OnAdblockRequest(const AdblockRequestInfo& info) override;
  void OnPageBlocked(const AdblockRequestInfo& info) override;
  void OnElementPicked(const std::string& url,
                       const std::string& selector) override;
  bool KeepsFocusOnNavigation() override;

  // Developer tools (006): on or off (the toggle, F12), "Inspect" at a
  // page point, the console, the element picker; the dock's place (from
  // the settings); the profile's request rules changed; whether a rule
  // changed one of the page's requests (the toggle shows it).
  bool devtools_on() const { return devtools_on_; }
  void SetDevToolsOn(bool on);
  void InspectElementAt(POINT point);
  void ShowDevToolsConsole();
  // The dev tools' Utilities at `utility` (027: menu and command palette),
  // turning the dev tools on. Brouk's own pages have no Utilities.
  void ShowDevToolsUtility(const std::string& utility,
                           std::optional<std::string> text);
  void StartDevToolsElementPicker();
  void SetDockPlace(const std::string& position, int size);
  void RequestRulesChanged(const RequestRuleSet& rules);
  bool rules_affected_page() const { return rules_affected_page_; }

  // Link routing (010): this new tab's first page is routed like a link.
  void RouteFirstNavigation() {
    if (client_) {
      client_->RouteFirstNavigation();
    }
  }
  // A new tab nothing was loaded in yet.
  bool unused() const {
    return !internal() && !can_go_back_ &&
           (url_.empty() || url_ == "about:blank");
  }

  // Ad blocking (007): what the blocker saw on the current page (the
  // shield's count and popup), and the element picker.
  const std::vector<AdblockRequestInfo>& adblock_requests() const {
    return adblock_requests_;
  }
  int adblock_blocked_count() const { return adblock_blocked_; }
  void StartElementPicker();

  // Passwords (008): the key icon's look, and a click on it.
  PasswordIcon password_icon() const { return password_icon_; }
  void PasswordKeyIconClicked();
  // The tab is back in front: a save prompt that waited shows (008).
  void ShowWaitingPasswordPrompt();

  // PasswordTabDelegate:
  void ShowPasswordMenu(const PasswordMenu& menu,
                        PasswordMenuDone done) override;
  void HidePasswordMenu() override;
  void ShowPasswordPrompt(const PasswordPrompt& prompt,
                          PasswordPromptDone done) override;
  void OnPasswordIconChanged(PasswordIcon icon) override;
  void OpenPasswordsPage() override;
  void CopyTextToClipboard(const std::string& text, bool secret) override;
  bool HandlePasswordMenuKey(int windows_key_code) override;
  void DecodeQrCodes(std::vector<std::uint8_t> png, QrDone done) override;
  void ShowPasswordMessage(const std::string& title,
                           const std::string& text) override;
  void AskBitwardenPassword(const BitwardenPasswordRequest& request,
                            BitwardenPasswordSubmit submit,
                            std::function<void()> cancelled) override;
  void ConfirmWithTouchId(const std::string& reason, TouchIdDone done) override;
  void ShowHttpAuthDialog(const HttpAuthDialog& dialog,
                          HttpAuthDone done) override;

  // DevToolsDock::Delegate:
  void DockClosed(DevToolsDock& dock) override;
  void DockWantsPosition(const std::string& position) override;
  void DockResized(int size, bool done) override;
  bool DockKey(const CefKeyEvent& event) override;
  void DockOpenUrl(const std::string& url) override;
  ToolsHost::Rules DockRequestRules() override;
  std::optional<Error> DockSetRequestRules(RequestRuleSet rules) override;
  void DockRulesAffectedPage() override;
  void DockInspectTools(CefRefPtr<CefBrowser> tools, int x, int y) override;
  void DockBrowserCount(int delta) override;

  // AutofillTabDelegate:
  void ShowAutofillPrompt(const AutofillPrompt& prompt,
                          AutofillPromptDone done) override;
  void OpenAutofillSettings() override;

 private:
  // A permission prompt waiting for its turn (one is shown at a time).
  struct PendingPermission {
    PermissionRequest request;
    PermissionDone done;
  };

  HWND BrowserWindowHandle() const;
  // Developer tools (006): opens the dock (or waits for the browser), puts
  // it next to the page or into its own window, and sizes page and dock.
  void OpenDock(std::optional<POINT> inspect);
  void PlaceDock();
  void LayoutWithDock();
  void OnContainerSize();
  // A browser shortcut typed in a panel or the find bar, as in the page.
  bool ForwardShortcut(int key, bool control, bool alt, bool shift);

  // Panels over the page (TabPanel). The dialogs are tab-modal: while one
  // is open the page gets no input.
  std::unique_ptr<TabPanel> MakePanel(TabPanel::Content content,
                                      TabPanel::Done done);
  TabPanel* ModalPanel() const;
  // After a panel came or went: blocks the page while a dialog is open, and
  // moves focus to the dialog or back to the page if `refocus`.
  void UpdatePanels(bool refocus);
  void ClosePanel(std::unique_ptr<TabPanel>& panel);
  void ShowNextPermissionPrompt();

  static LRESULT CALLBACK ContainerProc(HWND window,
                                        UINT message,
                                        WPARAM wparam,
                                        LPARAM lparam);

  TabHost* host_;  // Changes when the tab moves to another window (026).
  const TabId id_;
  const ProfileId profile_;
  HWND container_ = nullptr;
  CefRefPtr<TabClient> client_;
  // Instead of client_, for an internal page.
  CefRefPtr<InternalPageClient> internal_client_;
  CefRefPtr<CefBrowser> browser_;
  std::string title_;
  std::string url_;
  std::vector<std::uint8_t> favicon_png_;
  Favicon favicon_;
  bool loading_ = false;
  bool can_go_back_ = false;
  bool can_go_forward_ = false;
  // A navigation asked for before the browser exists.
  std::string pending_url_;
  // A restored tab's context until its browser is created.
  CefRefPtr<CefRequestContext> deferred_context_;
  std::unique_ptr<TabPanel> restore_pages_;
  // History (013): how the next visit started, and the last visit (a page
  // that forwards by itself is not kept, only the end of the chain).
  // Task manager (020).
  bool paused_ = false;
  std::unique_ptr<TabPanel> paused_bar_;
  bool unloading_ = false;
  CefRefPtr<CefRequestContext> unload_context_;
  bool audible_ = false;
  bool camera_ = false;
  bool microphone_ = false;
  bool next_visit_typed_ = false;
  bool next_visit_bookmark_ = false;
  std::string last_visit_url_;
  VisitTransition last_visit_kind_ = VisitTransition::kOther;
  std::unique_ptr<TabPanel> js_dialog_;
  // The dialog came while no page was loading: a new navigation cancels it.
  bool js_dialog_while_idle_ = false;
  std::unique_ptr<TabPanel> unresponsive_;
  std::unique_ptr<TabPanel> external_protocol_;
  std::unique_ptr<TabPanel> screen_picker_;
  std::unique_ptr<TabPanel> sad_tab_;
  // Brouk's page for a proxy that cannot be reached (017), and its URL.
  std::unique_ptr<TabPanel> proxy_error_;
  std::string proxy_error_url_;
  std::unique_ptr<TabPanel> move_question_;
  // The first one is shown in permission_prompt_.
  std::deque<PendingPermission> permission_requests_;
  std::unique_ptr<TabPanel> permission_prompt_;
  std::unique_ptr<FindBar> find_bar_;
  PasswordIcon password_icon_ = PasswordIcon::kHidden;
  // Developer tools (006): the dock while open, its own window while
  // undocked, and its place. The tab's bounds in its window, split between
  // page and dock. Dev tools asked for before the browser existed; the
  // browser closed while the dock was still closing (the tab goes after).
  std::unique_ptr<DevToolsDock> dock_;
  std::unique_ptr<DevToolsFrame> dock_frame_;
  std::string dock_position_ = "bottom";
  int dock_size_ = 320;
  RECT bounds_ = {};
  bool devtools_on_ = false;
  bool devtools_when_created_ = false;
  std::optional<POINT> inspect_when_created_;
  bool rules_affected_page_ = false;
  bool browser_closed_ = false;
  // Ad blocking (007): the current page's requests (at most 5000) and how
  // many were blocked; the page shown in place of a blocked one; the
  // element picker's rule, for a last check.
  std::vector<AdblockRequestInfo> adblock_requests_;
  int adblock_blocked_ = 0;
  std::unique_ptr<TabPanel> blocked_page_;
  std::unique_ptr<TabPanel> picked_rule_;
  std::vector<std::string> blocked_popups_;
  // A search typed in the find bar is running: the page, which takes the
  // focus when it shows a match, gives it back to the bar.
  bool finding_from_bar_ = false;
  bool muted_ = false;
  bool closing_ = false;
  // Expires with the tab, for tasks posted while it is open.
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace brouk::win

#endif  // BROUK_PLATFORM_WIN_TAB_H_
