#ifndef BROUK_CEF_PROFILE_NETWORK_H_
#define BROUK_CEF_PROFILE_NETWORK_H_

#include <functional>
#include <optional>

#include "core/proxy_settings.h"
#include "include/cef_request_context.h"
#include "include/cef_request_context_handler.h"

namespace brouk {

// Proxy per profile (017): sets Chromium's "proxy" preference of the
// profile's request context, so only that profile's requests use it, and
// limits WebRTC to the proxy when the profile has one. Brouk never passes
// global proxy switches and never turns on CEF's Chrome policy support
// (checked by the Opengrep rule cpp-no-policy-or-global-proxy), so neither
// the command line nor Chrome policies override this.
// `ssh_port`: the local port of the profile's SSH tunnel (kSsh only).
// Changes apply at once, also to open tabs. UI thread.
void ApplyProfileNetwork(const CefRefPtr<CefRequestContext>& context,
                         const ProfileProxySettings& settings,
                         std::optional<int> ssh_port);

// A request context takes preferences only once it is initialized, which
// happens after CefRequestContext::CreateContext returns. This handler calls
// `on_initialized` (UI thread) at that point, before the context's browsers
// load anything, so the profile's proxy is in place for its first request.
CefRefPtr<CefRequestContextHandler> MakeProfileContextHandler(
    std::function<void(CefRefPtr<CefRequestContext>)> on_initialized);

}  // namespace brouk

#endif  // BROUK_CEF_PROFILE_NETWORK_H_
