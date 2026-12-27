#include "core/proxy_settings.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/crypto.h"
#include "core/settings.h"
#include "core/text_file.h"

namespace brouk {
namespace {

TEST(ProxySettingsTest, ParsesHostAndPort) {
  EXPECT_EQ(ParseProxyServer("proxy.example.com:3128"),
            (ProxyServer{"proxy.example.com", 3128}));
  EXPECT_EQ(ParseProxyServer(" 127.0.0.1:1080 "),
            (ProxyServer{"127.0.0.1", 1080}));
  EXPECT_EQ(ParseProxyServer("[::1]:1080"), (ProxyServer{"[::1]", 1080}));
  EXPECT_EQ(ParseProxyServer("Proxy.Example.COM:80"),
            (ProxyServer{"proxy.example.com", 80}));
}

TEST(ProxySettingsTest, RejectsWhatIsNotHostAndPort) {
  for (const char* text :
       {"", "proxy.example.com", "proxy.example.com:", ":3128",
        "proxy.example.com:0", "proxy.example.com:65536", "http://p:80",
        "p:80/path", "-p:80", "p q:80", "p:8o", "[zz]:80", "a..b:80",
        "p;socks=x:80", "p,q:80"}) {
    EXPECT_EQ(ParseProxyServer(text), std::nullopt) << text;
  }
}

TEST(ProxySettingsTest, ParsesBypassList) {
  EXPECT_EQ(ParseProxyBypassList(""), std::vector<std::string>{});
  EXPECT_EQ(
      ParseProxyBypassList(
          "intranet.example.com, .Example.org *.corp.example;10.0.0.0/8 "
          "192.168.1.5, <local>, [::1], fd00::/8, host:8080"),
      (std::vector<std::string>{"intranet.example.com", ".example.org",
                                "*.corp.example", "10.0.0.0/8", "192.168.1.5",
                                "<local>", "[::1]", "fd00::/8", "host:8080"}));
}

TEST(ProxySettingsTest, RejectsBadBypassEntries) {
  for (const char* text :
       {"exa mple*", "10.0.0.0/33", "300.1.1.1/8", "host:99999",
        "http://example.com/path", "*", "-x", "a..b", "[::1"}) {
    EXPECT_EQ(ParseProxyBypassList(text), std::nullopt) << text;
  }
}

TEST(ProxySettingsTest, PacUrls) {
  EXPECT_TRUE(IsValidPacUrl(""));
  EXPECT_TRUE(IsValidPacUrl("https://example.com/proxy.pac"));
  EXPECT_TRUE(IsValidPacUrl("http://wpad.corp.example:8080/wpad.dat"));
  EXPECT_TRUE(IsValidPacUrl("file:///Users/me/proxy.pac"));
  EXPECT_TRUE(IsValidPacUrl("file:///C:/Users/me/proxy.pac"));
  EXPECT_FALSE(IsValidPacUrl("ftp://example.com/proxy.pac"));
  EXPECT_FALSE(IsValidPacUrl("https://"));
  EXPECT_FALSE(IsValidPacUrl("https:///x"));
  EXPECT_FALSE(IsValidPacUrl("https://exa mple.com/"));
  EXPECT_FALSE(IsValidPacUrl("file://server/share.pac"));
  EXPECT_FALSE(IsValidPacUrl("javascript:alert(1)"));
  EXPECT_FALSE(IsValidPacUrl("/Users/me/proxy.pac"));
}

TEST(ProxySettingsTest, PacFilePaths) {
  EXPECT_EQ(PacFilePath("file:///Users/me/proxy.pac"),
            std::filesystem::path("/Users/me/proxy.pac"));
  EXPECT_EQ(PacFilePath("file:///Users/me/my%20proxy.pac"),
            std::filesystem::path("/Users/me/my proxy.pac"));
  EXPECT_EQ(PacFilePath("FILE:///C:/Users/me/proxy.pac"),
            std::filesystem::path("C:/Users/me/proxy.pac"));
  EXPECT_EQ(PacFilePath("https://example.com/proxy.pac"), std::nullopt);
  EXPECT_EQ(PacFilePath("file://server/share.pac"), std::nullopt);
  EXPECT_EQ(PacFilePath("file:///a%00b"), std::nullopt);
}

TEST(ProxySettingsTest, LocalPacFileBecomesDataUrl) {
  const std::filesystem::path file =
      std::filesystem::temp_directory_path() / "brouk_proxy_test.pac";
  ASSERT_EQ(WriteTextFileAtomically(file, "function FindProxyForURL(){}"),
            std::nullopt);
  std::string url = "file://" + file.generic_string();
  if (url[7] != '/') {
    url.insert(7, "/");  // Windows: file:///C:/...
  }
  EXPECT_EQ(ResolvePacUrl(url),
            "data:application/x-ns-proxy-autoconfig;base64," +
                Base64Encode("function FindProxyForURL(){}"));
  std::filesystem::remove(file);
  // Unreadable: unchanged, so the mandatory PAC file fails.
  EXPECT_EQ(ResolvePacUrl(url), url);
  EXPECT_EQ(ResolvePacUrl("https://example.com/p.pac"),
            "https://example.com/p.pac");
}

TEST(ProxySettingsTest, SshHosts) {
  EXPECT_TRUE(IsValidSshHost("jump.example.com"));
  EXPECT_TRUE(IsValidSshHost("me@jump.example.com"));
  EXPECT_TRUE(IsValidSshHost("client-a-bastion"));
  EXPECT_TRUE(IsValidSshHost("me@[2001:db8::1]"));
  EXPECT_FALSE(IsValidSshHost(""));
  EXPECT_FALSE(IsValidSshHost("-oProxyCommand=evil"));
  EXPECT_FALSE(IsValidSshHost("me@-oProxyCommand=evil"));
  EXPECT_FALSE(IsValidSshHost("host name"));
  EXPECT_FALSE(IsValidSshHost("host;rm"));
  EXPECT_FALSE(IsValidSshHost("@host"));
}

TEST(ProxySettingsTest, SshOptionsAllowOnlySafeOnes) {
  Result<std::vector<std::string>> options = ParseSshOptions(
      "-4 -C -i ~/.ssh/client_a -J me@bastion.example.com -p 2222 "
      "-o ServerAliveInterval=30 -oUser=me -o StrictHostKeyChecking=yes");
  ASSERT_TRUE(options.ok()) << options.error().message;
  EXPECT_EQ(options.value(), (std::vector<std::string>{
                                 "-4", "-C", "-i", "~/.ssh/client_a", "-J",
                                 "me@bastion.example.com", "-p", "2222", "-o",
                                 "ServerAliveInterval=30", "-o", "User=me",
                                 "-o", "StrictHostKeyChecking=yes"}));
  EXPECT_TRUE(ParseSshOptions("").ok());
}

// ssh runs the jump host through a shell (as its ProxyCommand).
TEST(ProxySettingsTest, SshJumpHostsAreHostsOnly) {
  for (const char* text :
       {"-J a.example.com", "-J me@a.example.com:2222,b.example.com",
        "-J me@[2001:db8::1]:22", "-J [2001:db8::1]",
        "-J ssh://me@a.example.com:22/", "-o ProxyJump=me@a.example.com",
        "-oProxyJump=none"}) {
    EXPECT_TRUE(ParseSshOptions(text).ok()) << text;
  }
  for (const char* text :
       {"-J $(evil)", "-J a;evil", "-J a.example.com,`evil`", "-J a|evil@b",
        "-J a:22x", "-J a,,b", "-J a:", "-J a&b", "-o ProxyJump=$(evil)",
        "-oProxyJump=a;evil"}) {
    EXPECT_FALSE(ParseSshOptions(text).ok()) << text;
  }
}

TEST(ProxySettingsTest, SshOptionsRejectCommands) {
  for (const char* text :
       {"-o ProxyCommand=nc %h %p", "-oProxyCommand=evil",
        "-o LocalCommand=evil", "-o PermitLocalCommand=yes",
        "-o KnownHostsCommand=evil", "-o Match=exec", "-F /tmp/config",
        "-L 8080:host:80", "-R 1:h:2", "-D 1080", "-p", "-p x", "-J -oX=y",
        "-i", "-o", "-o Include=/tmp/x", "-oUser", "-X", "--"}) {
    EXPECT_FALSE(ParseSshOptions(text).ok()) << text;
  }
}

ProfileProxySettings Manual() {
  ProfileProxySettings settings;
  settings.mode = ProxyMode::kManual;
  return settings;
}

TEST(ProxySettingsTest, SimpleModes) {
  ProfileProxySettings settings;
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).mode, "system");
  settings.mode = ProxyMode::kDirect;
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).mode, "direct");
  settings.mode = ProxyMode::kAutoDetect;
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).mode, "auto_detect");
}

TEST(ProxySettingsTest, ManualSocksOnly) {
  ProfileProxySettings settings = Manual();
  settings.socks = ProxyServer{"127.0.0.1", 1080};
  settings.bypass = {"intranet.example.com", "10.0.0.0/8"};
  EXPECT_EQ(
      ToChromiumProxyConfig(settings, std::nullopt),
      (ChromiumProxyConfig{.mode = "fixed_servers",
                           .server = "socks=socks5://127.0.0.1:1080",
                           .bypass_list = "intranet.example.com,10.0.0.0/8",
                           .pac_url = "",
                           .pac_mandatory = false}));
}

TEST(ProxySettingsTest, ManualHttpForEverything) {
  ProfileProxySettings settings = Manual();
  settings.http = ProxyServer{"proxy.example.com", 3128};
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).server,
            "http=proxy.example.com:3128;https=proxy.example.com:3128");
  settings.http_tls = true;
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).server,
            "http=https://proxy.example.com:3128;"
            "https=https://proxy.example.com:3128");
}

TEST(ProxySettingsTest, ManualSeparateProxies) {
  ProfileProxySettings settings = Manual();
  settings.http = ProxyServer{"h.example.com", 80};
  settings.use_http_for_https = false;
  settings.https = ProxyServer{"s.example.com", 443};
  settings.socks = ProxyServer{"k.example.com", 1080};
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).server,
            "http=h.example.com:80;https=s.example.com:443;"
            "socks=socks5://k.example.com:1080");
}

TEST(ProxySettingsTest, ManualWithoutServersFailsClosed) {
  const ChromiumProxyConfig config =
      ToChromiumProxyConfig(Manual(), std::nullopt);
  EXPECT_EQ(config.mode, "fixed_servers");
  EXPECT_EQ(config.server, "socks5://127.0.0.1:1");
}

TEST(ProxySettingsTest, NeverFallsBackToDirect) {
  ProfileProxySettings settings = Manual();
  settings.http = ProxyServer{"h.example.com", 80};
  settings.socks = ProxyServer{"k.example.com", 1080};
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).server.find("direct"),
            std::string::npos);
}

TEST(ProxySettingsTest, PacIsMandatory) {
  ProfileProxySettings settings;
  settings.mode = ProxyMode::kPac;
  settings.pac_url = "https://example.com/proxy.pac";
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt),
            (ChromiumProxyConfig{.mode = "pac_script",
                                 .server = "",
                                 .bypass_list = "",
                                 .pac_url = "https://example.com/proxy.pac",
                                 .pac_mandatory = true}));
  settings.pac_url.clear();
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).server,
            "socks5://127.0.0.1:1");
}

TEST(ProxySettingsTest, SshUsesTheTunnelPort) {
  ProfileProxySettings settings;
  settings.mode = ProxyMode::kSsh;
  settings.bypass = {"<local>"};
  EXPECT_EQ(ToChromiumProxyConfig(settings, 50123),
            (ChromiumProxyConfig{.mode = "fixed_servers",
                                 .server = "socks5://127.0.0.1:50123",
                                 .bypass_list = "<local>",
                                 .pac_url = "",
                                 .pac_mandatory = false}));
  EXPECT_EQ(ToChromiumProxyConfig(settings, std::nullopt).server,
            "socks5://127.0.0.1:1");
}

TEST(ProxySettingsTest, ReadsProfileSettings) {
  Settings settings(SettingScope::kProfile);
  ProfileProxySettings defaults = ReadProfileProxySettings(settings);
  EXPECT_EQ(defaults.mode, ProxyMode::kSystem);
  EXPECT_TRUE(defaults.webrtc_proxy_only);
  EXPECT_TRUE(defaults.use_http_for_https);

  EXPECT_EQ(settings.Set("network.proxy.mode", std::string("manual")),
            std::nullopt);
  EXPECT_EQ(settings.Set("network.proxy.socks", std::string("127.0.0.1:1080")),
            std::nullopt);
  EXPECT_EQ(settings.Set("network.proxy.bypass",
                         std::string("intranet.example.com, 10.0.0.0/8")),
            std::nullopt);
  EXPECT_EQ(settings.Set("network.webrtc_proxy_only", false), std::nullopt);
  ProfileProxySettings read = ReadProfileProxySettings(settings);
  EXPECT_EQ(read.mode, ProxyMode::kManual);
  EXPECT_EQ(read.socks, (ProxyServer{"127.0.0.1", 1080}));
  EXPECT_EQ(read.bypass,
            (std::vector<std::string>{"intranet.example.com", "10.0.0.0/8"}));
  EXPECT_FALSE(read.webrtc_proxy_only);
}

TEST(ProxySettingsTest, SettingsRejectInvalidValues) {
  Settings settings(SettingScope::kProfile);
  EXPECT_NE(settings.Set("network.proxy.socks", std::string("nope")),
            std::nullopt);
  EXPECT_NE(settings.Set("network.proxy.bypass", std::string("a b c*")),
            std::nullopt);
  EXPECT_NE(settings.Set("network.proxy.pac_url", std::string("ftp://x/p")),
            std::nullopt);
  EXPECT_NE(settings.Set("network.proxy.mode", std::string("vpn")),
            std::nullopt);
  EXPECT_EQ(settings.Set("network.proxy.socks", std::string("")), std::nullopt);
}

TEST(ProxySettingsTest, UsesOwnProxy) {
  ProfileProxySettings settings;
  for (ProxyMode mode :
       {ProxyMode::kSystem, ProxyMode::kDirect, ProxyMode::kAutoDetect}) {
    settings.mode = mode;
    EXPECT_FALSE(UsesOwnProxy(settings));
  }
  for (ProxyMode mode :
       {ProxyMode::kManual, ProxyMode::kPac, ProxyMode::kSsh}) {
    settings.mode = mode;
    EXPECT_TRUE(UsesOwnProxy(settings));
  }
}

TEST(ProxySettingsTest, DescribesTheRoute) {
  ProfileProxySettings settings;
  EXPECT_EQ(DescribeProxyRoute(settings, "https://example.com/"), "");

  settings = Manual();
  settings.http = ProxyServer{"h.example.com", 3128};
  EXPECT_EQ(DescribeProxyRoute(settings, "https://example.com/"),
            "Through proxy h.example.com:3128");
  settings.use_http_for_https = false;
  EXPECT_EQ(DescribeProxyRoute(settings, "https://example.com/"),
            "Direct (no proxy for HTTPS)");
  settings.socks = ProxyServer{"127.0.0.1", 1080};
  EXPECT_EQ(DescribeProxyRoute(settings, "wss://example.com/"),
            "Through SOCKS proxy 127.0.0.1:1080");
  EXPECT_EQ(DescribeProxyRoute(settings, "http://example.com/"),
            "Through proxy h.example.com:3128");

  settings.bypass = {".example.org", "10.0.0.0/8", "intranet", "<local>"};
  EXPECT_EQ(DescribeProxyRoute(settings, "https://www.example.org/"),
            "Direct (no proxy for this site)");
  EXPECT_EQ(DescribeProxyRoute(settings, "http://10.1.2.3:8080/"),
            "Direct (no proxy for this site)");
  EXPECT_EQ(DescribeProxyRoute(settings, "http://intranet/"),
            "Direct (no proxy for this site)");
  EXPECT_EQ(DescribeProxyRoute(settings, "http://localhost:3000/"),
            "Direct (no proxy for this site)");
  EXPECT_EQ(DescribeProxyRoute(settings, "http://11.1.2.3/"),
            "Through proxy h.example.com:3128");
  EXPECT_EQ(DescribeProxyRoute(settings, "brouk://settings"), "");

  settings.mode = ProxyMode::kPac;
  EXPECT_EQ(DescribeProxyRoute(settings, "https://example.com/"),
            "Proxy chosen by the PAC file");
  settings.mode = ProxyMode::kSsh;
  settings.ssh_host = "jump.example.com";
  EXPECT_EQ(DescribeProxyRoute(settings, "https://example.com/"),
            "Through SSH tunnel jump.example.com");
}

TEST(ProxySettingsTest, KnowsProxyConnectionErrors) {
  EXPECT_TRUE(IsProxyConnectionError(-130));   // ERR_PROXY_CONNECTION_FAILED
  EXPECT_TRUE(IsProxyConnectionError(-111));   // ERR_TUNNEL_CONNECTION_FAILED
  EXPECT_TRUE(IsProxyConnectionError(-120));   // ERR_SOCKS_CONNECTION_FAILED
  EXPECT_FALSE(IsProxyConnectionError(-121));  // Host unreachable via SOCKS.
  EXPECT_FALSE(IsProxyConnectionError(-105));  // ERR_NAME_NOT_RESOLVED
  EXPECT_FALSE(IsProxyConnectionError(0));
}

TEST(ProxySettingsTest, DescribesProxyErrorOfManualProxies) {
  ProfileProxySettings settings;
  settings.mode = ProxyMode::kManual;
  settings.http = ProxyServer{"proxy.example.com", 3128};
  settings.socks = ProxyServer{"127.0.0.1", 1080};
  settings.use_http_for_https = false;
  settings.bypass = {".corp.example"};

  std::optional<ProxyErrorPage> page =
      DescribeProxyError(settings, "http://example.com/", std::nullopt);
  ASSERT_TRUE(page);
  EXPECT_EQ(page->title, "Proxy proxy.example.com:3128 is not reachable");
  EXPECT_NE(page->message.find("nothing was sent directly"), std::string::npos);
  EXPECT_FALSE(page->tunnel);

  // HTTPS has no proxy of its own: the SOCKS proxy.
  page = DescribeProxyError(settings, "https://example.com/", std::nullopt);
  ASSERT_TRUE(page);
  EXPECT_EQ(page->title, "SOCKS proxy 127.0.0.1:1080 is not reachable");

  // Hosts without a proxy keep Chromium's page.
  EXPECT_FALSE(
      DescribeProxyError(settings, "https://a.corp.example/", std::nullopt));

  settings.http.reset();
  settings.socks.reset();
  page = DescribeProxyError(settings, "https://example.com/", std::nullopt);
  ASSERT_TRUE(page);
  EXPECT_EQ(page->title, "No proxy is set for this profile");
}

TEST(ProxySettingsTest, DescribesProxyErrorOfSshTunnels) {
  ProfileProxySettings settings;
  settings.mode = ProxyMode::kSsh;
  settings.ssh_host = "jump.example.com";
  std::optional<ProxyErrorPage> page = DescribeProxyError(
      settings, "https://example.com/",
      TunnelSummary{TunnelState::kFailed, "Connection refused"});
  ASSERT_TRUE(page);
  EXPECT_EQ(page->title, "SSH tunnel jump.example.com is not connected");
  EXPECT_TRUE(page->message.starts_with(
      "ssh could not connect: Connection refused. Show Log"));
  EXPECT_NE(page->message.find("nothing was sent directly"), std::string::npos);
  EXPECT_TRUE(page->tunnel);

  page = DescribeProxyError(settings, "https://example.com/",
                            TunnelSummary{TunnelState::kConnecting, ""});
  ASSERT_TRUE(page);
  EXPECT_TRUE(page->message.starts_with("The tunnel is connecting"));
  page = DescribeProxyError(settings, "https://example.com/",
                            TunnelSummary{TunnelState::kStopped, ""});
  ASSERT_TRUE(page);
  EXPECT_TRUE(page->message.starts_with("The tunnel is disconnected"));

  settings.ssh_host.clear();
  page = DescribeProxyError(settings, "https://example.com/", std::nullopt);
  ASSERT_TRUE(page);
  EXPECT_EQ(page->title, "No SSH host is set for this profile");
  EXPECT_FALSE(page->tunnel);
}

TEST(ProxySettingsTest, KeepsChromiumErrorPageWithoutOwnProxy) {
  ProfileProxySettings settings;
  EXPECT_FALSE(
      DescribeProxyError(settings, "https://example.com/", std::nullopt));
  settings.mode = ProxyMode::kPac;
  settings.pac_url = "https://wpad.example/proxy.pac";
  EXPECT_FALSE(
      DescribeProxyError(settings, "https://example.com/", std::nullopt));
  settings.mode = ProxyMode::kManual;
  settings.http = ProxyServer{"proxy.example.com", 3128};
  EXPECT_FALSE(DescribeProxyError(settings, "brouk://settings/", std::nullopt));
}

}  // namespace
}  // namespace brouk
