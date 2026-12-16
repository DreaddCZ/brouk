#include "cef/proxy_login_service.h"

#include <utility>

#include "cef/function_task.h"
#include "core/crypto.h"
#include "core/log.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_helpers.h"

namespace brouk {

ProxyLoginService::ProxyLoginService(std::shared_ptr<SecretStore> store)
    : store_(std::move(store)) {}

void ProxyLoginService::Find(const ProfileId& profile,
                             const std::string& proxy,
                             Found done) {
  CEF_REQUIRE_UI_THREAD();
  CefPostTask(TID_FILE_USER_BLOCKING,
              new FunctionTask([store = store_, profile, proxy,
                                done = std::move(done)]() mutable {
                Result<std::optional<ProxyLogin>> read =
                    ReadProxyLogin(*store, profile, proxy);
                std::optional<ProxyLogin> login;
                if (read) {
                  login = std::move(read.value());
                } else {
                  LogError() << "Saved proxy sign-in of profile " << profile
                             << " could not be read: " << read.error().message;
                }
                CefPostTask(TID_UI, new FunctionTask(
                                        [done = std::move(done),
                                         login = std::move(login)]() mutable {
                                          done(login);
                                          if (login) {
                                            Wipe(login->password);
                                          }
                                        }));
              }));
}

void ProxyLoginService::Save(const ProfileId& profile,
                             const std::string& proxy,
                             ProxyLogin login) {
  CEF_REQUIRE_UI_THREAD();
  CefPostTask(TID_FILE_USER_BLOCKING,
              new FunctionTask([store = store_, profile, proxy,
                                login = std::move(login)]() mutable {
                if (std::optional<Error> error =
                        SaveProxyLogin(*store, profile, proxy, login)) {
                  LogError() << "Proxy sign-in of profile " << profile
                             << " could not be saved: " << error->message;
                }
                Wipe(login.password);
              }));
}

void ProxyLoginService::Forget(const ProfileId& profile,
                               const std::string& proxy) {
  CEF_REQUIRE_UI_THREAD();
  CefPostTask(TID_FILE_USER_BLOCKING,
              new FunctionTask([store = store_, profile, proxy] {
                if (std::optional<Error> error =
                        ForgetProxyLogin(*store, profile, proxy)) {
                  LogError() << "Proxy sign-in of profile " << profile
                             << " could not be removed: " << error->message;
                }
              }));
}

void ProxyLoginService::ForgetProfile(const ProfileId& profile) {
  CEF_REQUIRE_UI_THREAD();
  CefPostTask(
      TID_FILE_USER_BLOCKING, new FunctionTask([store = store_, profile] {
        if (std::optional<Error> error = ForgetProxyLogins(*store, profile)) {
          LogError() << "Proxy sign-ins of profile " << profile
                     << " could not be removed: " << error->message;
        }
      }));
}

}  // namespace brouk
