#include "core/proxy_logins.h"

#include <gtest/gtest.h>

#include "fake_secret_store.h"

namespace brouk {
namespace {

TEST(ProxyLoginsTest, SavesReadsAndForgets) {
  FakeSecretStore store;
  const ProxyLogin login{"alice", "p:ss\nword"};
  EXPECT_FALSE(SaveProxyLogin(store, "p1", "proxy.example.com:3128", login));
  Result<std::optional<ProxyLogin>> read =
      ReadProxyLogin(store, "p1", "proxy.example.com:3128");
  ASSERT_TRUE(read);
  ASSERT_TRUE(read.value());
  EXPECT_EQ(*read.value(), login);
  // The password is not stored as plain text next to the user name.
  for (const auto& [account, secret] : store.items) {
    EXPECT_EQ(secret.find("p:ss"), std::string::npos) << account;
  }

  EXPECT_FALSE(ForgetProxyLogin(store, "p1", "proxy.example.com:3128"));
  read = ReadProxyLogin(store, "p1", "proxy.example.com:3128");
  ASSERT_TRUE(read);
  EXPECT_FALSE(read.value());
  // Nothing is left behind, not even the list.
  EXPECT_TRUE(store.items.empty());
}

TEST(ProxyLoginsTest, KeepsProfilesAndProxiesApart) {
  FakeSecretStore store;
  EXPECT_FALSE(SaveProxyLogin(store, "p1", "a.example:80", {"a", "1"}));
  EXPECT_FALSE(SaveProxyLogin(store, "p1", "b.example:80", {"b", "2"}));
  EXPECT_FALSE(SaveProxyLogin(store, "p2", "a.example:80", {"c", "3"}));
  // Saving again replaces the login and lists the proxy once.
  EXPECT_FALSE(SaveProxyLogin(store, "p1", "a.example:80", {"a", "4"}));

  EXPECT_EQ(ReadProxyLogin(store, "p1", "a.example:80").value(),
            (ProxyLogin{"a", "4"}));
  EXPECT_EQ(ReadProxyLogin(store, "p2", "a.example:80").value(),
            (ProxyLogin{"c", "3"}));
  EXPECT_FALSE(ReadProxyLogin(store, "p2", "b.example:80").value());

  EXPECT_FALSE(ForgetProxyLogins(store, "p1"));
  EXPECT_FALSE(ReadProxyLogin(store, "p1", "a.example:80").value());
  EXPECT_FALSE(ReadProxyLogin(store, "p1", "b.example:80").value());
  EXPECT_EQ(ReadProxyLogin(store, "p2", "a.example:80").value(),
            (ProxyLogin{"c", "3"}));
  // Only p2's login and its list remain.
  EXPECT_EQ(store.items.size(), 2U);
}

TEST(ProxyLoginsTest, IgnoresItemsThatAreNotLogins) {
  FakeSecretStore store;
  EXPECT_FALSE(SaveProxyLogin(store, "p1", "a.example:80", {"a", "1"}));
  for (auto& [account, secret] : store.items) {
    if (account.starts_with("proxy-login-")) {
      secret = "garbage";
    }
  }
  Result<std::optional<ProxyLogin>> read =
      ReadProxyLogin(store, "p1", "a.example:80");
  ASSERT_TRUE(read);
  EXPECT_FALSE(read.value());
}

TEST(ProxyLoginsTest, ReportsAStoreThatCannotBeRead) {
  FakeSecretStore store;
  store.fail = true;
  EXPECT_FALSE(ReadProxyLogin(store, "p1", "a.example:80"));
  EXPECT_TRUE(SaveProxyLogin(store, "p1", "a.example:80", {"a", "1"}));
  EXPECT_TRUE(ForgetProxyLogins(store, "p1"));
}

TEST(ProxyLoginsTest, NamesProxyInLowerCase) {
  EXPECT_EQ(ProxyLoginKey("Proxy.Example.COM", 3128), "proxy.example.com:3128");
  EXPECT_EQ(ProxyLoginKey("[::1]", 8080), "[::1]:8080");
}

}  // namespace
}  // namespace brouk
