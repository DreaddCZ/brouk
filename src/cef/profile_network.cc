#include "cef/profile_network.h"

#include <functional>
#include <optional>
#include <utility>

#include "core/log.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_helpers.h"

namespace brouk {

namespace {

class ProfileContextHandler : public CefRequestContextHandler {
 public:
  explicit ProfileContextHandler(
      std::function<void(CefRefPtr<CefRequestContext>)> on_initialized)
      : on_initialized_(std::move(on_initialized)) {}

  // UI thread.
  void OnRequestContextInitialized(
      CefRefPtr<CefRequestContext> request_context) override {
    CEF_REQUIRE_UI_THREAD();
    if (on_initialized_) {
      on_initialized_(request_context);
    }
  }

 private:
  std::function<void(CefRefPtr<CefRequestContext>)> on_initialized_;

  IMPLEMENT_REFCOUNTING(ProfileContextHandler);
};

CefRefPtr<CefValue> ProxyPreference(const ChromiumProxyConfig& config) {
  CefRefPtr<CefDictionaryValue> dict = CefDictionaryValue::Create();
  dict->SetString("mode", config.mode);
  if (!config.server.empty()) {
    dict->SetString("server", config.server);
  }
  if (!config.bypass_list.empty()) {
    dict->SetString("bypass_list", config.bypass_list);
  }
  if (!config.pac_url.empty()) {
    dict->SetString("pac_url", config.pac_url);
    dict->SetBool("pac_mandatory", config.pac_mandatory);
  }
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(dict);
  return value;
}

void SetPreference(const CefRefPtr<CefRequestContext>& context,
                   const char* name,
                   const CefRefPtr<CefValue>& value) {
  if (!context->CanSetPreference(name)) {
    LogWarning() << "Preference " << name << " cannot be set for this profile.";
    return;
  }
  CefString error;
  if (!context->SetPreference(name, value, error)) {
    LogWarning() << "Preference " << name << " not set: " << error.ToString();
  }
}

}  // namespace

void ApplyProfileNetwork(const CefRefPtr<CefRequestContext>& context,
                         const ProfileProxySettings& settings,
                         std::optional<int> ssh_port) {
  CEF_REQUIRE_UI_THREAD();
  if (!context) {
    return;
  }
  ChromiumProxyConfig config = ToChromiumProxyConfig(settings, ssh_port);
  if (!config.pac_url.empty()) {
    // A small local file, read when the settings change.
    config.pac_url = ResolvePacUrl(config.pac_url);
  }
  SetPreference(context, "proxy", ProxyPreference(config));
  CefRefPtr<CefValue> webrtc = CefValue::Create();
  webrtc->SetString(UsesOwnProxy(settings) && settings.webrtc_proxy_only
                        ? "disable_non_proxied_udp"
                        : "default");
  SetPreference(context, "webrtc.ip_handling_policy", webrtc);
}

CefRefPtr<CefRequestContextHandler> MakeProfileContextHandler(
    std::function<void(CefRefPtr<CefRequestContext>)> on_initialized) {
  return new ProfileContextHandler(std::move(on_initialized));
}

}  // namespace brouk
