#include "core/proxy_logins.h"

#include <algorithm>
#include <cctype>
#include <vector>

#include "core/crypto.h"

namespace brouk {
namespace {

constexpr std::string_view kItemPrefix = "proxy-login-";
constexpr std::string_view kListPrefix = "proxy-logins-";
constexpr std::string_view kVersion = "v1:";

std::string ItemAccount(const ProfileId& profile, std::string_view proxy) {
  return std::string(kItemPrefix) + profile + "-" + std::string(proxy);
}

std::string ListAccount(const ProfileId& profile) {
  return std::string(kListPrefix) + profile;
}

// The list item: one proxy per line.
Result<std::vector<std::string>> ReadList(SecretStore& store,
                                          const ProfileId& profile) {
  Result<std::optional<std::string>> saved = store.Read(ListAccount(profile));
  if (!saved) {
    return saved.error();
  }
  std::vector<std::string> proxies;
  const std::optional<std::string>& saved_text = saved.value();
  if (!saved_text.has_value()) {
    return proxies;
  }
  const std::string& text = *saved_text;
  std::size_t start = 0;
  while (start < text.size()) {
    std::size_t end = text.find('\n', start);
    if (end == std::string::npos) {
      end = text.size();
    }
    if (end > start) {
      proxies.push_back(text.substr(start, end - start));
    }
    start = end + 1;
  }
  return proxies;
}

std::optional<Error> WriteList(SecretStore& store,
                               const ProfileId& profile,
                               const std::vector<std::string>& proxies) {
  if (proxies.empty()) {
    return store.Remove(ListAccount(profile));
  }
  std::string text;
  for (const std::string& proxy : proxies) {
    text += proxy + "\n";
  }
  return store.Write(ListAccount(profile), text);
}

}  // namespace

std::string ProxyLoginKey(std::string_view host, int port) {
  std::string key(host);
  std::ranges::transform(key, key.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return key + ":" + std::to_string(port);
}

Result<std::optional<ProxyLogin>> ReadProxyLogin(SecretStore& store,
                                                 const ProfileId& profile,
                                                 std::string_view proxy) {
  Result<std::optional<std::string>> saved =
      store.Read(ItemAccount(profile, proxy));
  if (!saved) {
    return saved.error();
  }
  std::optional<std::string>& saved_text = saved.value();
  if (!saved_text.has_value()) {
    return std::optional<ProxyLogin>();
  }
  std::string& text = *saved_text;
  std::optional<ProxyLogin> login;
  const std::size_t colon = text.find(':', kVersion.size());
  if (text.starts_with(kVersion) && colon != std::string::npos) {
    std::optional<std::string> username =
        Base64Decode(std::string_view(text).substr(kVersion.size(),
                                                   colon - kVersion.size()));
    std::optional<std::string> password =
        Base64Decode(std::string_view(text).substr(colon + 1));
    if (username && password) {
      login = ProxyLogin{std::move(*username), std::move(*password)};
    } else if (password) {
      Wipe(*password);
    }
  }
  Wipe(text);
  return login;
}

std::optional<Error> SaveProxyLogin(SecretStore& store,
                                    const ProfileId& profile,
                                    std::string_view proxy,
                                    const ProxyLogin& login) {
  Result<std::vector<std::string>> proxies = ReadList(store, profile);
  if (!proxies) {
    return proxies.error();
  }
  std::string password = Base64Encode(login.password);
  std::string text =
      std::string(kVersion) + Base64Encode(login.username) + ":" + password;
  Wipe(password);
  std::optional<Error> error = store.Write(ItemAccount(profile, proxy), text);
  Wipe(text);
  if (error) {
    return error;
  }
  std::vector<std::string>& list = proxies.value();
  if (std::ranges::find(list, proxy) != list.end()) {
    return std::nullopt;
  }
  list.emplace_back(proxy);
  return WriteList(store, profile, list);
}

std::optional<Error> ForgetProxyLogin(SecretStore& store,
                                      const ProfileId& profile,
                                      std::string_view proxy) {
  if (std::optional<Error> error = store.Remove(ItemAccount(profile, proxy))) {
    return error;
  }
  Result<std::vector<std::string>> proxies = ReadList(store, profile);
  if (!proxies) {
    return proxies.error();
  }
  std::vector<std::string>& list = proxies.value();
  auto removed = std::ranges::remove(list, proxy);
  if (removed.empty()) {
    return std::nullopt;
  }
  list.erase(removed.begin(), removed.end());
  return WriteList(store, profile, list);
}

std::optional<Error> ForgetProxyLogins(SecretStore& store,
                                       const ProfileId& profile) {
  Result<std::vector<std::string>> proxies = ReadList(store, profile);
  if (!proxies) {
    return proxies.error();
  }
  for (const std::string& proxy : proxies.value()) {
    if (std::optional<Error> error =
            store.Remove(ItemAccount(profile, proxy))) {
      return error;
    }
  }
  return store.Remove(ListAccount(profile));
}

}  // namespace brouk
