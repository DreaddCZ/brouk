#ifndef BROUK_CEF_PROXY_LOGIN_SERVICE_H_
#define BROUK_CEF_PROXY_LOGIN_SERVICE_H_

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "core/profile_id.h"
#include "core/proxy_logins.h"
#include "core/secret_store.h"

namespace brouk {

// Saved proxy sign-ins (017) in the OS credential store. The store is used
// on CEF's file thread, never the UI thread, because macOS may ask the user
// before it answers; tasks run in the order they were posted, so a lookup
// sees an earlier save. Called on the UI thread.
class ProxyLoginService {
 public:
  explicit ProxyLoginService(std::shared_ptr<SecretStore> store);
  ProxyLoginService(const ProxyLoginService&) = delete;
  ProxyLoginService& operator=(const ProxyLoginService&) = delete;

  using Found = std::function<void(std::optional<ProxyLogin>)>;
  // `done` runs on the UI thread with the saved login, or nullopt when there
  // is none or the store could not be read. `proxy` is ProxyLoginKey().
  void Find(const ProfileId& profile, const std::string& proxy, Found done);
  // The login is wiped from memory once saved.
  void Save(const ProfileId& profile,
            const std::string& proxy,
            ProxyLogin login);
  void Forget(const ProfileId& profile, const std::string& proxy);
  // Every login of a profile being deleted.
  void ForgetProfile(const ProfileId& profile);

 private:
  std::shared_ptr<SecretStore> store_;
};

}  // namespace brouk

#endif  // BROUK_CEF_PROXY_LOGIN_SERVICE_H_
