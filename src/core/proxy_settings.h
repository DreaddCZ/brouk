#ifndef BROUK_CORE_PROXY_SETTINGS_H_
#define BROUK_CORE_PROXY_SETTINGS_H_

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/result.h"
#include "core/settings.h"
#include "core/ssh_tunnel.h"

namespace brouk {

// Proxy per profile (017). Each profile has its own connection settings, set
// in Brouk as in Firefox: anything but kSystem ignores the OS proxy settings
// (and the proxy a company sets there by group policy).
enum class ProxyMode {
  kSystem,      // The OS proxy settings (default, as today).
  kDirect,      // No proxy, even when the OS has one.
  kAutoDetect,  // WPAD on the current network.
  kManual,      // HTTP, HTTPS and SOCKS v5 proxies given by host and port.
  kPac,         // A proxy auto-config file.
  kSsh,         // `ssh -D` started by Brouk, used as a SOCKS v5 proxy.
};

struct ProxyServer {
  std::string host;  // A name, an IPv4 address, or an IPv6 address in [].
  int port = 0;

  // "host:port".
  std::string ToString() const;
  bool operator==(const ProxyServer& other) const = default;
};

// "proxy.example.com:3128", "10.0.0.1:1080", "[::1]:1080"; spaces around are
// ignored. nullopt for anything else (no scheme, no path, port 1 to 65535).
std::optional<ProxyServer> ParseProxyServer(std::string_view text);

// "No proxy for": hosts, ".example.com" / "*.example.com" (subdomains),
// IP addresses, IP ranges (10.0.0.0/8), optionally with ":port", and
// "<local>" (plain host names), separated by commas or spaces. nullopt if
// an entry is none of these. An empty list is valid.
std::optional<std::vector<std::string>> ParseProxyBypassList(
    std::string_view text);

// A PAC file's address: http(s)://… or file:///…; empty is valid (none).
bool IsValidPacUrl(std::string_view text);

// The file a file:/// PAC address names, percent-decoded ("file:///C:/x.pac"
// is C:/x.pac on Windows); nullopt for other addresses.
std::optional<std::filesystem::path> PacFilePath(std::string_view url);

// Chromium's network service does not load PAC files from file:// URLs, so
// a local PAC file is read here and handed over as a data: URL with the
// script. Other addresses are returned unchanged; so is a file that cannot
// be read (its requests then fail: the PAC file is mandatory). Reads at most
// 1 MiB.
std::string ResolvePacUrl(std::string_view url);

// The SSH destination: "host", "user@host" or a Host alias from the SSH
// config. Never starts with "-", so it cannot be read as an option.
bool IsValidSshHost(std::string_view text);

// The extra ssh options a profile may give, split into arguments. Only
// options that cannot run commands are allowed: -4 -6 -C, -i/-J/-l/-p with a
// value, and -o for a fixed list of keys (never ProxyCommand, LocalCommand,
// KnownHostsCommand, Match …), because profiles can be imported from files
// others wrote (005). Error names the first option that is not allowed.
Result<std::vector<std::string>> ParseSshOptions(std::string_view text);

// When an SSH tunnel stops.
enum class SshStop { kWhenUnused, kIdle, kAtQuit };

// A profile's connection settings, read from its settings
// (network.proxy.*, network.webrtc_proxy_only).
struct ProfileProxySettings {
  ProxyMode mode = ProxyMode::kSystem;
  std::optional<ProxyServer> http;
  bool http_tls = false;  // The HTTP proxy is reached over TLS.
  bool use_http_for_https = true;
  std::optional<ProxyServer> https;
  std::optional<ProxyServer> socks;
  std::string pac_url;
  std::vector<std::string> bypass;
  std::string ssh_host;
  int ssh_port = 0;  // 0: from the SSH config, or 22.
  std::vector<std::string> ssh_options;
  SshStop ssh_stop = SshStop::kWhenUnused;
  int ssh_idle_minutes = 10;
  bool webrtc_proxy_only = true;

  bool operator==(const ProfileProxySettings& other) const = default;
};

// `settings` must be a profile's settings. Values the schema checked are
// trusted; ssh options that are not allowed are left out.
ProfileProxySettings ReadProfileProxySettings(const Settings& settings);

// Whether the profile's requests go through a proxy Brouk was told about,
// so WebRTC is limited and the site info names the proxy.
bool UsesOwnProxy(const ProfileProxySettings& settings);

// Chromium's "proxy" preference of a request context, as plain values (the
// CEF layer turns them into a dictionary).
struct ChromiumProxyConfig {
  std::string mode;    // system, direct, auto_detect, fixed_servers, pac_script
  std::string server;  // fixed_servers: proxy rules
  std::string bypass_list;  // fixed_servers
  std::string pac_url;      // pac_script
  // pac_script: no direct fallback when the PAC file cannot be loaded.
  bool pac_mandatory = false;

  bool operator==(const ChromiumProxyConfig& other) const = default;
};

// `ssh_port` is the local port of the profile's SSH tunnel (kSsh only).
// Never falls back to a direct connection when a proxy is set: no
// "direct://" in the rules, and a mandatory PAC file. A kSsh profile without
// a port, or a kManual one without any server, gets a proxy on port 1 of
// 127.0.0.1, so its requests fail instead of going out directly.
ChromiumProxyConfig ToChromiumProxyConfig(const ProfileProxySettings& settings,
                                          std::optional<int> ssh_port);

// What the address bar's site info says about the route of `url` (an
// http(s) or ws(s) URL) in a profile with these settings, e.g. "Through
// proxy proxy.example.com:3128" or "Through SSH tunnel jump.example.com";
// empty when the profile uses the system settings or no proxy. For a PAC
// file the proxy depends on the file: "Proxy chosen by the PAC file".
std::string DescribeProxyRoute(const ProfileProxySettings& settings,
                               std::string_view url);

// Chromium's errors for a proxy that cannot be reached or refuses the
// connection: ERR_PROXY_CONNECTION_FAILED, ERR_TUNNEL_CONNECTION_FAILED and
// ERR_SOCKS_CONNECTION_FAILED. Brouk shows its own page for them (017).
bool IsProxyConnectionError(int net_error);

// Brouk's page for a tab whose page could not load because its profile's
// proxy or SSH tunnel cannot be reached (017): it says which proxy and that
// nothing went out without it.
struct ProxyErrorPage {
  std::string title;    // "Proxy proxy.example.com:3128 is not reachable".
  std::string message;  // What happened and what to do.
  bool tunnel = false;  // An SSH tunnel: Connect and Show log are offered.

  bool operator==(const ProxyErrorPage& other) const = default;
};

// The state of a profile's SSH tunnel, for its error page.
struct TunnelSummary {
  TunnelState state = TunnelState::kStopped;
  std::string problem;  // Why it failed (kFailed), from ssh's output.
};

// The page for `url` in a profile with these settings; nullopt when the
// profile has no proxy of its own for the URL (system, auto-detect, PAC,
// or a host in "No proxy for"), where Chromium's page stays. `tunnel` is
// the profile's SSH tunnel, if it has one (kSsh).
std::optional<ProxyErrorPage> DescribeProxyError(
    const ProfileProxySettings& settings,
    std::string_view url,
    const std::optional<TunnelSummary>& tunnel);

}  // namespace brouk

#endif  // BROUK_CORE_PROXY_SETTINGS_H_
