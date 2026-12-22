// One tab: its CEF browser, the view hosting it and the state the UI shows.
// Main thread only.

#import <Cocoa/Cocoa.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#import "platform/mac/devtools_dock.h"

#include "cef/devtools_preferences.h"
#include "cef/tab_client.h"
#include "core/history_store.h"
#include "core/profile_id.h"
#include "core/proxy_settings.h"
#include "core/tab_strip_model.h"
#include "include/cef_browser.h"
#include "include/cef_request_context.h"
#include "include/wrapper/cef_message_router.h"

NS_ASSUME_NONNULL_BEGIN

@class BRTab;

// Receives a tab's events; implemented by the window controller.
@protocol BRTabDelegate <NSObject>
- (void)tabDidCreateBrowser:(BRTab*)tab;
- (void)tabDidChangeState:(BRTab*)tab;
- (std::optional<brouk::PopupHost>)tab:(BRTab*)tab
                            wantsPopup:(const brouk::PopupRequest&)request;
- (void)tab:(BRTab*)tab popupAborted:(int)popupId;
- (void)tabCloseReady:(BRTab*)tab;
// A close asked for with requestClose ended with the user staying on the
// page ("Leave site?"): the tab stays, and may be closed again.
- (void)tabCloseCancelled:(BRTab*)tab;
- (void)tabDidClose:(BRTab*)tab;
- (BOOL)tab:(BRTab*)tab handleUnhandledKeyEvent:(NSEvent*)event;
// YES keeps keyboard focus out of the page when it starts loading (the
// address bar of a new tab keeps it).
- (BOOL)tabKeepsFocusOnNavigation:(BRTab*)tab;
- (brouk::DownloadTarget)tab:(BRTab*)tab
         reserveDownloadPath:(const std::string&)suggested;
- (void)tab:(BRTab*)tab releaseDownloadPath:(const std::string&)path;
- (void)tab:(BRTab*)tab fullscreenChanged:(BOOL)fullscreen;
// History (013): a page was shown, or its title changed.
- (void)tab:(BRTab*)tab
    visitedURL:(const std::string&)url
         title:(const std::string&)title
    transition:(brouk::VisitTransition)transition;
- (void)tab:(BRTab*)tab titleChanged:(NSString*)title forURL:(NSString*)url;
// The page's favicon (PNG) arrived or is the same for a new page.
- (void)tab:(BRTab*)tab
    favicon:(const std::vector<std::uint8_t>&)png
    iconURL:(const std::string&)iconURL
     forURL:(NSString*)url;
// The page last recorded forwarded to the next one by itself.
- (void)tab:(BRTab*)tab visitRedirectedFrom:(const std::string&)url;
- (void)tab:(BRTab*)tab
        openURL:(NSString*)url
    disposition:(brouk::OpenDisposition)disposition;
// Link routing (010): the first page of a tab a page opened blank. YES
// when it went to another profile (the tab then closes).
- (BOOL)tab:(BRTab*)tab routeFirstNavigation:(NSString*)url;
// Settings the tab follows (004).
- (brouk::TabClientDelegate::SearchEngine)searchEngine;
- (BOOL)askWhereToSaveDownloads;
// Developer tools (006): the tab's state changed (the toolbar toggle shows
// it); the dock's position buttons and divider change the shared position
// and size; keys DevTools did not use.
- (void)tabDevToolsChanged:(BRTab*)tab;
- (void)tab:(BRTab*)tab wantsDockPosition:(NSString*)position;
- (void)tab:(BRTab*)tab resizedDockTo:(CGFloat)size;
- (NSString*)dockPosition;
- (CGFloat)dockSize;
// Where the DevTools frontend runs, its settings, and the app's browser
// counter (006).
- (CefRefPtr<CefRequestContext>)devToolsContext;
- (brouk::DevToolsPreferences*)devToolsPreferences;
- (id<BRBrowserCounter>)browserCounter;
- (NSString*)secretHeaderNames;
// The security check's settings and the profile's folder (029).
- (brouk::ToolsHost::SecurityCheckConfig)securityCheckForProfile:
    (const brouk::ProfileId&)profile;
// Request rules of a profile (006).
- (brouk::ToolsHost::Rules)requestRulesForProfile:
    (const brouk::ProfileId&)profile;
- (std::optional<brouk::Error>)setRequestRules:(brouk::RequestRuleSet)rules
                                    forProfile:(const brouk::ProfileId&)profile;
// Ad blocking (007): the page's blocked count or requests changed; a list's
// name for messages; "Allow this site" on the blocked page.
- (void)tabAdblockChanged:(BRTab*)tab;
// Null before CEF is ready.
- (nullable const brouk::AdblockService*)adblockService;
- (NSString*)adblockListName:(const std::string&)listId;
- (void)tab:(BRTab*)tab allowSiteOf:(NSString*)url;
// The element picker picked `selector` on the page at `url`.
- (void)tab:(BRTab*)tab pickedElement:(NSString*)selector onPage:(NSString*)url;
// Password manager (008): null before CEF is ready; the key icon's state
// changed; the save prompt and the key icon's menu, anchored to the icon;
// the passwords page.
- (nullable brouk::PasswordManager*)passwordManager;
// Saved proxy sign-ins (017); null before CEF is ready.
- (std::shared_ptr<brouk::ProxyLoginService>)proxyLoginService;
// Brouk's page for a page of `tab` that could not load because its
// profile's proxy cannot be reached (017); nullopt keeps Chromium's.
- (std::optional<brouk::ProxyErrorPage>)tab:(BRTab*)tab
                       proxyErrorPageForURL:(const std::string&)url;
// Connect or Show log on that page (a BRTunnelAction).
- (void)tab:(BRTab*)tab chooseTunnelAction:(NSInteger)action;
- (void)tabPasswordIconChanged:(BRTab*)tab;
- (void)tab:(BRTab*)tab
    showPasswordPrompt:(const brouk::PasswordPrompt&)prompt
                  done:(brouk::PasswordPromptDone)done;
- (void)tab:(BRTab*)tab
    showKeyIconMenu:(const brouk::PasswordMenu&)menu
               done:(brouk::PasswordMenuDone)done;
- (void)tabOpenPasswordsPage:(BRTab*)tab;
// Form autofill (009): null before CEF is ready; the save prompt; Settings
// → Autofill.
- (nullable brouk::AutofillManager*)autofillManager;
- (void)tab:(BRTab*)tab
    showAutofillPrompt:(const brouk::AutofillPrompt&)prompt
                  done:(brouk::AutofillPromptDone)done;
- (void)tabOpenAutofillSettings:(BRTab*)tab;
// Downloads (014): null before CEF is ready.
- (nullable brouk::DownloadService*)downloadService;
// Task manager (020): the tab's browser closed for Unload; it is not
// counted any more until the tab loads again.
- (void)tabDidUnload:(BRTab*)tab;
@end

@interface BRTab : NSObject

// Ad blocking on the current page (007): requests blocked, and every
// request the ad blocker matched or that went to a third party (at most a
// few thousand).
@property(nonatomic, readonly) NSUInteger adblockBlockedCount;
- (const std::vector<brouk::AdblockRequestInfo>&)adblockRequests;
// Starts the ad blocker's element picker in the page (007).
- (void)startElementPicker;

// The key icon of the password manager (008) and its click.
@property(nonatomic, readonly) brouk::PasswordIcon passwordIcon;
- (void)passwordKeyIconClicked;
// The tab is back in front: a save prompt that waited shows (008).
- (void)showWaitingPasswordPrompt;
// Closes the password drop-down under a field (008), e.g. when another
// tab is shown: it is a window of its own and would stay over the page.
- (void)hidePasswordMenu;

@property(nonatomic, readonly) brouk::TabId tabId;
@property(nonatomic, weak) id<BRTabDelegate> delegate;
// The tab as placed in the window: the page and, while dev tools are on
// and docked, the dock (006). Sized to the window's content area.
@property(nonatomic, readonly) NSView* tabView;
// The page: hosts the CEF browser view and the tab's overlays (dialogs,
// prompts). Inside `tabView`.
@property(nonatomic, readonly) NSView* containerView;

// Developer tools (006), on or off per tab. Turning them on opens the
// dock; turning them off (or closing the dock) closes it.
@property(nonatomic, readonly) BOOL devToolsOn;
- (void)setDevToolsOn:(BOOL)on;
// "Inspect": turns dev tools on and selects the element at `point` (page
// coordinates, as CEF reports them).
- (void)inspectElementAt:(NSPoint)point;
// Turns dev tools on and shows the console / starts picking an element.
- (void)showDevToolsConsole;
- (void)startDevToolsElementPicker;
// Turns dev tools on and shows the Utilities at `utility` ("" for the last
// one), with `text` as its input if given (027).
- (void)showDevToolsUtility:(NSString*)utility text:(nullable NSString*)text;
// A request rule changed something on the current page (006); shown on
// the dev tools toggle. Reset when a new page starts loading.
@property(nonatomic, readonly) BOOL rulesAffectedPage;
// The profile's rules changed: apply them to this tab's dock.
- (void)requestRulesChanged:(const brouk::RequestRuleSet&)rules;
// Sends changed settings to the page's renderer (JSON viewer, 006).
- (void)sendRendererConfigWithJsonViewer:(BOOL)jsonViewer;
// The shared dock position ("bottom", "right", "left", "window") and size.
- (void)setDockPosition:(NSString*)position size:(CGFloat)size;

@property(nonatomic, readonly, copy) NSString* title;
@property(nonatomic, readonly, copy) NSString* url;
@property(nonatomic, readonly, nullable) NSImage* favicon;
@property(nonatomic, readonly) BOOL isLoading;
@property(nonatomic, readonly) BOOL canGoBack;
@property(nonatomic, readonly) BOOL canGoForward;
// Close was requested (unload handlers may still be running).
@property(nonatomic, readonly) BOOL isClosing;
// A JavaScript dialog is waiting for the user in this tab.
@property(nonatomic, readonly) BOOL hasDialog;

// The page plays sound (estimated by the page script) / the tab is muted.
@property(nonatomic, readonly) BOOL isAudible;
@property(nonatomic, readonly) BOOL isMuted;
- (void)toggleMute;

// The page uses a camera, a microphone, or shares a screen or window.
@property(nonatomic, readonly) BOOL usesCamera;
@property(nonatomic, readonly) BOOL usesMicrophone;
@property(nonatomic, readonly) BOOL sharesScreen;
// The crash page is shown.
@property(nonatomic, readonly) BOOL hasCrashed;

// Task manager (020). A paused page is frozen (scripts, timers and media
// stop) until resumed, also while it is shown; a bar on the page says so.
// Loading a page resumes it.
@property(nonatomic, readonly) BOOL isPaused;
- (void)setPaused:(BOOL)paused;
// Unload: the browser closes and the tab keeps its title and address; it
// loads again when shown (like a restored tab, 015). Not for internal pages.
@property(nonatomic, readonly) BOOL canUnload;
- (void)unload;
// The process ID the renderer reported (0 if none), and the bytes of
// response bodies received while the task manager counted.
- (int)rendererPid;
- (std::int64_t)receivedBytes;

// Popups blocked on the current page (newest last).
@property(nonatomic, readonly) NSArray<NSString*>* blockedPopupURLs;
- (void)clearBlockedPopups;

// Find in page state, kept per tab as in Chrome.
@property(nonatomic) BOOL findBarVisible;
@property(nonatomic, copy) NSString* findText;
@property(nonatomic, readonly) int findCount;
@property(nonatomic, readonly) int findActiveMatch;
// What the user typed in the address bar but has not submitted yet; kept per
// tab like in Chrome.
@property(nonatomic, copy, nullable) NSString* pendingAddressText;
// The next page shown was typed in the address bar (history, 013).
@property(nonatomic) BOOL nextVisitTyped;
// The next page shown was opened from a bookmark (011).
@property(nonatomic) BOOL nextVisitBookmark;

// `profileId`: the profile the tab belongs to (005); its browser must be
// created in that profile's request context. It never changes: moving a tab
// to another profile opens a new tab there.
- (instancetype)initWithId:(brouk::TabId)tabId
                   profile:(const brouk::ProfileId&)profileId
                  delegate:(id<BRTabDelegate>)delegate;

@property(nonatomic, readonly) const brouk::ProfileId& profileId;

// Creates the browser in the container view and loads `url`.
- (void)createBrowserWithURL:(NSString*)url
              requestContext:(CefRefPtr<CefRequestContext>)requestContext;
// Session restore (015): shows `url` and `title` without a browser yet; the
// browser is created by createDeferredBrowser (when the tab is first shown).
- (void)deferBrowserWithURL:(NSString*)url
                      title:(NSString*)title
             requestContext:(CefRefPtr<CefRequestContext>)requestContext;
- (void)createDeferredBrowser;
// Shows an internal page (brouk://history…, 013) in this tab: a browser in
// the internal pages' context with its own client and bridge `handler`,
// never in the profile's context. Web addresses typed into such a tab open
// in a new web tab instead (the window controller replaces it).
- (void)createInternalPageWithURL:(NSString*)url
                            title:(NSString*)title
                             icon:(NSImage*)icon
                          handler:
                              (std::unique_ptr<
                                  CefMessageRouterBrowserSide::Handler>)handler
                   requestContext:(CefRefPtr<CefRequestContext>)requestContext;
@property(nonatomic, readonly) BOOL isInternalPage;
@property(nonatomic, readonly) BOOL hasDeferredBrowser;
// Whether a browser was ever created (the app counts open browsers).
@property(nonatomic, readonly) BOOL hasCreatedBrowser;

// The client to hand to CEF for a popup that this tab will host.
- (CefRefPtr<CefClient>)client;
// The tab hosts a popup a page opened blank: its first page is routed (010).
- (void)routeFirstNavigation;

- (CefRefPtr<CefBrowser>)browser;
- (void)loadURL:(NSString*)url;
- (void)goBack;
- (void)goForward;
- (void)reload;
- (void)reloadIgnoringCache;
// Reloads the page if it failed to load and nothing is loading (the
// profile's SSH tunnel just connected, 017).
- (void)reloadIfLoadFailed;
// Brouk's page for a proxy that cannot be reached (017), if shown, says
// the tunnel's state again (it changed).
- (void)refreshProxyError;
- (void)stopLoading;
- (void)focusContent;
// The window moved to another display (see window_screen.h).
- (void)screenChanged;

// Find in page; an empty text stops finding.
- (void)findText:(NSString*)text forward:(BOOL)forward findNext:(BOOL)findNext;
- (void)stopFinding;

// Zoom with Chrome's preset steps, remembered per site in the profile.
- (void)zoom:(cef_zoom_command_t)command;
// Chromium zoom level of the page (0 = 100 %).
- (double)zoomLevel;

- (void)print;
// Leaves HTML full screen (if the page is in it).
- (void)exitFullscreen;

// Starts closing: runs the page's beforeunload handler, which may cancel.
- (void)requestClose;
// Closes without asking the page (e.g. app shutdown after confirmation).
- (void)forceClose;

@end

NS_ASSUME_NONNULL_END
