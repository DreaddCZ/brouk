#ifndef BROUK_CORE_PROXY_LOGINS_H_
#define BROUK_CORE_PROXY_LOGINS_H_

#include <optional>
#include <string>
#include <string_view>

#include "core/profile_id.h"
#include "core/result.h"
#include "core/secret_store.h"

namespace brouk {

// A user name and password an HTTP or HTTPS proxy asked for (017).
struct ProxyLogin {
  std::string username;
  std::string password;

  bool operator==(const ProxyLogin& other) const = default;
};

// Saved proxy sign-ins live only in the OS credential store (017), one item
// per profile and proxy ("host:port", as the proxy is named in the sign-in
// request), so a profile's logins never reach another profile. A list of a
// profile's proxies is kept in one more item, so deleting a profile can
// remove all of them (the store cannot be searched).
//
// Not thread-bound; callers keep keychain work off the UI thread, as macOS
// may ask the user before answering.

// The login saved for `proxy` in `profile`; nullopt if there is none, or the
// item holds something that is not a login. An error if the store could not
// be read.
Result<std::optional<ProxyLogin>> ReadProxyLogin(SecretStore& store,
                                                 const ProfileId& profile,
                                                 std::string_view proxy);
std::optional<Error> SaveProxyLogin(SecretStore& store,
                                    const ProfileId& profile,
                                    std::string_view proxy,
                                    const ProxyLogin& login);
std::optional<Error> ForgetProxyLogin(SecretStore& store,
                                      const ProfileId& profile,
                                      std::string_view proxy);
// Every login of `profile` (the profile is being deleted).
std::optional<Error> ForgetProxyLogins(SecretStore& store,
                                       const ProfileId& profile);

// The proxy as the logins name it: "host:port", the host in lower case.
std::string ProxyLoginKey(std::string_view host, int port);

}  // namespace brouk

#endif  // BROUK_CORE_PROXY_LOGINS_H_
