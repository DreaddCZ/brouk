#import "platform/mac/browser_tab.h"

#import <Vision/Vision.h>

#import "platform/mac/adblock_blocked_view.h"
#import "platform/mac/bitwarden_dialogs.h"
#import "platform/mac/devtools_dock.h"
#import "platform/mac/password_menu.h"
#import "platform/mac/permission_prompt_view.h"
#import "platform/mac/sad_tab_view.h"
#import "platform/mac/screen_share_picker.h"
#import "platform/mac/tab_dialog_view.h"
#import "platform/mac/tab_strip_view.h"
#import "platform/mac/window_screen.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cef/devtools_call.h"
#include "cef/internal_page_client.h"
#include "core/address_input.h"
#include "include/cef_browser.h"
#include "include/wrapper/cef_helpers.h"

namespace {

NSString* ToNSString(const std::string& s) {
  return [[NSString alloc] initWithBytes:s.data()
                                  length:s.size()
                                encoding:NSUTF8StringEncoding]
             ?: @"";
}

NSString* StripFragment(NSString* url) {
  NSRange hash = [url rangeOfString:@"#"];
  return hash.location == NSNotFound ? url
                                     : [url substringToIndex:hash.location];
}

}  // namespace

@interface BRTab ()
- (void)handleBrowserCreated:(CefRefPtr<CefBrowser>)browser;
- (void)handleTitle:(NSString*)title;
- (void)handleAddress:(NSString*)url;
- (void)handleVisit:(const std::string&)url
              title:(const std::string&)title
         transition:(cef_transition_type_t)transition;
- (void)handleLoading:(BOOL)loading back:(BOOL)back forward:(BOOL)forward;
- (void)handleFavicon:(NSImage*)image;
- (void)handleFaviconPNG:(const std::vector<std::uint8_t>&)png
                 iconURL:(const std::string&)iconURL;
- (void)handleCloseReady;
- (void)handleBrowserClosed;
- (void)openDockInspecting:(NSPoint)point;
- (void)handlePopupBlocked:(NSString*)url;
- (void)handleAdblockRequest:(const brouk::AdblockRequestInfo&)info;
- (void)handlePageBlocked:(const brouk::AdblockRequestInfo&)info;
- (void)removeBlockedView;
- (void)handleAudible:(BOOL)audible;
- (void)handleMediaVideo:(BOOL)video audio:(BOOL)audio;
- (void)chooseDesktopSource:(brouk::TabClientDelegate::DesktopSourceDone)done;
- (void)showJsDialog:(const brouk::JsDialogRequest&)request
                done:(brouk::JsDialogDone)done;
- (void)dismissJsDialog;
- (void)showHttpAuthDialog:(const brouk::HttpAuthDialog&)dialog
                      done:(brouk::HttpAuthDone)done;
- (void)handleLeaveSiteCancelled;
- (void)handleRendererGone:(brouk::RendererGoneReason)reason
                 errorCode:(NSString*)errorCode;
- (void)handleProxyConnectionFailed:(const std::string&)url;
- (void)handleUnresponsive:(brouk::UnresponsiveDone)done;
- (void)handleResponsive;
- (void)handleFindResult:(int)count active:(int)active final:(BOOL)final;
- (void)showPermissionPrompt:(const brouk::PermissionRequest&)request
                        done:(brouk::PermissionDone)done;
- (void)dismissPermissionPrompt:(std::uint64_t)requestId;
- (void)askOpenExternalProtocol:(const brouk::ExternalProtocolRequest&)request
                           done:(brouk::ExternalProtocolDone)done;
- (void)showPasswordMenu:(const brouk::PasswordMenu&)menu
                    done:(brouk::PasswordMenuDone)done;
- (BOOL)handlePasswordMenuKey:(int)keyCode;
- (void)handlePasswordIcon:(brouk::PasswordIcon)icon;
@end

namespace brouk {

// Forwards TabClient callbacks (C++) to the BRTab (Objective-C). Holds the
// tab weakly: CEF may still call while the tab is being torn down.
class TabDelegateBridge : public TabClientDelegate {
 public:
  explicit TabDelegateBridge(BRTab* tab) : tab_(tab) {}

  void OnBrowserCreated(CefRefPtr<CefBrowser> browser) override {
    [tab_ handleBrowserCreated:browser];
  }
  void OnTitleChanged(const std::string& title) override {
    [tab_ handleTitle:ToNSString(title)];
  }
  void OnAddressChanged(const std::string& url) override {
    [tab_ handleAddress:ToNSString(url)];
  }
  void OnPageVisited(const std::string& url,
                     const std::string& title,
                     cef_transition_type_t transition) override {
    [tab_ handleVisit:url title:title transition:transition];
  }
  void OnLoadingStateChanged(bool is_loading,
                             bool can_go_back,
                             bool can_go_forward) override {
    [tab_ handleLoading:is_loading back:can_go_back forward:can_go_forward];
  }
  void OnFaviconChanged(const std::string& icon_url,
                        const std::vector<std::uint8_t>& png) override {
    NSImage* image = nil;
    if (!png.empty()) {
      NSData* data = [NSData dataWithBytes:png.data() length:png.size()];
      image = [[NSImage alloc] initWithData:data];
      // The PNG is at 2x; draw it at 16 pt.
      image.size = NSMakeSize(16, 16);
    }
    [tab_ handleFavicon:image];
    if (image) {
      [tab_ handleFaviconPNG:png iconURL:icon_url];
    }
  }
  std::optional<PopupHost> OnBeforePopup(const PopupRequest& request) override {
    BRTab* tab = tab_;
    if (!tab) {
      return std::nullopt;
    }
    return [tab.delegate tab:tab wantsPopup:request];
  }
  void OnPopupBlocked(const std::string& target_url) override {
    [tab_ handlePopupBlocked:ToNSString(target_url)];
  }
  void OnAdblockRequest(const AdblockRequestInfo& info) override {
    [tab_ handleAdblockRequest:info];
  }
  void OnPageBlocked(const AdblockRequestInfo& info) override {
    [tab_ handlePageBlocked:info];
  }
  void OnElementPicked(const std::string& url,
                       const std::string& selector) override {
    BRTab* tab = tab_;
    [tab.delegate tab:tab
        pickedElement:ToNSString(selector)
               onPage:ToNSString(url)];
  }
  void OnPopupAborted(int popup_id) override {
    BRTab* tab = tab_;
    [tab.delegate tab:tab popupAborted:popup_id];
  }
  void ShowJsDialog(const JsDialogRequest& request,
                    JsDialogDone done) override {
    [tab_ showJsDialog:request done:std::move(done)];
  }
  void DismissJsDialog() override { [tab_ dismissJsDialog]; }
  void OnLeaveSiteCancelled() override { [tab_ handleLeaveSiteCancelled]; }
  void OnRendererGone(RendererGoneReason reason,
                      const std::string& error_code) override {
    [tab_ handleRendererGone:reason errorCode:ToNSString(error_code)];
  }
  void OnProxyConnectionFailed(const std::string& url) override {
    [tab_ handleProxyConnectionFailed:url];
  }
  void OnRendererUnresponsive(UnresponsiveDone done) override {
    [tab_ handleUnresponsive:std::move(done)];
  }
  void OnRendererResponsive() override { [tab_ handleResponsive]; }
  void OpenUrl(const std::string& url, OpenDisposition disposition) override {
    BRTab* tab = tab_;
    [tab.delegate tab:tab openURL:ToNSString(url) disposition:disposition];
  }
  bool RouteFirstNavigation(const std::string& url) override {
    BRTab* tab = tab_;
    return tab && [tab.delegate tab:tab routeFirstNavigation:ToNSString(url)];
  }
  // Password manager (008).
  void ShowPasswordMenu(const PasswordMenu& menu,
                        PasswordMenuDone done) override {
    BRTab* tab = tab_;
    if (!tab) {
      done(-1);
      return;
    }
    [tab showPasswordMenu:menu done:std::move(done)];
  }
  void HidePasswordMenu() override { [tab_ hidePasswordMenu]; }
  bool HandlePasswordMenuKey(int windows_key_code) override {
    return [tab_ handlePasswordMenuKey:windows_key_code];
  }
  void ShowPasswordPrompt(const PasswordPrompt& prompt,
                          PasswordPromptDone done) override {
    BRTab* tab = tab_;
    id<BRTabDelegate> delegate = tab.delegate;
    if (!delegate) {
      done(PasswordPromptAnswer{});
      return;
    }
    [delegate tab:tab showPasswordPrompt:prompt done:std::move(done)];
  }
  void OnPasswordIconChanged(PasswordIcon icon) override {
    [tab_ handlePasswordIcon:icon];
  }
  void DecodeQrCodes(std::vector<std::uint8_t> png, QrDone done) override {
    NSData* data = [NSData dataWithBytes:png.data() length:png.size()];
    __block QrDone answer = std::move(done);
    // Off the main thread: Vision may take a moment on a large page.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      std::vector<std::string> texts;
      VNDetectBarcodesRequest* request = [[VNDetectBarcodesRequest alloc] init];
      request.symbologies = @[ VNBarcodeSymbologyQR ];
      VNImageRequestHandler* handler =
          [[VNImageRequestHandler alloc] initWithData:data options:@{}];
      if ([handler performRequests:@[ request ] error:nil]) {
        for (VNBarcodeObservation* code in request.results) {
          if (code.payloadStringValue.length > 0) {
            texts.emplace_back(code.payloadStringValue.UTF8String);
          }
        }
      }
      dispatch_async(dispatch_get_main_queue(), ^{
        answer(std::move(texts));
      });
    });
  }
  void ShowPasswordMessage(const std::string& title,
                           const std::string& text) override {
    NSWindow* window = tab_.tabView.window;
    NSAlert* alert = [[NSAlert alloc] init];
    alert.messageText = ToNSString(title);
    alert.informativeText = ToNSString(text);
    if (window) {
      [alert beginSheetModalForWindow:window completionHandler:nil];
    } else {
      [alert runModal];
    }
  }
  void AskBitwardenPassword(const BitwardenPasswordRequest& request,
                            BitwardenPasswordSubmit submit,
                            std::function<void()> cancelled) override {
    mac::AskBitwardenPassword(tab_.tabView.window, request, std::move(submit),
                              std::move(cancelled));
  }
  void ConfirmWithTouchId(const std::string& reason,
                          TouchIdDone done) override {
    mac::ConfirmWithTouchId(reason, std::move(done));
  }
  void ShowHttpAuthDialog(const HttpAuthDialog& dialog,
                          HttpAuthDone done) override {
    [tab_ showHttpAuthDialog:dialog done:std::move(done)];
  }
  void ShowAutofillPrompt(const AutofillPrompt& prompt,
                          AutofillPromptDone done) override {
    BRTab* tab = tab_;
    id<BRTabDelegate> delegate = tab.delegate;
    if (!delegate) {
      done(AutofillPromptAnswer{});
      return;
    }
    [delegate tab:tab showAutofillPrompt:prompt done:std::move(done)];
  }
  void OpenAutofillSettings() override {
    BRTab* tab = tab_;
    [tab.delegate tabOpenAutofillSettings:tab];
  }
  void OpenPasswordsPage() override {
    BRTab* tab = tab_;
    [tab.delegate tabOpenPasswordsPage:tab];
  }
  void CopyTextToClipboard(const std::string& text, bool secret) override {
    NSPasteboard* pasteboard = NSPasteboard.generalPasteboard;
    [pasteboard clearContents];
    [pasteboard setString:ToNSString(text) forType:NSPasteboardTypeString];
    if (secret) {
      // Clipboard history programs leave out what carries this type
      // (nspasteboard.org).
      [pasteboard setString:@"" forType:@"org.nspasteboard.ConcealedType"];
    }
  }
  void CopyImageToClipboard(const std::vector<std::uint8_t>& png) override {
    NSData* data = [NSData dataWithBytes:png.data() length:png.size()];
    NSPasteboard* pasteboard = NSPasteboard.generalPasteboard;
    [pasteboard clearContents];
    [pasteboard setData:data forType:NSPasteboardTypePNG];
  }
  SearchEngine CurrentSearchEngine() override {
    id<BRTabDelegate> delegate = tab_.delegate;
    // A C++ value from a message to nil is not constructed: check first.
    return delegate
               ? [delegate searchEngine]
               : SearchEngine{"Google", std::string(kDefaultSearchTemplate)};
  }
  void InspectElement(int x, int y) override {
    [tab_ inspectElementAt:NSMakePoint(x, y)];
  }
  void ShowUtility(const std::string& utility,
                   const std::string& text) override {
    [tab_ showDevToolsUtility:@(utility.c_str()) text:@(text.c_str()) ?: @""];
  }
  bool AskWhereToSaveDownloads() override {
    return [tab_.delegate askWhereToSaveDownloads];
  }
  DownloadTarget ReserveDownloadPath(const std::string& suggested) override {
    BRTab* tab = tab_;
    id<BRTabDelegate> delegate = tab.delegate;
    return delegate ? [delegate tab:tab reserveDownloadPath:suggested]
                    : DownloadTarget{};
  }
  void ReleaseDownloadPath(const std::string& path) override {
    BRTab* tab = tab_;
    [tab.delegate tab:tab releaseDownloadPath:path];
  }
  void ShowPermissionPrompt(const PermissionRequest& request,
                            PermissionDone done) override {
    [tab_ showPermissionPrompt:request done:std::move(done)];
  }
  void DismissPermissionPrompt(std::uint64_t id) override {
    [tab_ dismissPermissionPrompt:id];
  }
  void AskOpenExternalProtocol(const ExternalProtocolRequest& request,
                               ExternalProtocolDone done) override {
    [tab_ askOpenExternalProtocol:request done:std::move(done)];
  }
  void OpenExternalUrl(const std::string& url) override {
    NSURL* nsurl = [NSURL URLWithString:ToNSString(url)];
    if (nsurl) {
      [NSWorkspace.sharedWorkspace openURL:nsurl];
    }
  }
  void OnFullscreenModeChanged(bool fullscreen) override {
    BRTab* tab = tab_;
    [tab.delegate tab:tab fullscreenChanged:fullscreen];
  }
  void OnAudibleChanged(bool audible) override { [tab_ handleAudible:audible]; }
  void OnMediaAccessChanged(bool video, bool audio) override {
    [tab_ handleMediaVideo:video audio:audio];
  }
  void ChooseDesktopSource(DesktopSourceDone done) override {
    [tab_ chooseDesktopSource:std::move(done)];
  }
  void OnFindResult(int count, int active, bool final_update) override {
    [tab_ handleFindResult:count active:active final:final_update];
  }
  void OnCloseReady() override { [tab_ handleCloseReady]; }
  void OnBrowserClosed() override { [tab_ handleBrowserClosed]; }
  // Shortcuts act on key-down only; CEF also reports char and key-up events.
  bool OnUnhandledKeyEvent(const CefKeyEvent& event,
                           CefEventHandle os_event) override {
    BRTab* tab = tab_;
    NSEvent* ns_event = (__bridge NSEvent*)os_event;
    return IsKeyDown(event, ns_event) && [tab.delegate tab:tab
                                             handleUnhandledKeyEvent:ns_event];
  }
  bool KeepsFocusOnNavigation() override {
    BRTab* tab = tab_;
    return [tab.delegate tabKeepsFocusOnNavigation:tab];
  }

 private:
  static bool IsKeyDown(const CefKeyEvent& event, NSEvent* os_event) {
    return os_event && event.type == KEYEVENT_RAWKEYDOWN &&
           os_event.type == NSEventTypeKeyDown;
  }

  __weak BRTab* tab_;
};

// Forwards an internal page's client (brouk://history…, 013) to the BRTab.
class TabInternalPageBridge : public InternalPageDelegate {
 public:
  explicit TabInternalPageBridge(BRTab* tab) : tab_(tab) {}

  void OnBrowserCreated(CefRefPtr<CefBrowser> browser) override {
    [tab_ handleBrowserCreated:browser];
  }
  void OnCloseReady() override { [tab_ handleCloseReady]; }
  void OnBrowserClosed() override { [tab_ handleBrowserClosed]; }
  void OnTitleChanged(const std::string& title) override {
    [tab_ handleTitle:ToNSString(title)];
  }
  bool OnUnhandledKeyEvent(const CefKeyEvent& event,
                           CefEventHandle os_event) override {
    BRTab* tab = tab_;
    NSEvent* ns_event = (__bridge NSEvent*)os_event;
    return ns_event && event.type == KEYEVENT_RAWKEYDOWN &&
           ns_event.type == NSEventTypeKeyDown &&
           [tab.delegate tab:tab handleUnhandledKeyEvent:ns_event];
  }
  void OnInspectElement(int x, int y) override {
    [tab_ openDockInspecting:NSMakePoint(x, y)];
  }

 private:
  __weak BRTab* tab_;
};

}  // namespace brouk

// Calls `layoutHandler` whenever its size changes (window resizes).
@interface BRTabOuterView : NSView
@property(nonatomic, copy, nullable) void (^layoutHandler)(void);
@end

@implementation BRTabOuterView
- (void)resizeSubviewsWithOldSize:(NSSize)oldSize {
  if (_layoutHandler) {
    _layoutHandler();
  } else {
    [super resizeSubviewsWithOldSize:oldSize];
  }
}
@end

// The line between page and dock; dragging it resizes the dock.
@interface BRDockDivider : NSView
@property(nonatomic) BOOL vertical;  // A vertical line (dock left or right).
@property(nonatomic, copy, nullable) void (^dragged)(CGFloat delta);
@property(nonatomic, copy, nullable) void (^finished)(void);
@end

@implementation BRDockDivider
- (void)drawRect:(NSRect)dirtyRect {
  [NSColor.separatorColor setFill];
  NSRectFill(self.bounds);
}
- (void)resetCursorRects {
  [self addCursorRect:self.bounds
               cursor:_vertical ? NSCursor.resizeLeftRightCursor
                                : NSCursor.resizeUpDownCursor];
}
- (void)mouseDown:(NSEvent*)event {
  NSPoint last = [self.superview convertPoint:event.locationInWindow
                                     fromView:nil];
  while (true) {
    NSEvent* next =
        [self.window nextEventMatchingMask:NSEventMaskLeftMouseDragged |
                                           NSEventMaskLeftMouseUp];
    if (next.type == NSEventTypeLeftMouseUp) {
      break;
    }
    NSPoint p = [self.superview convertPoint:next.locationInWindow
                                    fromView:nil];
    if (_dragged) {
      _dragged(_vertical ? p.x - last.x : p.y - last.y);
    }
    last = p;
  }
  if (_finished) {
    _finished();
  }
}
@end

@interface BRTab () <BRDevToolsDockDelegate, NSWindowDelegate>
@end

@implementation BRTab {
  brouk::ProfileId _profileId;
  // History (013): the page recorded last, to drop it if it turns out to
  // have forwarded to the next one.
  std::string _lastVisitURL;
  brouk::VisitTransition _lastVisitKind;
  // Developer tools (006).
  BRDevToolsDock* _dock;
  BRDockDivider* _divider;
  NSWindow* _dockWindow;  // While undocked.
  NSString* _dockPosition;
  CGFloat _dockSize;
  BOOL _devToolsWhenCreated;
  NSPoint _inspectWhenCreated;
  std::unique_ptr<brouk::TabDelegateBridge> _bridge;
  // An internal page (013): its client instead of the web client.
  std::unique_ptr<brouk::TabInternalPageBridge> _internalBridge;
  CefRefPtr<brouk::InternalPageClient> _internalClient;
  CefRefPtr<brouk::TabClient> _client;
  CefRefPtr<CefBrowser> _browser;
  // Set when closing was requested before the browser existed.
  BOOL _closeWhenCreated;
  // Session restore (015): a tab shown with its page's title, whose browser
  // is created when the tab is first shown.
  BOOL _deferred;
  CefRefPtr<CefRequestContext> _deferredContext;
  BRTabDialogView* _dialog;
  BRTabDialogView* _authDialog;  // A site's sign-in (HTTP authentication).
  BRTabDialogView* _unresponsiveDialog;
  // An unresponsive report that arrived while a modal panel (e.g. the print
  // dialog, which blocks the page) was up; shown once the panel is gone.
  std::optional<brouk::UnresponsiveDone> _pendingUnresponsive;
  NSTimer* _pendingUnresponsiveTimer;
  NSDate* _modalPanelLastSeen;
  // Waiting for the screen sharing picker. Holds CEF objects, so it is
  // dropped when the browser closes.
  std::optional<brouk::TabClientDelegate::DesktopSourceDone>
      _pendingDesktopSource;
  BRTabDialogView* _externalProtocolDialog;
  BRSadTabView* _sadTab;
  // Brouk's page for a proxy that cannot be reached (017), and the URL it
  // is shown for.
  BRSadTabView* _proxyError;
  std::string _proxyErrorURL;
  BRAdblockBlockedView* _blockedView;
  std::vector<brouk::AdblockRequestInfo> _adblockRequests;
  BOOL _clientDetached;
  NSMutableArray<NSString*>* _blockedPopupURLs;
  // Permission prompts of this tab; the first one is shown.
  NSMutableArray<BRPermissionPromptView*>* _permissionPrompts;
  BRPasswordMenu* _passwordMenu;  // Created on first use (008).
  // Task manager (020): the browser is closing for Unload, in this
  // context; the page asked to share a screen; the paused page's bar.
  BOOL _unloading;
  CefRefPtr<CefRequestContext> _unloadContext;
  BOOL _screenRequested;
  NSView* _pausedBar;
  // The page as it was when paused, shown in its place: Chromium would wake
  // a frozen page that is shown, so its view stays hidden while paused.
  NSImageView* _pausedSnapshot;
}

- (instancetype)initWithId:(brouk::TabId)tabId
                   profile:(const brouk::ProfileId&)profileId
                  delegate:(id<BRTabDelegate>)delegate {
  if ((self = [super init])) {
    _tabId = tabId;
    _profileId = profileId;
    _delegate = delegate;
    _title = @"";
    _url = @"";
    _findText = @"";
    _permissionPrompts = [NSMutableArray array];
    _blockedPopupURLs = [NSMutableArray array];
    BRTabOuterView* outer = [[BRTabOuterView alloc] initWithFrame:NSZeroRect];
    outer.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    __weak BRTab* weakSelf = self;
    outer.layoutHandler = ^{
      [weakSelf layoutTabView];
    };
    _tabView = outer;
    _containerView = [[NSView alloc] initWithFrame:NSZeroRect];
    _containerView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [_tabView addSubview:_containerView];
    _dockPosition = @"bottom";
    _dockSize = 320;
    _inspectWhenCreated = NSMakePoint(static_cast<CGFloat>(NSNotFound),
                                      static_cast<CGFloat>(NSNotFound));
    _bridge = std::make_unique<brouk::TabDelegateBridge>(self);
    [self makeClient];
  }
  return self;
}

// The web client; again after Unload, as the old one is detached.
- (void)makeClient {
  id<BRTabDelegate> delegate = _delegate;
  _client = new brouk::TabClient(_bridge.get());
  _clientDetached = NO;
  // Ad blocking (007) for the tab's requests; internal pages have none.
  if (const brouk::AdblockService* adblock = [delegate adblockService]) {
    _client->SetAdblock(adblock, _profileId);
  }
  // The password manager (008) for the tab's login forms.
  _client->SetPasswords([delegate passwordManager], _profileId);
  // Form autofill (009), the same data in every profile.
  _client->SetAutofill([delegate autofillManager]);
  // Downloads (014) go to the app's list.
  _client->SetDownloads([delegate downloadService], _profileId);
  // Saved proxy sign-ins (017).
  if (delegate) {
    _client->SetProxyLogins([delegate proxyLoginService], _profileId);
  }
}

- (void)dealloc {
  // Normally detached in handleBrowserClosed. A tab whose browser never
  // existed (aborted popup) is freed while CEF runs; after CefShutdown the
  // client must not be touched (no CEF UI thread any more).
  if (_client && !_clientDetached) {
    _client->DetachDelegate();
  }
  if (_internalClient) {
    _internalClient->DetachDelegate();
  }
}

- (const brouk::ProfileId&)profileId {
  return _profileId;
}

- (CefRefPtr<CefClient>)client {
  return _client;  // Null once the browser has closed.
}

- (void)routeFirstNavigation {
  if (_client) {
    _client->RouteFirstNavigation();
  }
}

- (CefRefPtr<CefBrowser>)browser {
  return _browser;
}

- (void)createBrowserWithURL:(NSString*)url
              requestContext:(CefRefPtr<CefRequestContext>)requestContext {
  CEF_REQUIRE_UI_THREAD();
  NSRect bounds = _containerView.bounds;
  CefWindowInfo windowInfo;
  windowInfo.SetAsChild((__bridge void*)_containerView,
                        CefRect(0, 0, static_cast<int>(bounds.size.width),
                                static_cast<int>(bounds.size.height)));
  windowInfo.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  CefBrowserSettings settings;
  _url = [url copy];
  CefBrowserHost::CreateBrowser(windowInfo, _client, url.UTF8String, settings,
                                nullptr, requestContext);
}

- (void)createInternalPageWithURL:(NSString*)url
                            title:(NSString*)title
                             icon:(NSImage*)icon
                          handler:
                              (std::unique_ptr<
                                  CefMessageRouterBrowserSide::Handler>)handler
                   requestContext:(CefRefPtr<CefRequestContext>)requestContext {
  CEF_REQUIRE_UI_THREAD();
  // The web client is not used: detach it so it never calls back.
  if (_client && !_clientDetached) {
    _client->DetachDelegate();
    _clientDetached = YES;
  }
  _client = nullptr;
  _internalBridge = std::make_unique<brouk::TabInternalPageBridge>(self);
  _internalClient =
      new brouk::InternalPageClient(_internalBridge.get(), std::move(handler));
  _isInternalPage = YES;
  _url = [url copy];
  _title = [title copy];
  _favicon = icon;
  NSRect bounds = _containerView.bounds;
  CefWindowInfo windowInfo;
  windowInfo.SetAsChild((__bridge void*)_containerView,
                        CefRect(0, 0, static_cast<int>(bounds.size.width),
                                static_cast<int>(bounds.size.height)));
  windowInfo.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
  CefBrowserSettings settings;
  CefBrowserHost::CreateBrowser(windowInfo, _internalClient, url.UTF8String,
                                settings, nullptr, requestContext);
}

- (void)deferBrowserWithURL:(NSString*)url
                      title:(NSString*)title
             requestContext:(CefRefPtr<CefRequestContext>)requestContext {
  _url = [url copy];
  _title = [title copy];
  _deferred = YES;
  _deferredContext = requestContext;
}

- (BOOL)hasDeferredBrowser {
  return _deferred;
}

- (void)createDeferredBrowser {
  if (!_deferred) {
    return;
  }
  _deferred = NO;
  CefRefPtr<CefRequestContext> context = std::move(_deferredContext);
  [self createBrowserWithURL:_url requestContext:context];
}

// A deferred tab has no browser to close: it is gone at once (after this
// call returns, like a real close). Its client is released now, while CEF
// runs, as handleBrowserClosed does for tabs with a browser: the tab itself
// may be freed only after CefShutdown, when the client must not be touched.
- (void)closeDeferred {
  _deferred = NO;
  _deferredContext = nullptr;
  if (_client && !_clientDetached) {
    _client->DetachDelegate();
  }
  _clientDetached = YES;
  _client = nullptr;
  __weak BRTab* weakSelf = self;
  dispatch_async(dispatch_get_main_queue(), ^{
    BRTab* tab = weakSelf;
    [tab.delegate tabCloseReady:tab];
    [tab.delegate tabDidClose:tab];
  });
}

- (void)loadURL:(NSString*)url {
  [self removeBlockedView];
  [self setPaused:NO];
  if (_deferred) {
    _url = [url copy];
    [self createDeferredBrowser];
    return;
  }
  _url = [url copy];
  if (_browser) {
    _browser->GetMainFrame()->LoadURL(url.UTF8String);
  }
}

- (void)goBack {
  [self setPaused:NO];
  if (_browser) {
    _browser->GoBack();
  }
}

- (void)goForward {
  [self setPaused:NO];
  if (_browser) {
    _browser->GoForward();
  }
}

- (void)reload {
  [self setPaused:NO];
  if (_browser) {
    _browser->Reload();
  }
}

- (void)reloadIfLoadFailed {
  if (_browser && _client && _client->main_load_failed() &&
      !_browser->IsLoading()) {
    _browser->Reload();
  }
}

- (void)reloadIgnoringCache {
  [self setPaused:NO];
  if (_browser) {
    _browser->ReloadIgnoreCache();
  }
}

- (void)stopLoading {
  if (_browser) {
    _browser->StopLoad();
  }
}

- (BOOL)hasDialog {
  return (_dialog != nil && _dialog.superview != nil) ||
         (_authDialog != nil && _authDialog.superview != nil);
}

- (void)screenChanged {
  brouk::mac::NotifyScreenChanged(_browser);
  [_dock screenChanged];
}

- (void)focusContent {
  if ([self hasDialog]) {
    [(_dialog.superview ? _dialog : _authDialog) focus];
    return;
  }
  if (_browser) {
    _browser->GetHost()->SetFocus(true);
  }
}

- (void)findText:(NSString*)text forward:(BOOL)forward findNext:(BOOL)findNext {
  _findText = [text copy];
  if (!_browser) {
    return;
  }
  if (text.length == 0) {
    [self stopFinding];
    return;
  }
  _browser->GetHost()->Find(text.UTF8String, forward, /*matchCase=*/false,
                            findNext);
}

- (void)stopFinding {
  _findCount = 0;
  _findActiveMatch = 0;
  if (_browser) {
    _browser->GetHost()->StopFinding(/*clearSelection=*/true);
  }
}

- (void)handleFindResult:(int)count active:(int)active final:(BOOL)final {
  _findCount = count;
  _findActiveMatch = active;
  [_delegate tabDidChangeState:self];
}

- (void)zoom:(cef_zoom_command_t)command {
  if (_browser && _browser->GetHost()->CanZoom(command)) {
    _browser->GetHost()->Zoom(command);
    [_delegate tabDidChangeState:self];
  }
}

- (void)print {
  if (_browser) {
    _browser->GetHost()->Print();
  }
}

- (void)exitFullscreen {
  if (_browser && _browser->GetHost()->IsFullscreen()) {
    _browser->GetHost()->ExitFullscreen(/*will_cause_resize=*/true);
  }
}

- (double)zoomLevel {
  return _browser ? _browser->GetHost()->GetZoomLevel() : 0.0;
}

- (void)requestClose {
  _isClosing = YES;
  if (_unloading) {
    return;  // Closing already; handleBrowserClosed finishes the close.
  }
  if (_deferred) {
    [self closeDeferred];
  } else if (_browser) {
    _browser->GetHost()->CloseBrowser(false);
  } else {
    _closeWhenCreated = YES;
  }
}

- (void)forceClose {
  _isClosing = YES;
  if (_unloading) {
    return;  // Closing already; handleBrowserClosed finishes the close.
  }
  if (_deferred) {
    [self closeDeferred];
  } else if (_browser) {
    _browser->GetHost()->CloseBrowser(true);
  } else {
    _closeWhenCreated = YES;
  }
}

#pragma mark - Events from TabClient

- (void)handleBrowserCreated:(CefRefPtr<CefBrowser>)browser {
  _browser = browser;
  _hasCreatedBrowser = YES;
  [_delegate tabDidCreateBrowser:self];
  // Let the browser view follow the container's size (window resizes).
  NSView* browserView = (__bridge NSView*)browser->GetHost()->GetWindowHandle();
  browserView.frame = _containerView.bounds;
  browserView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
  if (_closeWhenCreated) {
    _browser->GetHost()->CloseBrowser(true);
  } else if (_devToolsWhenCreated) {
    // Dev tools were switched on (or inherited from the opener, 006)
    // before the page existed.
    _devToolsWhenCreated = NO;
    [self openDockInspecting:_inspectWhenCreated];
  }
  [_delegate tabDidChangeState:self];
}

- (void)handleTitle:(NSString*)title {
  _title = [title copy];
  [_delegate tabDidChangeState:self];
  if (_url.length && !_isInternalPage) {
    [_delegate tab:self titleChanged:_title forURL:_url];
  }
}

// For history (013): how the visit started. The address bar marks its
// navigations (CEF has no "typed" transition of its own).
- (void)handleVisit:(const std::string&)url
              title:(const std::string&)title
         transition:(cef_transition_type_t)transition {
  [self removeBlockedView];  // Another page is shown.
  brouk::VisitTransition kind = brouk::VisitTransition::kOther;
  int source = transition & TT_SOURCE_MASK;
  if (_nextVisitTyped) {
    kind = brouk::VisitTransition::kTyped;
  } else if (_nextVisitBookmark) {
    kind = brouk::VisitTransition::kBookmark;
  } else if (source == TT_RELOAD) {
    kind = brouk::VisitTransition::kReload;
  } else if (source == TT_AUTO_BOOKMARK) {
    kind = brouk::VisitTransition::kBookmark;
  } else if (source == TT_LINK || source == TT_FORM_SUBMIT) {
    kind = brouk::VisitTransition::kLink;
  }
  _nextVisitTyped = NO;
  _nextVisitBookmark = NO;
  // A page that forwarded here by itself (meta refresh, script) is not kept:
  // only the end of a redirect chain is (013). The chain keeps how it
  // started (typed, link…).
  if ((transition & TT_CLIENT_REDIRECT_FLAG) && !_lastVisitURL.empty() &&
      _lastVisitURL != url) {
    [_delegate tab:self visitRedirectedFrom:_lastVisitURL];
    kind = _lastVisitKind;
  }
  _lastVisitURL = url;
  _lastVisitKind = kind;
  [_delegate tab:self visitedURL:url title:title transition:kind];
}

- (void)handleAddress:(NSString*)url {
  // Like Chrome, the list of blocked popups belongs to the page shown.
  if (![StripFragment(url) isEqualToString:StripFragment(_url)]) {
    [_blockedPopupURLs removeAllObjects];
  }
  _url = [url copy];
  [_delegate tabDidChangeState:self];
}

#pragma mark - External protocols

// Chrome's "Open <app>?" question. Links to schemes no app handles do
// nothing, as in Chrome.
- (void)askOpenExternalProtocol:(const brouk::ExternalProtocolRequest&)request
                           done:(brouk::ExternalProtocolDone)done {
  NSURL* url = [NSURL URLWithString:ToNSString(request.url)];
  NSURL* app =
      url ? [NSWorkspace.sharedWorkspace URLForApplicationToOpenURL:url] : nil;
  if (!app) {
    done(false, false);
    return;
  }
  NSString* appName = [[NSFileManager.defaultManager displayNameAtPath:app.path]
      stringByDeletingPathExtension];
  NSString* origin = ToNSString(request.origin);
  NSString* message =
      origin.length
          ? [NSString
                stringWithFormat:@"%@ wants to open this application.", origin]
          : @"A link wants to open this application.";
  NSString* checkbox =
      request.can_remember
          ? [NSString stringWithFormat:@"Always allow %@ to open %@: links "
                                       @"in the associated app",
                                       origin, ToNSString(request.scheme)]
          : nil;
  __block brouk::ExternalProtocolDone answer = std::move(done);
  [_externalProtocolDialog dismiss];
  _externalProtocolDialog = [[BRTabDialogView alloc]
      initWithTitle:[NSString stringWithFormat:@"Open %@?", appName]
            message:message
            okTitle:[NSString stringWithFormat:@"Open %@", appName]
        cancelTitle:@"Cancel"
         promptText:nil
      checkboxTitle:checkbox
         completion:^(BOOL ok, NSString*, BOOL always) {
           answer(ok, ok && always);
         }];
  _externalProtocolDialog.frame = _containerView.bounds;
  [_containerView addSubview:_externalProtocolDialog];
  if (!_tabView.isHiddenOrHasHiddenAncestor) {
    [_externalProtocolDialog focus];
  }
}

#pragma mark - Permission prompts

- (void)showPermissionPrompt:(const brouk::PermissionRequest&)request
                        done:(brouk::PermissionDone)done {
  __weak BRTab* weakSelf = self;
  BRPermissionPromptView* prompt = [[BRPermissionPromptView alloc]
      initWithRequest:request
                 done:[weakSelf, answer = std::move(done)](
                          brouk::PermissionChoice choice) {
                   answer(choice);
                   [weakSelf showNextPermissionPrompt];
                 }];
  [_permissionPrompts addObject:prompt];
  if (_permissionPrompts.count == 1) {
    [self layOutPermissionPrompt:prompt];
  }
}

// Places a prompt under the address bar, at the top left of the page.
- (void)layOutPermissionPrompt:(BRPermissionPromptView*)prompt {
  NSRect b = _containerView.bounds;
  NSRect f = prompt.frame;
  f.origin = NSMakePoint(100, b.size.height - f.size.height - 6);
  prompt.frame = f;
  prompt.autoresizingMask = NSViewMinYMargin | NSViewMaxXMargin;
  [_containerView addSubview:prompt];
}

- (void)showNextPermissionPrompt {
  NSIndexSet* gone =
      [_permissionPrompts indexesOfObjectsPassingTest:^BOOL(
                              BRPermissionPromptView* p, NSUInteger, BOOL*) {
        return p.superview == nil;
      }];
  [_permissionPrompts removeObjectsAtIndexes:gone];
  BRPermissionPromptView* next = _permissionPrompts.firstObject;
  if (next && !next.superview) {
    [self layOutPermissionPrompt:next];
  }
}

- (void)dismissPermissionPrompt:(std::uint64_t)requestId {
  for (BRPermissionPromptView* prompt in [_permissionPrompts copy]) {
    if (prompt.requestId == requestId) {
      [prompt dismiss];
    }
  }
  [self showNextPermissionPrompt];
}

- (void)handleRendererGone:(brouk::RendererGoneReason)reason
                 errorCode:(NSString*)errorCode {
  [self dismissJsDialog];
  _isPaused = NO;  // The new page starts running.
  [self removePausedViews];
  _usesCamera = NO;
  _usesMicrophone = NO;
  _sharesScreen = NO;
  [self handleResponsive];
  [_sadTab removeFromSuperview];
  NSString* message =
      reason == brouk::RendererGoneReason::kOutOfMemory
          ? @"The page ran out of memory while displaying this webpage."
          : @"Something went wrong while displaying this webpage.";
  __weak BRTab* weakSelf = self;
  _sadTab = [[BRSadTabView alloc] initWithMessage:message
                                        errorCode:errorCode
                                           reload:^{
                                             [weakSelf reload];
                                           }];
  _sadTab.frame = _containerView.bounds;
  [_containerView addSubview:_sadTab];
  _isLoading = NO;
  [_delegate tabDidChangeState:self];
}

// Main thread. The page could not load because the profile's proxy or SSH
// tunnel cannot be reached (017): Brouk's page over Chromium's, which says
// which proxy and offers Try Again, and for a tunnel Connect and Show Log.
- (void)handleProxyConnectionFailed:(const std::string&)url {
  id<BRTabDelegate> delegate = _delegate;
  // A C++ value from a message to nil is not constructed: check first.
  std::optional<brouk::ProxyErrorPage> page =
      delegate ? [delegate tab:self proxyErrorPageForURL:url] : std::nullopt;
  [_proxyError removeFromSuperview];
  _proxyError = nil;
  if (!page) {
    return;
  }
  _proxyErrorURL = url;
  __weak BRTab* weakSelf = self;
  NSMutableArray<NSString*>* titles =
      [NSMutableArray arrayWithObject:@"Try Again"];
  NSMutableArray<void (^)(void)>* actions = [NSMutableArray arrayWithObject:^{
    [weakSelf reload];
  }];
  if (page->tunnel) {
    [titles addObjectsFromArray:@[ @"Connect", @"Show Log" ]];
    [actions addObject:^{
      BRTab* tab = weakSelf;
      [tab.delegate tab:tab chooseTunnelAction:BRTunnelActionConnect];
    }];
    [actions addObject:^{
      BRTab* tab = weakSelf;
      [tab.delegate tab:tab chooseTunnelAction:BRTunnelActionShowLog];
    }];
  }
  _proxyError = [[BRSadTabView alloc] initWithTitle:ToNSString(page->title)
                                            message:ToNSString(page->message)
                                          errorCode:@""
                                             symbol:@"network.slash"
                                       buttonTitles:titles
                                            actions:actions
                                 accessibilityLabel:ToNSString(page->title)];
  _proxyError.frame = _containerView.bounds;
  [_containerView addSubview:_proxyError];
}

- (void)refreshProxyError {
  if (_proxyError) {
    [self handleProxyConnectionFailed:std::string(_proxyErrorURL)];
  }
}

// Main thread. True while a modal panel or sheet is up. The print dialog
// keeps the page busy until it closes, so the page then looks unresponsive;
// Chrome does not ask about it, and our question could not be answered
// anyway (it sits behind the panel).
- (BOOL)isBehindModalPanel {
  return NSApp.modalWindow != nil || _tabView.window.attachedSheet != nil;
}

- (void)cancelPendingUnresponsive {
  [_pendingUnresponsiveTimer invalidate];
  _pendingUnresponsiveTimer = nil;
  _pendingUnresponsive.reset();
}

// Main thread. Called by a timer while an unresponsive report waits for a
// modal panel to close.
- (void)checkPendingUnresponsive {
  if (!_pendingUnresponsive) {
    return;
  }
  if ([self isBehindModalPanel]) {
    _modalPanelLastSeen = [NSDate date];
    return;
  }
  // The page needs a moment after the panel closes to answer again.
  if (-_modalPanelLastSeen.timeIntervalSinceNow < 2) {
    return;
  }
  brouk::UnresponsiveDone done = std::move(*_pendingUnresponsive);
  [self cancelPendingUnresponsive];
  [self handleUnresponsive:std::move(done)];
}

// Chrome's "Page unresponsive" question, shown over the tab.
- (void)handleUnresponsive:(brouk::UnresponsiveDone)done {
  CEF_REQUIRE_UI_THREAD();
  [_unresponsiveDialog dismiss];
  _unresponsiveDialog = nil;
  if ([self isBehindModalPanel]) {
    // Ask only if the page is still unresponsive after the panel closes
    // (handleResponsive cancels it). The timer also runs in the modal run
    // loop mode, but does nothing until the panel is gone.
    [self cancelPendingUnresponsive];
    _pendingUnresponsive = std::move(done);
    _modalPanelLastSeen = [NSDate date];
    __weak BRTab* weakSelf = self;
    _pendingUnresponsiveTimer =
        [NSTimer timerWithTimeInterval:0.5
                               repeats:YES
                                 block:^(NSTimer*) {
                                   [weakSelf checkPendingUnresponsive];
                                 }];
    [NSRunLoop.mainRunLoop addTimer:_pendingUnresponsiveTimer
                            forMode:NSRunLoopCommonModes];
    return;
  }
  NSString* name = _title.length ? _title : _url;
  __block brouk::UnresponsiveDone answer = std::move(done);
  __weak BRTab* weakSelf = self;
  _unresponsiveDialog = [[BRTabDialogView alloc]
      initWithTitle:@"Page unresponsive"
            message:[NSString stringWithFormat:
                                  @"“%@” is not responding. You can wait "
                                  @"for it to become responsive or exit "
                                  @"the page.",
                                  name]
            okTitle:@"Wait"
        cancelTitle:@"Exit page"
         promptText:nil
      checkboxTitle:nil
         completion:^(BOOL ok, NSString*, BOOL) {
           BRTab* strongSelf = weakSelf;
           if (strongSelf) {
             strongSelf->_unresponsiveDialog = nil;
           }
           answer(/*exit_page=*/!ok);
         }];
  _unresponsiveDialog.frame = _containerView.bounds;
  [_containerView addSubview:_unresponsiveDialog];
  if (!_tabView.isHiddenOrHasHiddenAncestor) {
    [_unresponsiveDialog focus];
  }
}

- (void)handleResponsive {
  CEF_REQUIRE_UI_THREAD();
  [self cancelPendingUnresponsive];
  [_unresponsiveDialog dismiss];
  _unresponsiveDialog = nil;
}

- (void)handleLoading:(BOOL)loading back:(BOOL)back forward:(BOOL)forward {
  if (loading && !_isLoading && _rulesAffectedPage) {
    // A new page: the rule indicator starts over.
    _rulesAffectedPage = NO;
    [_delegate tabDevToolsChanged:self];
  }
  if (loading && _sadTab) {
    // A new load (e.g. Reload) replaces the crash page.
    [_sadTab removeFromSuperview];
    _sadTab = nil;
  }
  if (!loading && _proxyError && !(_client && _client->proxy_failed())) {
    // A page loaded, or failed for another reason.
    [_proxyError removeFromSuperview];
    _proxyError = nil;
  }
  _isLoading = loading;
  _canGoBack = back;
  _canGoForward = forward;
  if (!loading && _title.length == 0) {
    _title = _url;
  }
  // A new tab page starts at 100 %: Chromium keeps one zoom for every
  // about:blank page, so zooming one new tab zoomed all later ones.
  if (!loading && _browser &&
      (_url.length == 0 || [_url isEqualToString:@"about:blank"]) &&
      _browser->GetHost()->GetZoomLevel() != 0.0) {
    _browser->GetHost()->SetZoomLevel(0.0);
  }
  [_delegate tabDidChangeState:self];
}

- (void)handleFavicon:(NSImage*)image {
  _favicon = image;
  [_delegate tabDidChangeState:self];
}

// For history (013): the icon belongs to the page shown now.
- (void)handleFaviconPNG:(const std::vector<std::uint8_t>&)png
                 iconURL:(const std::string&)iconURL {
  if (_url.length && !_isInternalPage) {
    [_delegate tab:self favicon:png iconURL:iconURL forURL:_url];
  }
}

- (void)showJsDialog:(const brouk::JsDialogRequest&)request
                done:(brouk::JsDialogDone)done {
  [_dialog dismiss];
  _dialog = [BRTabDialogView dialogForRequest:request done:std::move(done)];
  _dialog.frame = _containerView.bounds;
  [_containerView addSubview:_dialog];
  // Only take focus if this tab is visible; otherwise the dialog waits until
  // the user switches to the tab (Chrome does not steal focus either).
  if (!_tabView.isHiddenOrHasHiddenAncestor) {
    [_dialog focus];
  }
}

- (void)dismissJsDialog {
  [_dialog dismiss];
  _dialog = nil;
}

- (void)handleLeaveSiteCancelled {
  if (!_isClosing) {
    return;  // Only a navigation was cancelled.
  }
  _isClosing = NO;
  [_delegate tabCloseCancelled:self];
}

// Tab-modal as in Chrome; a newer request replaces an open dialog (its
// request is cancelled).
- (void)showHttpAuthDialog:(const brouk::HttpAuthDialog&)dialog
                      done:(brouk::HttpAuthDone)done {
  [_authDialog dismiss];
  _authDialog = [BRTabDialogView loginDialogFor:dialog done:std::move(done)];
  _authDialog.frame = _containerView.bounds;
  [_containerView addSubview:_authDialog];
  if (!_tabView.isHiddenOrHasHiddenAncestor) {
    [_authDialog focus];
  }
}

// The page asked to share a screen or window (getDisplayMedia).
- (void)chooseDesktopSource:(brouk::TabClientDelegate::DesktopSourceDone)done {
  CEF_REQUIRE_UI_THREAD();
  // Only the tab the user is looking at may open the picker.
  if (_pendingDesktopSource || _tabView.isHiddenOrHasHiddenAncestor ||
      !_tabView.window.isVisible) {
    done(std::nullopt);
    return;
  }
  _pendingDesktopSource = std::move(done);
  __weak BRTab* weakSelf = self;
  [BRScreenSharePicker
      pickWithCompletion:^(std::optional<brouk::DesktopSource> source) {
        BRTab* strongSelf = weakSelf;
        if (!strongSelf || !strongSelf->_pendingDesktopSource) {
          return;  // The tab closed meanwhile.
        }
        brouk::TabClientDelegate::DesktopSourceDone answer =
            std::move(*strongSelf->_pendingDesktopSource);
        strongSelf->_pendingDesktopSource.reset();
        // The system picker takes the focus; give it back to the tab's
        // window, where the user continues.
        [NSApp activateIgnoringOtherApps:YES];
        [strongSelf->_tabView.window makeKeyAndOrderFront:nil];
        if (source) {
          strongSelf->_screenRequested = YES;
        }
        answer(source);
      }];
}

- (void)handleAudible:(BOOL)audible {
  _isAudible = audible;
  [_delegate tabDidChangeState:self];
}

// Chromium reports a shared screen as video access too; the page asked for
// one through the picker, so video then means the screen.
- (void)handleMediaVideo:(BOOL)video audio:(BOOL)audio {
  _sharesScreen = video && _screenRequested;
  _usesCamera = video && !_screenRequested;
  _usesMicrophone = audio;
  if (!video) {
    _screenRequested = NO;
  }
  [_delegate tabDidChangeState:self];
}

- (BOOL)hasCrashed {
  return _sadTab != nil;
}

#pragma mark - Task manager (020)

- (int)rendererPid {
  return _client && !_clientDetached ? _client->renderer_pid() : 0;
}

- (std::int64_t)receivedBytes {
  return _client && !_clientDetached ? _client->received_bytes() : 0;
}

- (BOOL)canUnload {
  return _browser && !_isInternalPage && !_isClosing && !_unloading;
}

- (void)unload {
  CEF_REQUIRE_UI_THREAD();
  if (!self.canUnload) {
    return;
  }
  _unloading = YES;
  _unloadContext = _browser->GetHost()->GetRequestContext();
  [self setPaused:NO];
  if (_devToolsOn) {
    // The dock closes with the browser; the page loads again without it.
    _devToolsOn = NO;
    [_delegate tabDevToolsChanged:self];
  }
  // As Chrome discards a tab: no beforeunload question.
  _browser->GetHost()->CloseBrowser(true);
}

- (void)setPaused:(BOOL)paused {
  CEF_REQUIRE_UI_THREAD();
  if (paused == _isPaused ||
      (paused && (!_browser || _isInternalPage || _sadTab || _unloading))) {
    return;
  }
  _isPaused = paused;
  if (paused) {
    [self showPausedBar];
    // The picture first, while the page still draws; then the page's view
    // is hidden and the page frozen.
    __weak BRTab* weakSelf = self;
    CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
    params->SetString("format", "png");
    brouk::CallDevToolsMethod(
        _browser, "Page.captureScreenshot", params,
        [weakSelf](bool ok, const std::string& result) {
          [weakSelf freezeWithScreenshot:ok ? result : std::string()];
        });
  } else {
    [self removePausedViews];
    if (_browser) {
      CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
      params->SetString("state", "active");
      brouk::CallDevToolsMethod(_browser, "Page.setWebLifecycleState", params,
                                [](bool, const std::string&) {});
      // Freezing told the page it is hidden; showing its view again makes
      // Chromium see it as shown.
      NSView* browserView =
          (__bridge NSView*)_browser->GetHost()->GetWindowHandle();
      if (browserView.isHidden) {
        browserView.hidden = NO;
      } else {
        browserView.hidden = YES;
        browserView.hidden = NO;
      }
    }
  }
  [_delegate tabDidChangeState:self];
}

// `result` is Page.captureScreenshot's answer (JSON), or empty.
- (void)freezeWithScreenshot:(const std::string&)result {
  if (!_isPaused || !_browser) {
    return;  // Resumed or gone meanwhile.
  }
  NSImage* image = nil;
  NSData* json = [NSData dataWithBytes:result.data() length:result.size()];
  id answer = json.length ? [NSJSONSerialization JSONObjectWithData:json
                                                            options:0
                                                              error:nil]
                          : nil;
  if ([answer isKindOfClass:NSDictionary.class] &&
      [answer[@"data"] isKindOfClass:NSString.class]) {
    NSData* png = [[NSData alloc] initWithBase64EncodedString:answer[@"data"]
                                                      options:0];
    image = png ? [[NSImage alloc] initWithData:png] : nil;
  }
  NSView* browserView =
      (__bridge NSView*)_browser->GetHost()->GetWindowHandle();
  if (image) {
    // The capture is in device pixels; shown at the page's size.
    image.size = browserView.bounds.size;
    NSImageView* snapshot = [NSImageView imageViewWithImage:image];
    snapshot.imageScaling = NSImageScaleAxesIndependently;
    snapshot.frame = _containerView.bounds;
    snapshot.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    snapshot.accessibilityElement = NO;
    [_containerView addSubview:snapshot
                    positioned:NSWindowBelow
                    relativeTo:_pausedBar];
    _pausedSnapshot = snapshot;
  }
  browserView.hidden = YES;
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("state", "frozen");
  brouk::CallDevToolsMethod(_browser, "Page.setWebLifecycleState", params,
                            [](bool, const std::string&) {});
}

- (void)removePausedViews {
  [_pausedBar removeFromSuperview];
  _pausedBar = nil;
  [_pausedSnapshot removeFromSuperview];
  _pausedSnapshot = nil;
}

// "This page is paused" with Resume, over the top of the page.
- (void)showPausedBar {
  [_pausedBar removeFromSuperview];
  NSView* bar = [[NSView alloc] initWithFrame:NSZeroRect];
  bar.wantsLayer = YES;
  bar.layer.backgroundColor = NSColor.windowBackgroundColor.CGColor;
  bar.translatesAutoresizingMaskIntoConstraints = NO;
  NSImageView* icon = [NSImageView
      imageViewWithImage:[NSImage imageWithSystemSymbolName:@"pause.circle.fill"
                                   accessibilityDescription:nil]];
  icon.contentTintColor = NSColor.systemOrangeColor;
  NSTextField* label =
      [NSTextField labelWithString:@"This page is paused. Its scripts, timers "
                                   @"and media are stopped."];
  NSButton* resume = [NSButton buttonWithTitle:@"Resume"
                                        target:self
                                        action:@selector(resumeClicked:)];
  resume.keyEquivalent = @"";
  NSBox* line = [[NSBox alloc] initWithFrame:NSZeroRect];
  line.boxType = NSBoxSeparator;
  for (NSView* view in @[ icon, label, resume, line ]) {
    view.translatesAutoresizingMaskIntoConstraints = NO;
    [bar addSubview:view];
  }
  [_containerView addSubview:bar];
  [NSLayoutConstraint activateConstraints:@[
    [bar.leadingAnchor constraintEqualToAnchor:_containerView.leadingAnchor],
    [bar.trailingAnchor constraintEqualToAnchor:_containerView.trailingAnchor],
    [bar.topAnchor constraintEqualToAnchor:_containerView.topAnchor],
    [bar.heightAnchor constraintEqualToConstant:36],
    [icon.leadingAnchor constraintEqualToAnchor:bar.leadingAnchor constant:12],
    [icon.centerYAnchor constraintEqualToAnchor:bar.centerYAnchor],
    [label.leadingAnchor constraintEqualToAnchor:icon.trailingAnchor
                                        constant:8],
    [label.centerYAnchor constraintEqualToAnchor:bar.centerYAnchor],
    [resume.leadingAnchor constraintEqualToAnchor:label.trailingAnchor
                                         constant:12],
    [resume.centerYAnchor constraintEqualToAnchor:bar.centerYAnchor],
    [line.leadingAnchor constraintEqualToAnchor:bar.leadingAnchor],
    [line.trailingAnchor constraintEqualToAnchor:bar.trailingAnchor],
    [line.bottomAnchor constraintEqualToAnchor:bar.bottomAnchor],
  ]];
  bar.accessibilityElement = YES;
  bar.accessibilityRole = NSAccessibilityGroupRole;
  bar.accessibilityLabel = @"This page is paused";
  _pausedBar = bar;
}

- (void)resumeClicked:(id)sender {
  [self setPaused:NO];
}

- (BOOL)isMuted {
  return _browser && _browser->GetHost()->IsAudioMuted();
}

- (void)toggleMute {
  if (_browser) {
    _browser->GetHost()->SetAudioMuted(!_browser->GetHost()->IsAudioMuted());
    [_delegate tabDidChangeState:self];
  }
}

#pragma mark - Ad blocking (007)

- (const std::vector<brouk::AdblockRequestInfo>&)adblockRequests {
  return _adblockRequests;
}

- (void)handleAdblockRequest:(const brouk::AdblockRequestInfo&)info {
  constexpr std::size_t kMaxRequests = 5000;
  if (info.main_frame) {
    // A new page: its count starts over.
    _adblockRequests.clear();
    _adblockBlockedCount = 0;
  }
  if (_adblockRequests.size() < kMaxRequests) {
    _adblockRequests.push_back(info);
  }
  if (info.blocked) {
    ++_adblockBlockedCount;
  }
  [_delegate tabAdblockChanged:self];
}

- (void)handlePageBlocked:(const brouk::AdblockRequestInfo&)info {
  [_blockedView removeFromSuperview];
  __weak BRTab* weakSelf = self;
  NSString* url = ToNSString(info.url);
  _blockedView =
      [[BRAdblockBlockedView alloc] initWithHost:ToNSString(info.host)
          listName:[_delegate adblockListName:info.list_id]
          rule:ToNSString(info.rule)
          allow:^{
            BRTab* tab = weakSelf;
            [tab removeBlockedView];
            [tab.delegate tab:tab allowSiteOf:url];
          }
          goBack:^{
            BRTab* tab = weakSelf;
            [tab removeBlockedView];
            if (tab.url.length == 0 && tab.canGoBack) {
              [tab goBack];
            }
          }];
  _blockedView.frame = _containerView.bounds;
  [_containerView addSubview:_blockedView];
}

- (void)startElementPicker {
  if (_client && _browser) {
    _client->StartElementPicker(_browser);
  }
}

#pragma mark - Passwords (008)

- (void)showPasswordMenu:(const brouk::PasswordMenu&)menu
                    done:(brouk::PasswordMenuDone)done {
  if (menu.at_key_icon) {
    [_delegate tab:self showKeyIconMenu:menu done:std::move(done)];
    return;
  }
  NSView* view =
      _browser ? (__bridge NSView*)_browser->GetHost()->GetWindowHandle() : nil;
  if (!view || self.tabView.hidden) {
    done(-1);
    return;
  }
  // The page gives the field's box from the top left of the view.
  CGFloat y =
      view.isFlipped ? menu.y : view.bounds.size.height - menu.y - menu.height;
  if (!_passwordMenu) {
    _passwordMenu = [[BRPasswordMenu alloc] init];
  }
  [_passwordMenu showItems:menu.items
                 belowRect:NSMakeRect(menu.x, y, menu.width, menu.height)
                    inView:view
                      done:std::move(done)];
}

- (void)hidePasswordMenu {
  [_passwordMenu close];
}

- (BOOL)handlePasswordMenuKey:(int)keyCode {
  return [_passwordMenu handleKeyCode:keyCode];
}

- (void)handlePasswordIcon:(brouk::PasswordIcon)icon {
  if (icon != _passwordIcon) {
    _passwordIcon = icon;
    [_delegate tabPasswordIconChanged:self];
  }
}

- (void)passwordKeyIconClicked {
  if (_client) {
    _client->OnPasswordKeyIconClicked();
  }
}

- (void)showWaitingPasswordPrompt {
  if (_client) {
    _client->ShowWaitingPasswordPrompt();
  }
}

- (void)removeBlockedView {
  [_blockedView removeFromSuperview];
  _blockedView = nil;
}

- (void)handlePopupBlocked:(NSString*)url {
  constexpr NSUInteger kMaxBlockedPopups = 20;
  if (_blockedPopupURLs.count < kMaxBlockedPopups) {
    [_blockedPopupURLs addObject:url];
  }
  [_delegate tabDidChangeState:self];
}

- (NSArray<NSString*>*)blockedPopupURLs {
  return [_blockedPopupURLs copy];
}

- (void)clearBlockedPopups {
  [_blockedPopupURLs removeAllObjects];
  [_delegate tabDidChangeState:self];
}

- (void)handleCloseReady {
  [self dismissJsDialog];
  [_authDialog dismiss];
  _authDialog = nil;
  if (_unloading) {
    // Unload (020): only the browser goes; the tab stays.
    if (_browser) {
      [(__bridge NSView*)_browser->GetHost()->GetWindowHandle()
          removeFromSuperview];
    }
    return;
  }
  // The page may close itself (window.close()) without a request from us.
  _isClosing = YES;
  [_delegate tabCloseReady:self];
  // Tearing down the view hierarchy completes the close (see DoClose in
  // cef_life_span_handler.h); CEF then calls OnBeforeClose.
  if (_browser) {
    NSView* browserView =
        (__bridge NSView*)_browser->GetHost()->GetWindowHandle();
    [browserView removeFromSuperview];
  }
  [_tabView removeFromSuperview];
}

- (void)sendRendererConfigWithJsonViewer:(BOOL)jsonViewer {
  if (_browser) {
    brouk::TabClient::SendRendererConfig(_browser, jsonViewer);
  }
}

#pragma mark - Developer tools (006)

- (void)setDevToolsOn:(BOOL)on {
  CEF_REQUIRE_UI_THREAD();
  if (on == _devToolsOn) {
    return;
  }
  _devToolsOn = on;
  if (on) {
    [self openDockInspecting:NSMakePoint(static_cast<CGFloat>(NSNotFound),
                                         static_cast<CGFloat>(NSNotFound))];
  } else {
    _devToolsWhenCreated = NO;
    [_dock close];  // devToolsDockDidClose: finishes.
  }
  [_delegate tabDevToolsChanged:self];
}

- (void)inspectElementAt:(NSPoint)point {
  if (_dock) {
    [_dock inspectAt:point];
    return;
  }
  _devToolsOn = YES;
  [self openDockInspecting:point];
  [_delegate tabDevToolsChanged:self];
}

- (void)showDevToolsConsole {
  [self setDevToolsOn:YES];
  [_dock showPanel:@"console"];
}

- (void)showDevToolsUtility:(NSString*)utility text:(NSString*)text {
  if (self.isInternalPage) {
    return;  // Brouk's own pages have no Utilities (006).
  }
  [self setDevToolsOn:YES];
  [_dock showUtility:utility text:text];
}

- (void)startDevToolsElementPicker {
  [self setDevToolsOn:YES];
  [_dock enterInspectElementMode];
}

- (void)openDockInspecting:(NSPoint)point {
  if (_dock) {
    return;
  }
  if (!_browser) {
    _devToolsWhenCreated = YES;
    _inspectWhenCreated = point;
    return;
  }
  _dockPosition = [_delegate dockPosition] ?: @"bottom";
  _dockSize = [_delegate dockSize];
  _dock = [[BRDevToolsDock alloc]
      initWithInspectedBrowser:_browser
                       inspect:point
                       context:[_delegate devToolsContext]
                   preferences:[_delegate devToolsPreferences]
                      ownTools:YES
                       counter:[_delegate browserCounter]
                      delegate:self];
  _dock.position = _dockPosition;
  _dock.secretHeaderNames = [_delegate secretHeaderNames] ?: @"";
  _dock.securityCheck = [_delegate securityCheckForProfile:_profileId];
  [_dock setRequestRules:[_delegate requestRulesForProfile:_profileId].set];
  [self placeDock];
}

- (void)setDockPosition:(NSString*)position size:(CGFloat)size {
  BOOL moved = ![position isEqualToString:_dockPosition];
  _dockPosition = [position copy];
  _dockSize = size;
  if (!_dock) {
    return;
  }
  _dock.position = position;
  if (moved) {
    [self placeDock];
  } else {
    [self layoutTabView];
  }
}

// Puts the dock into the tab (with a divider) or into its own window.
- (void)placeDock {
  if ([_dockPosition isEqualToString:@"window"]) {
    [_divider removeFromSuperview];
    _divider = nil;
    if (!_dockWindow) {
      _dockWindow = [[NSWindow alloc]
          initWithContentRect:NSMakeRect(0, 0, 900, 600)
                    styleMask:NSWindowStyleMaskTitled |
                              NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable |
                              NSWindowStyleMaskResizable
                      backing:NSBackingStoreBuffered
                        defer:NO];
      _dockWindow.releasedWhenClosed = NO;
      _dockWindow.restorable = NO;
      _dockWindow.delegate = self;
      [_dockWindow
          cascadeTopLeftFromPoint:NSMakePoint(
                                      NSMinX(_tabView.window.frame) + 60,
                                      NSMaxY(_tabView.window.frame) - 60)];
    }
    _dockWindow.title =
        [NSString stringWithFormat:@"Developer Tools – %@",
                                   _title.length ? _title : _url];
    _dock.view.frame = _dockWindow.contentView.bounds;
    _dock.view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [_dockWindow.contentView addSubview:_dock.view];
    [_dockWindow makeKeyAndOrderFront:nil];
  } else {
    if (_dockWindow) {
      _dockWindow.delegate = nil;
      [_dockWindow orderOut:nil];
      [_dockWindow close];
      _dockWindow = nil;
    }
    _dock.view.autoresizingMask = NSViewNotSizable;
    [_tabView addSubview:_dock.view];
    if (!_divider) {
      _divider = [[BRDockDivider alloc] initWithFrame:NSZeroRect];
      __weak BRTab* weakSelf = self;
      _divider.dragged = ^(CGFloat delta) {
        [weakSelf dragDividerBy:delta];
      };
      _divider.finished = ^{
        BRTab* strongSelf = weakSelf;
        if (strongSelf) {
          [strongSelf->_delegate tab:strongSelf
                       resizedDockTo:strongSelf->_dockSize];
        }
      };
      [_tabView addSubview:_divider];
    }
    _divider.vertical = ![_dockPosition isEqualToString:@"bottom"];
    [_divider.window invalidateCursorRectsForView:_divider];
  }
  [self layoutTabView];
}

- (void)dragDividerBy:(CGFloat)delta {
  // The tab view is not flipped: y grows upwards.
  if ([_dockPosition isEqualToString:@"bottom"]) {
    _dockSize += delta;
  } else if ([_dockPosition isEqualToString:@"right"]) {
    _dockSize -= delta;
  } else {
    _dockSize += delta;
  }
  [self layoutTabView];
}

// Page and dock side by side (or the page alone).
- (void)layoutTabView {
  NSRect bounds = _tabView.bounds;
  BOOL docked = _dock && ![_dockPosition isEqualToString:@"window"];
  if (!docked) {
    _containerView.frame = bounds;
    return;
  }
  constexpr CGFloat kMin = 120;
  constexpr CGFloat kDivider = 1;
  BOOL bottom = [_dockPosition isEqualToString:@"bottom"];
  CGFloat total = bottom ? bounds.size.height : bounds.size.width;
  _dockSize =
      std::clamp<CGFloat>(_dockSize, kMin, std::max(kMin, total - kMin));
  CGFloat size = std::min(_dockSize, total);
  NSRect page = bounds;
  NSRect dock = bounds;
  NSRect line = bounds;
  if (bottom) {
    dock.size.height = size;
    line = NSMakeRect(0, size, bounds.size.width, kDivider);
    page.origin.y = size + kDivider;
    page.size.height = std::max<CGFloat>(0, total - size - kDivider);
  } else if ([_dockPosition isEqualToString:@"right"]) {
    dock.origin.x = total - size;
    dock.size.width = size;
    line = NSMakeRect(total - size - kDivider, 0, kDivider, bounds.size.height);
    page.size.width = std::max<CGFloat>(0, total - size - kDivider);
  } else {
    dock.size.width = size;
    line = NSMakeRect(size, 0, kDivider, bounds.size.height);
    page.origin.x = size + kDivider;
    page.size.width = std::max<CGFloat>(0, total - size - kDivider);
  }
  _containerView.frame = page;
  _dock.view.frame = dock;
  // A wider area than the line itself is easier to grab.
  _divider.frame = bottom ? NSInsetRect(line, 0, -2) : NSInsetRect(line, -2, 0);
}

#pragma mark - BRDevToolsDockDelegate

- (void)devToolsDockDidClose:(BRDevToolsDock*)dock {
  if (dock != _dock) {
    return;
  }
  [_dock.view removeFromSuperview];
  [_dock detach];
  _dock = nil;
  [_divider removeFromSuperview];
  _divider = nil;
  if (_dockWindow) {
    _dockWindow.delegate = nil;
    [_dockWindow close];
    _dockWindow = nil;
  }
  [self layoutTabView];
  if (_devToolsOn) {
    _devToolsOn = NO;
    [_delegate tabDevToolsChanged:self];
  }
}

- (void)devToolsDock:(BRDevToolsDock*)dock wantsPosition:(NSString*)position {
  [_delegate tab:self wantsDockPosition:position];
}

- (BOOL)devToolsDockHandleKeyEvent:(NSEvent*)event {
  return [_delegate tab:self handleUnhandledKeyEvent:event];
}

- (brouk::ToolsHost::Rules)devToolsDockRequestRules:(BRDevToolsDock*)dock {
  id<BRTabDelegate> delegate = _delegate;
  return delegate ? [delegate requestRulesForProfile:_profileId]
                  : brouk::ToolsHost::Rules{};
}

- (std::optional<brouk::Error>)devToolsDock:(BRDevToolsDock*)dock
                            setRequestRules:(brouk::RequestRuleSet)rules {
  id<BRTabDelegate> delegate = _delegate;
  if (!delegate) {
    return brouk::Error{"The tab has closed."};
  }
  return [delegate setRequestRules:std::move(rules) forProfile:_profileId];
}

- (void)devToolsDockRulesAffectedPage:(BRDevToolsDock*)dock {
  if (!_rulesAffectedPage) {
    _rulesAffectedPage = YES;
    [_delegate tabDevToolsChanged:self];
  }
}

- (void)requestRulesChanged:(const brouk::RequestRuleSet&)rules {
  [_dock setRequestRules:rules];
}

- (void)devToolsDock:(BRDevToolsDock*)dock openURL:(NSString*)url {
  // A link in DevTools opens next to the tab, in its profile.
  [_delegate tab:self
          openURL:url
      disposition:brouk::OpenDisposition::kNewForegroundTab];
}

#pragma mark - NSWindowDelegate (the undocked DevTools window)

- (BOOL)windowShouldClose:(NSWindow*)sender {
  // Closing the window turns the tab's dev tools off (006).
  [self setDevToolsOn:NO];
  return NO;  // Closed once DevTools has closed.
}

- (void)handleBrowserClosed {
  _browser = nullptr;
  [_passwordMenu close];
  _passwordMenu = nil;
  // CEF closes the tab's DevTools with it; drop its objects now.
  [_dock detach];
  _dock = nil;
  [_dockWindow close];
  _dockWindow = nil;
  [self cancelPendingUnresponsive];  // Holds a CEF callback.
  _pendingDesktopSource.reset();
  if (_client && !_clientDetached) {
    _client->DetachDelegate();
  }
  _clientDetached = YES;
  if (_internalClient) {
    _internalClient->DetachDelegate();
  }
  // Release CEF objects while CEF is still running: releasing them after
  // CefShutdown is an error (CEF asserts in debug builds).
  _client = nullptr;
  _internalClient = nullptr;
  if (_unloading) {
    _unloading = NO;
    [self finishUnload];
    return;
  }
  [_delegate tabDidClose:self];
}

// Unload (020): the browser is gone. The tab becomes like a restored tab,
// loading when shown; or it closes, if that was asked for meanwhile.
- (void)finishUnload {
  CefRefPtr<CefRequestContext> context = std::move(_unloadContext);
  _hasCreatedBrowser = NO;
  [_delegate tabDidUnload:self];
  if (_isClosing) {
    [_delegate tabCloseReady:self];
    [_tabView removeFromSuperview];
    [_delegate tabDidClose:self];
    return;
  }
  [self makeClient];
  _isLoading = NO;
  _isAudible = NO;
  _usesCamera = NO;
  _usesMicrophone = NO;
  _sharesScreen = NO;
  _screenRequested = NO;
  [_sadTab removeFromSuperview];
  _sadTab = nil;
  [_proxyError removeFromSuperview];
  _proxyError = nil;
  _deferred = YES;
  _deferredContext = context;
  [_delegate tabDidChangeState:self];
}

@end
