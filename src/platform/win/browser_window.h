#ifndef BROUK_PLATFORM_WIN_BROWSER_WINDOW_H_
#define BROUK_PLATFORM_WIN_BROWSER_WINDOW_H_

#include <shobjidl.h>
#include <windows.h>
#include <wrl/client.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "cef/proxy_login_service.h"
#include "cef/search_suggest_request.h"
#include "cef/tab_client.h"
#include "cef/task_manager_handler.h"
#include "core/address_suggestions.h"
#include "core/closed_tabs.h"
#include "core/profile_registry.h"
#include "core/proxy_settings.h"
#include "core/session.h"
#include "core/shortcuts.h"
#include "core/tab_strip_model.h"
#include "include/cef_request_context.h"
#include "platform/win/adblock_popup.h"
#include "platform/win/adblock_requests_window.h"
#include "platform/win/autofill_prompt.h"
#include "platform/win/bitwarden_dialog.h"
#include "platform/win/bookmark_dialog.h"
#include "platform/win/bookmark_store.h"
#include "platform/win/bookmarks_bar.h"
#include "platform/win/command_palette.h"
#include "platform/win/downloads_popup.h"
#include "platform/win/favicon_cache.h"
#include "platform/win/password_drop_down.h"
#include "platform/win/password_prompt.h"
#include "platform/win/sign_in_dialog.h"
#include "platform/win/site_info_popup.h"
#include "platform/win/suggestions_popup.h"
#include "platform/win/tab.h"
#include "platform/win/tab_drag_image.h"
#include "platform/win/tab_panel.h"
#include "platform/win/tab_strip.h"
#include "platform/win/theme.h"
#include "platform/win/tunnel_dialog.h"
#include "platform/win/undo_notice.h"

namespace brouk::win {

class BrowserWindow;

// The app, as the browser windows see it. UI thread.
class LinkRoutingController;

// The "⋮" menu's update item (024, W4), as Chrome's "Relaunch to update".
struct UpdateMenuItem {
  enum class Kind { kNone, kUpdate, kDownloading, kRestart };
  Kind kind = Kind::kNone;
  std::string version;
};

class BrowserWindowOwner {
 public:
  // The request context of `profile`'s web data (005).
  virtual CefRefPtr<CefRequestContext> RequestContext(
      const ProfileId& profile) = 0;
  virtual ProfileId DefaultProfile() = 0;
  // A profile's name and colour for its group in the tab strip.
  virtual TabStrip::GroupLook ProfileLook(const ProfileId& profile) = 0;
  // What the site info says about the proxy `url` goes through in the
  // profile (017); empty without a proxy of the profile's own.
  virtual std::string ProxyRoute(const ProfileId& profile,
                                 const std::string& url) = 0;
  // The group menu's commands for a profile's SSH tunnel (017).
  enum class TunnelCommand { kConnect, kDisconnect, kReconnect, kShowLog };
  virtual void TunnelAction(const ProfileId& profile,
                            TunnelCommand command,
                            BrowserWindow& window) = 0;
  // Brouk's page for a page of the profile that could not load because its
  // proxy or SSH tunnel cannot be reached (017); nullopt keeps Chromium's.
  virtual std::optional<ProxyErrorPage> ProxyError(const ProfileId& profile,
                                                   const std::string& url) = 0;
  // Saved proxy sign-ins (017); null before they exist.
  virtual std::shared_ptr<ProxyLoginService> ProxyLogins() = 0;
  virtual TabClientDelegate::SearchEngine SearchEngine() = 0;
  // Opens a new browser window with a tab for `url` (empty: a new, empty
  // tab) in `profile` (empty: the default profile).
  virtual void OpenWindow(const std::string& url, const ProfileId& profile) = 0;
  // Opens an empty popup window (window.open() with a size, as Chrome) for
  // content of `width` x `height` pixels; null if it failed.
  virtual BrowserWindow* OpenPopupWindow(int width, int height) = 0;
  // The request context of internal pages (in memory only); only it can
  // load brouk:// pages.
  virtual CefRefPtr<CefRequestContext> InternalContext() = 0;
  // The bridge handler of an internal page shown in tab `tab` (the
  // licences, 023; history, 013), or null for pages that do not open in a
  // tab (yet). It acts on whichever window holds the tab (tabs move, 026).
  virtual std::unique_ptr<CefMessageRouterBrowserSide::Handler>
  InternalPageHandler(const std::string& page, TabId tab) = 0;
  // A new, hidden browser window at `frame` (screen pixels) for tabs moved
  // out of another window (026); the caller adds them and shows it.
  virtual BrowserWindow* OpenWindowForMovedTabs(const RECT& frame) = 0;
  // History (013): null before CEF is ready. A profile's history changed;
  // its most recent pages for the menu (null until read, which starts
  // reading them).
  virtual HistoryService* History() = 0;
  // Site icons for the bookmarks bar and menus (null before the history).
  virtual FaviconCache* Favicons() = 0;
  virtual void OnHistoryChanged(const ProfileId& profile) = 0;
  virtual const std::vector<HistoryMatch>* RecentPages(
      const ProfileId& profile) = 0;
  // History → Clear browsing data (013): the dialog on the history page.
  virtual void OpenClearBrowsingData() = 0;
  // Address bar suggestions (003): the search engine's suggestion URL
  // template (empty: none), and whether history pages are suggested.
  virtual std::string SearchSuggestTemplate() = 0;
  virtual bool HistorySuggestionsEnabled() = 0;
  // Downloads (014): the app's list (null before CEF is ready), the
  // setting downloads.ask_where_to_save, and unique paths in a profile's
  // download folder.
  virtual DownloadService* Downloads() = 0;
  // Built-in passwords (008) and form autofill (009); null before CEF is
  // ready.
  virtual PasswordManager* Passwords() = 0;
  virtual AutofillManager* Autofill() = 0;
  // Ad blocking (007): the app's service (null before CEF is ready), a site
  // on or off a profile's allowlist, a rule added to My filters.
  virtual AdblockService* Adblock() = 0;
  // Developer tools (006): where DevTools keeps its settings; the dock's
  // place and size (DIPs) and the toggle's side, from the settings; the
  // secret header names; a profile's request rules; browsers opened (+1)
  // or closed (-1), as Brouk quits after all have closed; DevTools in a
  // window of its own for one of Brouk's pages.
  // Link routing (010); null before CEF is ready.
  virtual LinkRoutingController* Routing() = 0;
  virtual DevToolsPreferences* DevToolsPrefs() = 0;
  virtual std::string DockPosition() = 0;
  virtual int DockSize() = 0;
  virtual void SetDockPosition(const std::string& position) = 0;
  virtual void SetDockSize(int size) = 0;
  virtual bool DevToolsToggleOnLeft() = 0;
  virtual std::string SecretHeaderNames() = 0;
  virtual ToolsHost::SecurityCheckConfig SecurityCheck(
      const ProfileId& profile) = 0;
  virtual ToolsHost::Rules RequestRules(const ProfileId& profile) = 0;
  virtual std::optional<Error> SetRequestRules(const ProfileId& profile,
                                               RequestRuleSet rules) = 0;
  virtual void BrowserCount(int delta) = 0;
  virtual void InspectPage(CefRefPtr<CefBrowser> page,
                           const std::wstring& title,
                           std::optional<POINT> at) = 0;
  virtual void SetAdblockSite(const std::string& host,
                              bool allowed,
                              const ProfileId& profile) = 0;
  virtual void AddAdblockRule(const std::string& rule,
                              std::function<void()> done) = 0;
  virtual bool AskWhereToSaveDownloads() = 0;
  virtual DownloadTarget ReserveDownloadPath(const std::string& suggested,
                                             const ProfileId& profile) = 0;
  virtual void ReleaseDownloadPath(const std::string& path) = 0;
  // Bookmarks (011): the app's store (null before CEF is ready), and
  // whether address bar suggestions include them.
  virtual BookmarkStore* Bookmarks() = 0;
  virtual bool BookmarkSuggestionsEnabled() = 0;
  // The setting bookmarks.bar: "always" or only on the new tab page.
  virtual bool BookmarksBarAlwaysShown() = 0;
  virtual void SetBookmarksBarAlwaysShown(bool always) = 0;
  // The task manager window (020), with the row `row` ("tab-12") selected
  // when not empty.
  virtual void OpenTaskManager(const std::string& row) = 0;
  // The shortcuts in effect (003), from the settings (changes apply at
  // once).
  virtual const ShortcutMap& Shortcuts() = 0;
  // For the command palette (003): the normal browser windows, and help's
  // sections as (anchor, title).
  virtual std::vector<BrowserWindow*> NormalWindows() = 0;
  virtual const std::vector<std::pair<std::string, std::string>>&
  HelpSections() = 0;
  virtual const std::vector<ProfileInfo>& ProfileList() = 0;
  // Opens the profile manager (brouk://profiles, 005) in its own window.
  virtual void OpenProfileManager() = 0;
  // The settings window (004) with `url` (brouk://settings/#...), or as it
  // is if `url` is empty.
  virtual void OpenSettings(const std::string& url) = 0;
  // Opens the help window (016), at a section if `anchor` is not empty.
  virtual void OpenHelp(const std::string& anchor) = 0;
  // Closes every window (the menu's Exit).
  virtual void CloseAllWindows() = 0;
  // Updates (024, W4): the menu's item, "Check for updates…", "Update
  // Brouk to …" (updates.mode notify) and "Restart to update".
  virtual UpdateMenuItem UpdateItem() = 0;
  virtual void CheckForUpdates() = 0;
  virtual void DownloadUpdate() = 0;
  virtual void RestartToUpdate() = 0;
  // Whether `window` is still open (popups opened from another window).
  virtual bool IsOpenWindow(const BrowserWindow* window) const = 0;
  // The window is gone; the owner deletes it (later, not from inside its
  // window procedure).
  virtual void OnWindowDestroyed(BrowserWindow* window) = 0;
  // Session restore (015): what a session holds changed (tabs, pages,
  // order, pinning, collapsing, the frame), and a normal window is about to
  // close its tabs (while its session state is still complete).
  virtual void OnSessionChanged() = 0;
  // Also asks first when closing would quit Brouk with downloads running
  // (014); false: the window stays open.
  virtual bool OnWindowClosing(BrowserWindow& window) = 0;
  // A page kept its tab open ("Leave site?"), and with it its window: if
  // Brouk was exiting, it is not any more.
  virtual void OnWindowCloseCancelled(BrowserWindow& window) = 0;
  // Reopen closed tabs (013): a tab closed on its own, a window closed as a
  // whole with its tabs, the list for the menu, and reopening one (nullopt:
  // the newest, Ctrl+Shift+T).
  virtual void OnTabClosedToReopen(ClosedTab tab) = 0;
  virtual void OnWindowClosedToReopen(std::int64_t window_id,
                                      std::vector<ClosedTab> tabs) = 0;
  virtual const std::deque<ClosedEntry>& RecentlyClosed() = 0;
  virtual void ReopenClosed(std::optional<std::int64_t> entry_id) = 0;

 protected:
  virtual ~BrowserWindowOwner() = default;
};

// A top-level browser window. Normal windows draw their own title bar with
// the tab strip in it (024, like Chrome and Edge), keeping the system's
// resizing, snapping and snap layouts; below it are the toolbar (back,
// forward, reload, address bar) and the active tab. Popup windows have the
// system title bar and a read-only address bar (Chrome). The tabs' order
// and selection follow the core's TabStripModel.
class BrowserWindow final : public TabHost,
                            public BookmarksBar::Delegate,
                            public DownloadsPopup::Delegate,
                            public AdblockPopup::Delegate,
                            public SiteInfoPopup::Delegate {
 public:
  enum class Kind { kNormal, kPopup };

  BrowserWindow(BrowserWindowOwner& owner, Kind kind);
  ~BrowserWindow() override;
  BrowserWindow(const BrowserWindow&) = delete;
  BrowserWindow& operator=(const BrowserWindow&) = delete;

  // Creates the window, not yet shown. `content_width` and
  // `content_height`: the page area's size for popups (0: default size).
  bool Create(int content_width = 0, int content_height = 0);
  void Show();
  void Activate();
  // The theme setting changed (004): Brouk's window parts follow.
  void RefreshTheme();
  // Settings the tabs' renderers follow (the JSON viewer, 006).
  void SendRendererConfig(bool json_viewer);
  // Opens a tab with `url` at the end of `profile`'s group (empty: the
  // default profile); an empty tab, with the address bar focused, if `url`
  // is empty.
  void OpenTab(const std::string& url,
               bool foreground,
               const ProfileId& profile = ProfileId(),
               bool bookmark = false);
  // A tab for a popup or link from `opener` (in this or another window), in
  // its profile, after the opener if it is here. The caller creates its
  // browser.
  Tab* InsertTabFromOpener(const Tab* opener, bool foreground);
  // Opens an internal page (brouk://...) as the last tab, in the default
  // profile's group, closing an empty active tab; a tab already showing it
  // is reused (only the fragment changes). Help, settings and profiles open
  // their own windows.
  void OpenInternalPage(const std::string& url);
  // A page chosen on the history page in tab `from` (013): in place of the
  // history tab when it is in `profile` (empty: the tab's own), else, or
  // with `new_tab`, as a new tab of `profile`.
  void OpenPageFromTab(TabId from,
                       const ProfileId& profile,
                       const std::string& url,
                       bool new_tab,
                       const std::wstring& source_name = L"From History",
                       bool bookmark = false);
  // Link routing (010): the profiles with a group here, the groups, the
  // active tab's title (the picker); an address typed into tab `tab`
  // loading there; a link opened next to tab `opener` (at the end of
  // `profile`'s group if it is gone); a new tab that stayed unused closing.
  std::vector<ProfileId> GroupProfiles() const;
  std::vector<TabStripModel::Group> TabGroups() const;
  std::wstring ActiveTabTitle() const;
  void LoadTypedUrlInTab(TabId tab, const std::string& url);
  void OpenUrlNextToTab(TabId opener,
                        const std::string& url,
                        const ProfileId& profile,
                        bool foreground);
  void CloseTabIfUnused(TabId tab);
  // A tab's profile (the default profile if it is gone; for an internal
  // page, the profile it was opened from, which the page preselects), and
  // any web browser of `profile` here (for the DevTools protocol).
  ProfileId ProfileOfTab(TabId id);
  CefRefPtr<CefBrowser> AnyBrowserInProfile(const ProfileId& profile) const;
  // Downloads (014): the toolbar button follows the app's list (shown once
  // something was downloaded in this run, with the progress of running
  // downloads and a dot for finished ones not seen yet); Retry on the
  // downloads page starts a download again with a browser of its profile,
  // or loads its address in a new tab.
  void DownloadsChanged();
  void RetryDownload(const DownloadEntry& entry);
  // Bookmarks (011): the star follows the bookmarks; a bookmark opens in
  // its linked profile, or a general one in the active tab's (from the
  // manager page in tab `from`: in place of it when it may).
  void BookmarksChanged();
  // Site icons arrived (FaviconCache): the bookmarks bar redraws.
  void FaviconsChanged();
  void OpenBookmark(BookmarkId id, BookmarkOpen how) override;
  // Task manager (020): this window's tabs as rows, in strip order, and
  // an action on one of them (false if it is not here).
  void AppendTaskPages(std::vector<TaskManagerPage>& pages);
  // The command palette (003, Ctrl+K): this window's tabs as entries
  // (choosing one goes to it).
  void AppendPaletteTabs(std::vector<PaletteEntry>& entries);
  bool ActOnTab(TabId id, TaskPageAction action);
  void OpenBookmarkFromTab(TabId from, BookmarkId id, bool new_tab);
  // Removes a tab whose browser never came (the popup was aborted).
  void RemoveUncreatedTab(TabId id);
  Tab* FindTab(TabId id);
  // Profiles (005): the number of tabs of `profile` here, closing them
  // (the profile is deleted), and following changed names, colours or the
  // default profile.
  int TabCountInProfile(const ProfileId& profile) const;
  void CloseTabsInProfile(const ProfileId& profile);
  void ProfilesChanged();
  // SSH tunnels (017): whether a tab of the profile here may use the
  // network (open, not closing, not a restored tab waiting to be shown);
  // reloading its tabs showing an error page once the tunnel connected;
  // redrawing the group labels; ssh's question or the log in a dialog
  // (`done` gets nullopt for Cancel, and when another dialog is open).
  bool UsesNetworkOfProfile(const ProfileId& profile) const;
  void ReloadFailedTabsInProfile(const ProfileId& profile);
  void TunnelsChanged();
  void ShowTunnelDialog(TunnelDialog::Kind kind,
                        std::wstring title,
                        std::wstring message,
                        std::wstring log,
                        TunnelDialog::Done done);
  HWND hwnd() const { return window_; }
  bool is_normal() const { return kind_ == Kind::kNormal; }
  bool closing() const { return closing_; }
  // Unique in this run: where a closed tab came from (013).
  std::int64_t window_id() const { return window_id_; }
  // A closed tab back at its place in its profile group (013).
  void RestoreClosedTab(const ClosedTab& closed, bool activate);

  // Moving tabs between windows (026), keeping their pages: `ids` to
  // `target` at a drop place in its strip (the end of their group:
  // kEnd), or to a new window at `frame` (screen pixels). This window
  // closes when no tabs are left in it.
  static constexpr std::size_t kEnd = SIZE_MAX / 2;
  void MoveTabsTo(const std::vector<TabId>& ids,
                  BrowserWindow& target,
                  std::size_t position = kEnd,
                  std::size_t group_index = kEnd);
  void MoveTabsToNewWindow(const std::vector<TabId>& ids, const RECT& frame);

  // Session restore (015). The window as the session saves it (nullopt for
  // popups and closing windows), and bringing a saved one back before
  // Show(): only the active tab loads, the others when first shown.
  std::optional<SessionWindow> SessionState() const;
  void Restore(const SessionWindow& saved);
  // Only one new, empty tab (the start's window, which Restore replaces).
  bool HasOnlyNewTab() const;
  void ShowRestorePagesBar(std::function<void()> restore);

  // TabHost:
  void OnTabChanged(Tab& tab) override;
  void OnTabClosed(Tab& tab) override;
  void OnTabCloseCancelled(Tab& tab) override;
  std::optional<PopupHost> OnTabPopup(Tab& opener,
                                      const PopupRequest& request) override;
  void OnTabPopupAborted(Tab& opener, int popup_id) override;
  void OnTabFullscreenChanged(Tab& tab, bool fullscreen) override;
  void OpenUrlFromTab(Tab& opener,
                      const std::string& url,
                      OpenDisposition disposition) override;
  bool OnTabKey(const CefKeyEvent& event) override;
  TabClientDelegate::SearchEngine TabSearchEngine() override;
  int FaviconSize() override;
  // BookmarksBar::Delegate:
  void OpenAllBookmarks(BookmarkId folder) override;
  void EditBookmark(BookmarkId id) override;
  void RemoveBookmark(BookmarkId id) override;
  void AddBookmark(BookmarkId folder, std::size_t index) override;
  void AddBookmarkFolder(BookmarkId folder, std::size_t index) override;
  void MoveBookmark(BookmarkId id,
                    BookmarkId parent,
                    std::size_t index) override;
  void ShowBookmarkManager() override;
  void ToggleBookmarksBar() override;
  std::wstring ShortcutText(std::string_view action) override;
  void DropLink(const std::string& url,
                const std::string& title,
                BookmarkId parent,
                std::size_t index) override;

  // DownloadsPopup::Delegate:
  DownloadService* PopupDownloads() override;
  COLORREF PopupProfileColor(const ProfileId& profile) override;
  void PopupRetryDownload(const DownloadEntry& entry) override;
  void PopupShowAllDownloads() override;
  bool BookmarksBarAlwaysShown() override;

  HistoryService* TabHistory() override;
  void OnTabHistoryChanged(Tab& tab) override;
  void OnTabFaviconStored(Tab& tab) override;
  bool TabKeepsFocusOnNavigation(const Tab& tab) override;
  void OnTabBrowserCreated(Tab& tab) override;
  DownloadService* TabDownloads() override;
  bool TabAskWhereToSaveDownloads() override;
  DownloadTarget TabReserveDownloadPath(const std::string& suggested,
                                        const ProfileId& profile) override;
  void TabReleaseDownloadPath(const std::string& path) override;
  PasswordManager* TabPasswords() override;
  std::shared_ptr<ProxyLoginService> TabProxyLogins() override;
  std::optional<ProxyErrorPage> TabProxyErrorPage(
      Tab& tab,
      const std::string& url) override;
  void TabTunnelAction(Tab& tab, bool connect) override;
  void ShowTabPasswordList(Tab& tab,
                           const std::vector<PasswordMenuItem>& items,
                           const std::optional<RECT>& field,
                           PasswordMenuDone done) override;
  void HideTabPasswordList(Tab& tab) override;
  bool TabPasswordListKey(Tab& tab, int key) override;
  void ShowTabPasswordPrompt(Tab& tab,
                             const PasswordPrompt& prompt,
                             PasswordPromptDone done) override;
  void OnTabPasswordIconChanged(Tab& tab) override;
  void OpenTabPasswordsPage(Tab& tab) override;
  CefRefPtr<CefRequestContext> TabDevToolsContext() override;
  DevToolsPreferences* TabDevToolsPreferences() override;
  std::string TabDockPosition() override;
  int TabDockSize() override;
  void SetTabDockPosition(const std::string& position) override;
  void SetTabDockSize(int size) override;
  std::string TabSecretHeaderNames() override;
  ToolsHost::SecurityCheckConfig TabSecurityCheck(
      const ProfileId& profile) override;
  ToolsHost::Rules TabRequestRules(const ProfileId& profile) override;
  std::optional<Error> SetTabRequestRules(const ProfileId& profile,
                                          RequestRuleSet rules) override;
  void OnTabDevToolsChanged(Tab& tab) override;
  void TabBrowserCount(int delta) override;
  void InspectPage(CefRefPtr<CefBrowser> page,
                   const std::wstring& title,
                   std::optional<POINT> at) override;
  // Developer tools (006): the settings changed (dock place, the toggle's
  // side); a profile's request rules changed.
  void ApplyDevToolsSettings();
  void RequestRulesChanged(const ProfileId& profile,
                           const RequestRuleSet& rules);
  bool RouteTabFirstNavigation(Tab& tab, const std::string& url) override;
  AdblockService* TabAdblock() override;
  void OnTabAdblockChanged(Tab& tab) override;
  std::string TabAdblockListName(const std::string& list_id) override;
  void AllowAdblockSiteFromTab(Tab& tab, const std::string& url) override;
  void AddTabAdblockRule(Tab& tab, const std::string& rule) override;
  // AdblockPopup::Delegate (the shield's popup, for the active tab):
  void PopupSetAdblockSiteEnabled(bool enabled) override;
  void PopupAddAdblockRule(const std::string& rule) override;
  void PopupShowBlockedRequests() override;
  void PopupReportBrokenSite() override;
  void PopupStartElementPicker() override;
  void PopupOpenAdblockSettings() override;
  void PopupOpenAdblockHelp() override;
  // SiteInfoPopup::Delegate:
  void SiteInfoReload() override;
  AutofillManager* TabAutofill() override;
  void ShowTabAutofillPrompt(Tab& tab,
                             const AutofillPrompt& prompt,
                             AutofillPromptDone done) override;
  void OpenTabAutofillSettings(Tab& tab) override;
  void AskTabBitwardenPassword(Tab& tab,
                               const BitwardenPasswordRequest& request,
                               BitwardenPasswordSubmit submit,
                               std::function<void()> cancelled) override;
  void ShowTabSignInDialog(Tab& tab,
                           const HttpAuthDialog& dialog,
                           HttpAuthDone done) override;

 private:
  static LRESULT CALLBACK WindowProc(HWND window,
                                     UINT message,
                                     WPARAM wparam,
                                     LPARAM lparam);
  static LRESULT CALLBACK AddressProc(HWND window,
                                      UINT message,
                                      WPARAM wparam,
                                      LPARAM lparam,
                                      UINT_PTR id,
                                      DWORD_PTR data);
  LRESULT HandleMessage(UINT message, WPARAM wparam, LPARAM lparam);

  // The custom title bar.
  LRESULT OnNcCalcSize(WPARAM wparam, LPARAM lparam);
  LRESULT OnNcHitTest(LPARAM lparam);
  void OnNcButton(UINT message, WPARAM hit_code);
  void OnMouse(UINT message, POINT point);
  int ResizeBorderHeight() const;

  void CreateControls();
  void UpdateFonts();
  void Layout();
  void Paint();
  void PaintToolbar(HDC dc);
  void DrawToolbarButton(const DRAWITEMSTRUCT& item);
  // The downloads button: its glyph, a progress line under it while
  // downloads run, a dot for unseen finished ones.
  void DrawDownloadsButton(const DRAWITEMSTRUCT& item);
  // The downloads page (brouk://downloads, Ctrl+J); everything is seen.
  void ShowDownloads();
  // After deleting a bookmark or folder (011): `message` with Undo for a
  // few seconds, under `anchor` (screen pixels).
  void OfferUndoRemove(const wchar_t* message, const RECT& anchor);
  // The star's bubble for an existing bookmark (`added`: just saved).
  void ShowBookmarkBubble(BookmarkId bookmark,
                          bool added,
                          const ProfileId& profile);
  void AskNewFolderFor(BookmarkId bookmark,
                       const BookmarkDialogValues& values,
                       const ProfileId& profile);
  // The toolbar button: the list under it (Chrome's downloads bubble).
  void ShowDownloadsPopup();
  // The last 24 hours of downloads of all profiles, for the list.
  void ListRecentDownloads(
      std::function<void(std::vector<DownloadEntry>)> done);
  // The running downloads' progress on the window's taskbar button, as
  // Chrome shows it.
  void UpdateTaskbarProgress();
  // Ctrl+K: the command palette over this window.
  void ShowCommandPalette();
  std::vector<PaletteEntry> PaletteActions();
  // Bookmarks (011): whether a tab's page can be bookmarked (a web or file
  // page); Ctrl+D (the star): bookmarks the page, or edits its bookmark, in
  // a bubble under the star; Ctrl+Shift+D: the active profile's tabs into
  // a new folder; the "⋮" → Bookmarks submenu with the bar and Other
  // bookmarks, folders as submenus (`ids` maps its commands).
  bool CanBookmark(const Tab* tab) const;
  void BookmarkPage();
  void BookmarkAllTabs();
  void AppendBookmarkMenu(HMENU menu,
                          BookmarkId folder,
                          const ProfileId& profile,
                          std::vector<BookmarkId>& ids);
  // Opens a bookmark dialog under `anchor` (screen pixels), unless one is
  // open; `done` runs when it closes.
  void ShowBookmarkDialog(BookmarkDialog::Options options,
                          const RECT& anchor,
                          BookmarkDialog::Done done);
  // The bubble or folder dialog closed: deleted from a task.
  void CloseBookmarkDialog();
  // Ad blocking (007): the shield shows the active page's blocked count,
  // dimmed when blocking is off for the site; hidden where there is
  // nothing to block. A click opens its popup.
  void UpdateShield();
  // Developer tools (006): the toolbar's toggle, accent when on, orange
  // when a request rule changed the page.
  void UpdateDevToolsToggle();
  void DrawDevToolsToggle(const DRAWITEMSTRUCT& item);
  void DrawShieldButton(const DRAWITEMSTRUCT& item);
  void ShowAdblockPopup();
  // The site icon at the left of the address bar (012): its glyph follows
  // the page's security, clicking it shows the site information.
  void UpdateSiteIcon();
  void ShowSiteInfo();
  bool AdblockSiteEnabled(const Tab* tab) const;
  // Passwords (008): the key icon's place, for the list and the prompt;
  // closing the drop-down (it answers -1) and the prompt.
  RECT KeyScreenRect() const;
  void ClosePasswordList();
  void ClosePasswordPrompt();
  // Where a dialog opened from the bar goes: under the mouse.
  RECT CursorAnchor() const;
  // The bookmarks bar (011): shown always, or on the new tab page only
  // (the setting); updated from the bookmarks and the active tab.
  bool BookmarksBarShown();
  void UpdateBookmarksBar();
  RECT BookmarksBarBounds() const;
  RECT StarScreenRect() const;
  // The indicators at the right of the address bar: zoom ("110 %", click
  // resets to 100 %) and "Pop-ups blocked" (click lists them).
  void DrawIndicator(const DRAWITEMSTRUCT& item);
  void UpdateIndicators();
  // Chrome's "Pop-ups blocked" bubble as a menu: open one, or allow pop-ups
  // for the site from now on.
  void ShowBlockedPopups();
  // The "⋮" menu (Chrome's "Customise and control"): new tab and window,
  // help, licences, exit.
  void ShowAppMenu();
  // Chrome's tab menu (right-click on a tab).
  void ShowTabMenu(TabId id, POINT screen_point);
  // A new tab right after `after` with `url` (empty: a new, empty tab).
  void OpenTabAfter(TabId after, const std::string& url);
  // A tab dropped on another profile's group (005): asks, then reopens its
  // address in that profile and closes it.
  void MoveTabToProfile(TabId id, const ProfileId& profile);
  // The profile group a dragged tab is over, if not its own.
  std::optional<ProfileId> DropTarget(POINT point) const;

  // Moving tabs between windows (026). A tab taken out of a window with
  // what the window knew of it.
  struct MovedTab {
    std::unique_ptr<Tab> tab;
    bool pinned = false;
    bool was_active = false;
    std::optional<ProfileId> opened_from;  // For internal pages.
  };
  std::vector<MovedTab> DetachTabs(const std::vector<TabId>& ids);
  // Adds tabs at `position` in their profile's group (created as the
  // `group_index`-th group if missing), in their order.
  void AttachTabs(std::vector<MovedTab> tabs,
                  std::size_t position,
                  std::size_t group_index);
  void CloseIfEmpty();
  std::vector<TabId> TabIdsInProfile(const ProfileId& profile) const;
  // A tab's place inside its profile group.
  std::size_t PositionInGroup(TabId id) const;
  // "Move tab to another window" and the group label's menu: "New window"
  // (if `new_window_item`), then the other browser windows, named by their
  // active tab, collected in `targets`.
  void AppendMoveMenu(HMENU menu,
                      UINT new_window_command,
                      bool new_window_item,
                      std::vector<BrowserWindow*>& targets);
  void ShowGroupMenu(const ProfileId& profile, POINT screen_point);
  // Moves `ids` to the chosen window of a move menu: a new window next to
  // this one, or a window of `targets`.
  void MoveTabsByMenu(const std::vector<TabId>& ids,
                      UINT command,
                      UINT new_window_command,
                      const std::vector<BrowserWindow*>& targets);

  // Dragging tabs or a group out of the strip (026), as in Chrome: their
  // image follows the mouse, or the window itself when they are all its
  // tabs. Dropped on a browser window's strip they go there, elsewhere
  // into a new window. Escape cancels.
  void StartDragOut(std::vector<TabId> ids,
                    const ProfileId& profile,
                    bool group,
                    const RECT& part,
                    POINT point);
  void ContinueDragOut(POINT screen);
  void EndDragOut(bool drop);
  // The front browser window at `screen` (null: none, or another app's
  // window is in front), skipping this one when it is being moved.
  BrowserWindow* WindowAt(POINT screen, bool skip_self) const;
  // Tabs dragged over this window: the drop place at `screen` with the
  // insertion mark shown, or nullopt when not over the strip.
  std::optional<TabStrip::DropPlace> DragOver(
      POINT screen,
      const ProfileId& profile,
      const std::vector<TabId>& excluded,
      bool group);
  void HideDropMark();
  // A picture of part of the strip (client pixels), for the drag image.
  HBITMAP SnapshotStrip(const RECT& part);
  void PaintStrip(HDC dc);
  RECT StripBounds() const;
  RECT ToolbarBounds() const;
  RECT ContentBounds() const;
  int Scale(int dips) const;
  void InvalidateStrip();
  void LayoutStrip();
  // A click on a profile group's label: collapses or expands it, or shows
  // its tabs when it was collapsed for lack of room.
  void ToggleGroup(const ProfileId& profile);

  // After tabs were added, removed, moved or activated: shows the active
  // tab and updates the strip, toolbar and window title.
  void ModelChanged();
  // Focuses the active tab's page, or the address bar for an empty tab.
  void FocusActiveTab();
  Tab* ActiveTab();
  void CloseTab(TabId id);
  // The tab as Reopen Closed Tab needs it; `index` is its model index.
  ClosedTab ClosedTabFor(const Tab& tab, std::size_t index) const;
  void UpdateToolbar();
  void UpdateSpinner();

  // Full screen (F11, or a page's HTML full screen, 012): the window covers
  // its monitor without frame, tab strip or toolbar.
  void SetFullscreen(bool fullscreen);
  // "Press Esc to exit full screen" for a few seconds, as in Chrome.
  void ShowFullscreenHint(const wchar_t* text);

  // Browser shortcuts (003), from the page, the address bar or the window:
  // the key's action in the settings, run if there is one. Returns true if
  // the key was a shortcut.
  bool HandleShortcut(int key, bool control, bool alt, bool shift);
  // Runs a shortcut action by its id (src/core/shortcuts.cc); false if it
  // does nothing in this window.
  bool RunAction(std::string_view action);
  // A menu item's text with the action's shortcut: "New tab\tCtrl+T".
  std::wstring MenuLabel(std::wstring_view label, std::string_view action);
  void FocusAddressBar();
  void NavigateToAddressBarText();
  void ShowAddress();
  // Sets the address field's text without it counting as typing, with the
  // selection from `select_from` to the end (-1: the caret at the end).
  void SetAddressText(const std::wstring& text, int select_from = -1);
  // Loads `url` from the address bar in the active tab; `typed` counts for
  // history ranking (addresses, not searches; Chrome).
  void NavigateActiveTab(const std::string& url, bool typed);

  // Copies or cuts the address bar's selection when the whole address is
  // selected: it goes on the clipboard as a full URL with its scheme
  // (AddressTextForCopy). Returns false to leave it to the edit control.
  // UI thread.
  bool CopyAddressSelection(bool cut);
  // Address bar suggestions (003), as on macOS: the field's text changed by
  // typing; asking the sources again (the profile's history, the search
  // engine); showing the list with the first row's inline completion; the
  // keys the field passes on while the list is open (Up, Down, Escape,
  // Shift+Delete); running a row as Return does.
  void OnAddressEdited();
  void UpdateSuggestions();
  void ShowSuggestions();
  void CloseSuggestions();
  bool HandleSuggestionKey(int key, bool shift);
  void OpenSuggestionRow(int row);

  BrowserWindowOwner& owner_;
  const Kind kind_;
  const std::int64_t window_id_;
  // Closed tabs (013): the window's tabs when it started closing as a
  // whole (one entry), tabs replaced by another (moved to a profile) and
  // profiles being deleted, whose tabs are not kept.
  // `closed_snapshot_ids_` names the tabs of `closed_snapshot_`, in its order.
  std::vector<ClosedTab> closed_snapshot_;
  std::vector<TabId> closed_snapshot_ids_;
  std::set<TabId> replaced_tabs_;
  // Internal page tabs (in the default profile's group): the profile of the
  // tab they were opened from.
  std::map<TabId, ProfileId> opened_from_;
  std::set<ProfileId> discarded_profiles_;
  TabStripModel model_;
  std::map<TabId, std::unique_ptr<Tab>> tabs_;
  // Popups being created from this window's tabs: (opener, popup id) to
  // the window and tab that will hold them.
  std::map<std::pair<TabId, int>, std::pair<BrowserWindow*, TabId>>
      pending_popups_;

  HWND window_ = nullptr;
  HWND back_ = nullptr;
  HWND forward_ = nullptr;
  HWND reload_ = nullptr;
  HWND menu_ = nullptr;
  HWND downloads_ = nullptr;
  HWND star_ = nullptr;  // In the address bar (011).
  HWND site_ = nullptr;  // The address bar's site icon (012).
  SiteInfoPopup site_info_popup_{*this};
  std::unique_ptr<BookmarkDialog> bookmark_dialog_;
  // Passwords (008): the key icon in the address bar, the drop-down of a
  // login field or the key icon (one per window, for the tab named), and
  // the save prompt.
  HWND key_ = nullptr;
  std::unique_ptr<PasswordDropDown> password_list_;
  std::optional<TabId> password_list_tab_;
  std::unique_ptr<PasswordPromptBubble> password_prompt_;
  // A tab in the background asked to offer saving a password (its login
  // opened a new tab): offered when it is back in front, as Chrome. 0: none.
  TabId password_prompt_tab_ = 0;
  std::unique_ptr<BitwardenPasswordDialog> bitwarden_dialog_;
  std::unique_ptr<TunnelDialog> tunnel_dialog_;
  std::unique_ptr<SignInDialog> sign_in_dialog_;
  // Autofill (009): the offer to save a submitted form, under the star.
  std::unique_ptr<AutofillPromptBubble> autofill_prompt_;
  // Ad blocking (007): the shield button, its popup, and the blocked
  // requests window.
  HWND shield_ = nullptr;
  HWND devtools_ = nullptr;  // The developer tools toggle (006).
  bool devtools_on_left_ = false;
  AdblockPopup adblock_popup_{*this};
  std::unique_ptr<AdblockRequestsWindow> adblock_requests_;
  std::unique_ptr<BookmarksBar> bookmarks_bar_;
  CommandPalette palette_;
  DownloadsPopup downloads_popup_{*this};
  UndoNotice undo_notice_;
  Microsoft::WRL::ComPtr<ITaskbarList3> taskbar_;
  bool taskbar_progress_ = false;
  // The site icons of the "⋮" menu while it shows.
  std::vector<Favicon> menu_icons_;
  bool bookmarks_bar_shown_ = false;
  HWND zoom_ = nullptr;
  HWND popups_ = nullptr;
  // Tab titles and the strip's buttons on hover.
  HWND tooltip_ = nullptr;
  std::wstring tooltip_text_;
  HWND address_ = nullptr;
  HFONT text_font_ = nullptr;
  HFONT icon_font_ = nullptr;
  int text_height_ = 0;
  RECT address_field_ = {};  // The rounded field behind the address edit.
  HBRUSH field_brush_ = nullptr;
  Theme theme_;
  TabStrip strip_;

  TabStrip::Hit hover_;
  TabStrip::Hit pressed_;
  // A tab being dragged to another place in the strip, or a group by its
  // label (026).
  std::optional<TabId> drag_tab_;
  std::optional<ProfileId> drag_group_;
  POINT drag_start_ = {};
  bool dragging_ = false;
  // Tabs or a group dragged out of the strip (026).
  struct DragOut {
    std::vector<TabId> ids;
    ProfileId profile;
    bool group = false;
    bool move_window = false;  // All the window's tabs: the window moves.
    POINT grab = {};  // The mouse from the image's (or window's) corner.
    RECT start_frame = {};
    std::unique_ptr<TabDragImage> image;
    BrowserWindow* target = nullptr;
    TabStrip::DropPlace place;
  };
  std::optional<DragOut> drag_out_;
  // Where tabs dragged over this window would go.
  std::optional<int> drop_mark_;
  bool tracking_mouse_ = false;
  bool active_ = true;
  // Where the keyboard focus was when the window was deactivated (the
  // address bar, a find bar, a dialog over a page, ...), to go back there.
  HWND saved_focus_ = nullptr;
  bool closing_ = false;
  // Address bar suggestions (003). Answers carry suggest_generation_, so
  // late answers for older text are dropped.
  std::unique_ptr<SuggestionsPopup> suggestions_;
  std::wstring typed_text_;
  // The last edit added text at the end: inline completion is allowed.
  bool allow_inline_ = false;
  bool setting_address_ = false;
  bool suggesting_ = false;
  std::uint64_t suggest_generation_ = 0;
  std::vector<HistoryMatch> history_matches_;
  std::vector<std::string> search_suggestions_;
  std::vector<AddressSuggestion> suggestion_rows_;
  CefRefPtr<SearchSuggestRequest> suggest_request_;
  // Expires with the window, for answers that come later.
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
  bool spinner_running_ = false;
  bool fullscreen_ = false;
  // The window went full screen because a page asked (not F11), and leaves
  // it with the page.
  bool fullscreen_for_page_ = false;
  std::optional<TabId> fullscreen_tab_;
  // How Show() shows the window (maximised if restored so, 015).
  int show_command_ = SW_SHOWNORMAL;
  // To restore the window after full screen.
  WINDOWPLACEMENT saved_placement_ = {};
  LONG_PTR saved_style_ = 0;
  std::unique_ptr<TabPanel> fullscreen_hint_;
  int spinner_step_ = 0;
};

}  // namespace brouk::win

#endif  // BROUK_PLATFORM_WIN_BROWSER_WINDOW_H_
