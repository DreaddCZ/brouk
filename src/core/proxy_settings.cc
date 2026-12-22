#include "core/proxy_settings.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "core/crypto.h"
#include "core/text_file.h"
#include "core/utf8_path.h"
#include "core/web_origin.h"

namespace brouk {

namespace {

constexpr std::string_view kSpaces = " \t\r\n";

std::string_view Trim(std::string_view text) {
  const std::size_t begin = text.find_first_not_of(kSpaces);
  if (begin == std::string_view::npos) {
    return {};
  }
  const std::size_t end = text.find_last_not_of(kSpaces);
  return text.substr(begin, end - begin + 1);
}

std::string Lower(std::string_view text) {
  std::string out(text);
  std::ranges::transform(out, out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

std::optional<int> ParseNumber(std::string_view text, int min, int max) {
  if (text.empty() || text.size() > 10) {
    return std::nullopt;
  }
  int value = 0;
  const auto [end, error] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc() || end != text.data() + text.size() || value < min ||
      value > max) {
    return std::nullopt;
  }
  return value;
}

bool IsHostNameChar(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' ||
         c == '.' || c == '_';
}

// A DNS name or an IPv4 address (both are labels of name characters).
bool IsHostName(std::string_view host) {
  if (host.empty() || host.size() > 253 || host.front() == '-' ||
      host.front() == '.' || host.find("..") != std::string_view::npos) {
    return false;
  }
  return std::ranges::all_of(host, IsHostNameChar);
}

bool IsIpv6Text(std::string_view text) {
  if (text.empty() || text.size() > 45 ||
      text.find(':') == std::string_view::npos) {
    return false;
  }
  return std::ranges::all_of(text, [](char c) {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0 || c == ':' ||
           c == '.';
  });
}

std::optional<std::array<int, 4>> ParseIpv4(std::string_view text) {
  std::array<int, 4> parts = {};
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const std::size_t dot = text.find('.');
    const bool last = i + 1 == parts.size();
    if (last != (dot == std::string_view::npos)) {
      return std::nullopt;
    }
    std::optional<int> part =
        ParseNumber(last ? text : text.substr(0, dot), 0, 255);
    if (!part) {
      return std::nullopt;
    }
    parts[i] = *part;
    if (!last) {
      text.remove_prefix(dot + 1);
    }
  }
  return parts;
}

std::uint32_t Ipv4Value(const std::array<int, 4>& parts) {
  std::uint32_t value = 0;
  for (int part : parts) {
    value = (value << 8U) | static_cast<std::uint32_t>(part);
  }
  return value;
}

// One "No proxy for" entry, see ParseProxyBypassList.
bool IsBypassEntry(std::string_view entry) {
  if (entry == "<local>") {
    return true;
  }
  if (entry.size() > 260) {
    return false;
  }
  // An IP range: address/bits.
  if (const std::size_t slash = entry.find('/');
      slash != std::string_view::npos) {
    std::string_view address = entry.substr(0, slash);
    std::string_view bits = entry.substr(slash + 1);
    if (ParseIpv4(address)) {
      return ParseNumber(bits, 0, 32).has_value();
    }
    if (address.size() > 2 && address.front() == '[' && address.back() == ']') {
      address = address.substr(1, address.size() - 2);
    }
    return IsIpv6Text(address) && ParseNumber(bits, 0, 128).has_value();
  }
  if (entry.front() == '[') {
    const std::size_t close = entry.find(']');
    if (close == std::string_view::npos ||
        !IsIpv6Text(entry.substr(1, close - 1))) {
      return false;
    }
    std::string_view rest = entry.substr(close + 1);
    return rest.empty() ||
           (rest.front() == ':' && ParseNumber(rest.substr(1), 1, 65535));
  }
  std::string_view host = entry;
  if (const std::size_t colon = host.rfind(':');
      colon != std::string_view::npos) {
    if (!ParseNumber(host.substr(colon + 1), 1, 65535)) {
      return false;
    }
    host = host.substr(0, colon);
  }
  if (host.starts_with("*.")) {
    host.remove_prefix(2);
  } else if (host.starts_with(".")) {
    host.remove_prefix(1);
  }
  return IsHostName(host);
}

// Splits on commas, semicolons and spaces; empty parts are dropped.
std::vector<std::string_view> SplitList(std::string_view text) {
  std::vector<std::string_view> parts;
  std::size_t start = 0;
  for (std::size_t i = 0; i <= text.size(); ++i) {
    if (i == text.size() || text[i] == ',' || text[i] == ';' ||
        kSpaces.find(text[i]) != std::string_view::npos) {
      if (i > start) {
        parts.push_back(text.substr(start, i - start));
      }
      start = i + 1;
    }
  }
  return parts;
}

// -o keys that only change how ssh connects and authenticates; none of them
// runs a command.
constexpr std::array<std::string_view, 24> kAllowedSshConfigKeys = {
    "addressfamily",
    "batchmode",
    "certificatefile",
    "compression",
    "connectionattempts",
    "connecttimeout",
    "hostkeyalias",
    "hostname",
    "identitiesonly",
    "identityfile",
    "kbdinteractiveauthentication",
    "passwordauthentication",
    "port",
    "preferredauthentications",
    "proxyjump",
    "pubkeyauthentication",
    "serveralivecountmax",
    "serveraliveinterval",
    "stricthostkeychecking",
    "tcpkeepalive",
    "updatehostkeys",
    "user",
    "userknownhostsfile",
    "verifyhostkeydns",
};

bool IsSafeOptionValue(std::string_view value) {
  return !value.empty() && value.front() != '-' && value.size() <= 1024 &&
         std::ranges::none_of(value, [](char c) {
           return static_cast<unsigned char>(c) < 0x20;
         });
}

// The hosts of -J and ProxyJump: "[user@]host[:port]" or an ssh:// address,
// several separated by commas. ssh puts them into a command line it gives to
// the shell, so nothing but host names may pass.
bool IsValidJumpList(std::string_view text) {
  while (true) {
    const std::size_t comma = text.find(',');
    std::string_view host = text.substr(0, comma);
    constexpr std::string_view kScheme = "ssh://";
    if (host.starts_with(kScheme)) {
      host.remove_prefix(kScheme.size());
      if (host.ends_with('/')) {
        host.remove_suffix(1);
      }
    }
    // A colon is the port's unless it is inside [an IPv6 address].
    if (const std::size_t colon = host.rfind(':');
        colon != std::string_view::npos &&
        host.find(']', colon) == std::string_view::npos) {
      if (!ParseNumber(host.substr(colon + 1), 1, 65535)) {
        return false;
      }
      host = host.substr(0, colon);
    }
    if (!IsValidSshHost(host)) {
      return false;
    }
    if (comma == std::string_view::npos) {
      return true;
    }
    text.remove_prefix(comma + 1);
  }
}

bool IsAllowedSshConfig(std::string_view key_value) {
  const std::size_t equals = key_value.find('=');
  if (equals == std::string_view::npos) {
    return false;
  }
  const std::string key = Lower(Trim(key_value.substr(0, equals)));
  const std::string_view value = Trim(key_value.substr(equals + 1));
  return std::ranges::find(kAllowedSshConfigKeys, key) !=
             kAllowedSshConfigKeys.end() &&
         IsSafeOptionValue(value) &&
         (key != "proxyjump" || IsValidJumpList(value));
}

std::optional<ProxyServer> ServerSetting(const Settings& settings,
                                         std::string_view key) {
  return ParseProxyServer(settings.GetString(key));
}

ProxyMode ModeOf(std::string_view text) {
  if (text == "direct") {
    return ProxyMode::kDirect;
  }
  if (text == "auto_detect") {
    return ProxyMode::kAutoDetect;
  }
  if (text == "manual") {
    return ProxyMode::kManual;
  }
  if (text == "pac") {
    return ProxyMode::kPac;
  }
  if (text == "ssh") {
    return ProxyMode::kSsh;
  }
  return ProxyMode::kSystem;
}

std::string JoinBypass(const std::vector<std::string>& bypass) {
  std::string out;
  for (const std::string& entry : bypass) {
    if (!out.empty()) {
      out += ',';
    }
    out += entry;
  }
  return out;
}

// Whether `host` is in the profile's "No proxy for" list, or is a loopback
// host that is never proxied. Only for the site info; Chromium decides
// itself for the requests.
bool IsBypassed(const std::vector<std::string>& bypass, std::string_view host) {
  if (host == "localhost" || host.ends_with(".localhost") || host == "[::1]" ||
      host.starts_with("127.")) {
    return true;
  }
  const std::optional<std::array<int, 4>> ip = ParseIpv4(host);
  for (const std::string& raw : bypass) {
    std::string_view entry = raw;
    if (entry == "<local>") {
      if (!ip && host.find('.') == std::string_view::npos &&
          host.find(':') == std::string_view::npos) {
        return true;
      }
      continue;
    }
    if (const std::size_t slash = entry.find('/');
        slash != std::string_view::npos) {
      const std::optional<std::array<int, 4>> net =
          ParseIpv4(entry.substr(0, slash));
      const std::optional<int> bits =
          ParseNumber(entry.substr(slash + 1), 0, 32);
      if (ip && net && bits) {
        const std::uint32_t mask =
            *bits == 0
                ? 0U
                : ~std::uint32_t{0} << (32U - static_cast<unsigned>(*bits));
        if ((Ipv4Value(*ip) & mask) == (Ipv4Value(*net) & mask)) {
          return true;
        }
      }
      continue;
    }
    if (entry.front() != '[') {
      if (const std::size_t colon = entry.rfind(':');
          colon != std::string_view::npos) {
        entry = entry.substr(0, colon);  // The site info ignores ports.
      }
    }
    const std::string pattern = Lower(entry);
    if (pattern.starts_with("*.") || pattern.starts_with(".")) {
      const std::string suffix =
          pattern.substr(pattern.front() == '*' ? 1 : 0);  // ".example.com"
      if (host.ends_with(suffix)) {
        return true;
      }
    } else if (host == pattern) {
      return true;
    }
  }
  return false;
}

}  // namespace

std::string ProxyServer::ToString() const {
  return host + ":" + std::to_string(port);
}

std::optional<ProxyServer> ParseProxyServer(std::string_view text) {
  text = Trim(text);
  const std::size_t colon = text.rfind(':');
  if (colon == std::string_view::npos) {
    return std::nullopt;
  }
  std::string_view host = text.substr(0, colon);
  std::optional<int> port = ParseNumber(text.substr(colon + 1), 1, 65535);
  if (!port) {
    return std::nullopt;
  }
  if (host.size() > 2 && host.front() == '[' && host.back() == ']') {
    if (!IsIpv6Text(host.substr(1, host.size() - 2))) {
      return std::nullopt;
    }
  } else if (!IsHostName(host)) {
    return std::nullopt;
  }
  return ProxyServer{Lower(host), *port};
}

std::optional<std::vector<std::string>> ParseProxyBypassList(
    std::string_view text) {
  std::vector<std::string> entries;
  for (std::string_view part : SplitList(text)) {
    if (!IsBypassEntry(part)) {
      return std::nullopt;
    }
    entries.emplace_back(part == "<local>" ? std::string(part) : Lower(part));
  }
  return entries;
}

bool IsValidPacUrl(std::string_view text) {
  if (text.empty()) {
    return true;
  }
  if (text.size() > 2048 || std::ranges::any_of(text, [](char c) {
        return static_cast<unsigned char>(c) <= 0x20;
      })) {
    return false;
  }
  const std::string lower = Lower(text);
  if (lower.starts_with("file:///")) {
    return lower.size() > 8;
  }
  for (std::string_view scheme : {"http://", "https://"}) {
    if (lower.starts_with(scheme)) {
      std::string_view rest = std::string_view(lower).substr(scheme.size());
      const std::size_t end = rest.find_first_of("/?#");
      std::string_view authority = rest.substr(0, end);
      if (const std::size_t at = authority.rfind('@');
          at != std::string_view::npos) {
        authority.remove_prefix(at + 1);
      }
      if (authority.empty()) {
        return false;
      }
      if (authority.front() == '[') {
        return authority.find(']') != std::string_view::npos;
      }
      return !authority.empty() &&
             (IsHostName(authority) || ParseProxyServer(authority));
    }
  }
  return false;
}

std::optional<std::filesystem::path> PacFilePath(std::string_view url) {
  constexpr std::string_view kPrefix = "file://";
  if (url.size() <= kPrefix.size() + 1 ||
      Lower(url.substr(0, kPrefix.size())) != kPrefix ||
      url[kPrefix.size()] != '/') {
    return std::nullopt;
  }
  std::string_view encoded = url.substr(kPrefix.size());
  std::string path;
  for (std::size_t i = 0; i < encoded.size(); ++i) {
    if (encoded[i] == '%' && i + 2 < encoded.size()) {
      int value = 0;
      const char* begin = encoded.data() + i + 1;
      const auto [end, error] = std::from_chars(begin, begin + 2, value, 16);
      if (error != std::errc() || end != begin + 2) {
        return std::nullopt;
      }
      path += static_cast<char>(value);
      i += 2;
    } else if (encoded[i] == '?' || encoded[i] == '#') {
      break;
    } else {
      path += encoded[i];
    }
  }
  if (path.find('\0') != std::string::npos) {
    return std::nullopt;
  }
  // "/C:/x.pac" is a Windows drive path.
  if (path.size() >= 3 && path[0] == '/' &&
      std::isalpha(static_cast<unsigned char>(path[1])) != 0 &&
      path[2] == ':') {
    path.erase(0, 1);
  }
  return PathFromUtf8(path);
}

std::string ResolvePacUrl(std::string_view url) {
  const std::optional<std::filesystem::path> path = PacFilePath(url);
  if (!path) {
    return std::string(url);
  }
  constexpr std::uintmax_t kMaxPacBytes = std::uintmax_t{1024} * 1024;
  Result<std::string> script = ReadTextFile(*path, kMaxPacBytes);
  if (!script) {
    return std::string(url);
  }
  return "data:application/x-ns-proxy-autoconfig;base64," +
         Base64Encode(script.value());
}

bool IsValidSshHost(std::string_view text) {
  if (text.empty() || text.size() > 255 || text.front() == '-') {
    return false;
  }
  std::string_view host = text;
  if (const std::size_t at = text.rfind('@'); at != std::string_view::npos) {
    std::string_view user = text.substr(0, at);
    if (user.empty() || !std::ranges::all_of(user, IsHostNameChar)) {
      return false;
    }
    host = text.substr(at + 1);
  }
  if (host.size() > 2 && host.front() == '[' && host.back() == ']') {
    return IsIpv6Text(host.substr(1, host.size() - 2));
  }
  return IsHostName(host);
}

Result<std::vector<std::string>> ParseSshOptions(std::string_view text) {
  std::vector<std::string_view> tokens;
  std::size_t start = 0;
  for (std::size_t i = 0; i <= text.size(); ++i) {
    if (i == text.size() || kSpaces.find(text[i]) != std::string_view::npos) {
      if (i > start) {
        tokens.push_back(text.substr(start, i - start));
      }
      start = i + 1;
    }
  }
  std::vector<std::string> args;
  auto not_allowed = [](std::string_view option) {
    return Error{"ssh option " + std::string(option) +
                 " is not allowed here; put it in your SSH config instead"};
  };
  for (std::size_t i = 0; i < tokens.size(); ++i) {
    const std::string_view token = tokens[i];
    if (token == "-4" || token == "-6" || token == "-C") {
      args.emplace_back(token);
      continue;
    }
    const bool takes_value = token == "-i" || token == "-J" || token == "-l" ||
                             token == "-p" || token == "-o";
    if (takes_value) {
      if (i + 1 >= tokens.size() || !IsSafeOptionValue(tokens[i + 1])) {
        return Error{"ssh option " + std::string(token) + " needs a value"};
      }
      const std::string_view value = tokens[i + 1];
      if (token == "-p" && !ParseNumber(value, 1, 65535)) {
        return Error{"ssh option -p needs a port number"};
      }
      if (token == "-J" && !IsValidJumpList(value)) {
        return Error{"ssh option -J needs a host such as me@jump.example.com"};
      }
      if (token == "-o" && !IsAllowedSshConfig(value)) {
        return not_allowed("-o " + std::string(value));
      }
      args.emplace_back(token);
      args.emplace_back(value);
      ++i;
      continue;
    }
    if (token.starts_with("-o") && IsAllowedSshConfig(token.substr(2))) {
      args.emplace_back("-o");
      args.emplace_back(token.substr(2));
      continue;
    }
    return not_allowed(token);
  }
  return args;
}

ProfileProxySettings ReadProfileProxySettings(const Settings& settings) {
  ProfileProxySettings out;
  out.mode = ModeOf(settings.GetString("network.proxy.mode"));
  out.http = ServerSetting(settings, "network.proxy.http");
  out.http_tls = settings.GetBool("network.proxy.http_tls");
  out.use_http_for_https = settings.GetBool("network.proxy.use_http_for_https");
  out.https = ServerSetting(settings, "network.proxy.https");
  out.socks = ServerSetting(settings, "network.proxy.socks");
  out.pac_url = settings.GetString("network.proxy.pac_url");
  out.bypass = ParseProxyBypassList(settings.GetString("network.proxy.bypass"))
                   .value_or(std::vector<std::string>{});
  out.ssh_host = settings.GetString("network.proxy.ssh_host");
  out.ssh_port = static_cast<int>(settings.GetInt("network.proxy.ssh_port"));
  Result<std::vector<std::string>> options =
      ParseSshOptions(settings.GetString("network.proxy.ssh_options"));
  if (options) {
    out.ssh_options = std::move(options).value();
  }
  const std::string& stop = settings.GetString("network.proxy.ssh_stop");
  out.ssh_stop = stop == "idle"      ? SshStop::kIdle
                 : stop == "at_quit" ? SshStop::kAtQuit
                                     : SshStop::kWhenUnused;
  out.ssh_idle_minutes =
      static_cast<int>(settings.GetInt("network.proxy.ssh_idle_minutes"));
  out.webrtc_proxy_only = settings.GetBool("network.webrtc_proxy_only");
  return out;
}

bool UsesOwnProxy(const ProfileProxySettings& settings) {
  return settings.mode == ProxyMode::kManual ||
         settings.mode == ProxyMode::kPac || settings.mode == ProxyMode::kSsh;
}

ChromiumProxyConfig ToChromiumProxyConfig(const ProfileProxySettings& settings,
                                          std::optional<int> ssh_port) {
  // Nothing listens on port 1: requests fail instead of going direct.
  constexpr std::string_view kNowhere = "socks5://127.0.0.1:1";
  ChromiumProxyConfig out;
  switch (settings.mode) {
    case ProxyMode::kSystem:
      out.mode = "system";
      return out;
    case ProxyMode::kDirect:
      out.mode = "direct";
      return out;
    case ProxyMode::kAutoDetect:
      out.mode = "auto_detect";
      return out;
    case ProxyMode::kPac:
      if (settings.pac_url.empty()) {
        out.mode = "fixed_servers";
        out.server = kNowhere;
        return out;
      }
      out.mode = "pac_script";
      out.pac_url = settings.pac_url;
      out.pac_mandatory = true;
      return out;
    case ProxyMode::kSsh:
      out.mode = "fixed_servers";
      out.server = ssh_port ? "socks5://127.0.0.1:" + std::to_string(*ssh_port)
                            : std::string(kNowhere);
      out.bypass_list = JoinBypass(settings.bypass);
      return out;
    case ProxyMode::kManual:
      break;
  }
  out.mode = "fixed_servers";
  out.bypass_list = JoinBypass(settings.bypass);
  // Chromium's proxy rules: per scheme, and "socks=" for every scheme
  // without its own proxy (as Firefox uses the SOCKS host).
  std::string rules;
  auto add = [&rules](std::string_view scheme, const std::string& proxy) {
    if (!rules.empty()) {
      rules += ';';
    }
    rules += std::string(scheme) + "=" + proxy;
  };
  std::optional<std::string> http;
  if (settings.http) {
    http = (settings.http_tls ? "https://" : "") + settings.http->ToString();
    add("http", *http);
  }
  if (settings.use_http_for_https && http) {
    add("https", *http);
  } else if (settings.https) {
    add("https", settings.https->ToString());
  }
  if (settings.socks) {
    add("socks", "socks5://" + settings.socks->ToString());
  }
  out.server = rules.empty() ? std::string(kNowhere) : rules;
  return out;
}

namespace {

// Where a request for a URL goes in a profile with its own proxy.
struct Route {
  enum class Kind {
    kNone,      // Not a web URL, or the profile has no proxy of its own.
    kPac,       // Chosen by the PAC file.
    kBypassed,  // A host in "No proxy for".
    kSsh,       // The SSH tunnel.
    kProxy,     // The HTTP or HTTPS proxy in `server`.
    kSocks,     // The SOCKS proxy in `server`.
    kNoScheme,  // Direct: proxies are set, but none for this scheme.
    kNowhere,   // No proxy set at all: requests fail.
  };
  Kind kind = Kind::kNone;
  ProxyServer server;
  bool secure = false;
};

Route RouteOf(const ProfileProxySettings& settings, std::string_view url) {
  Route route;
  if (!UsesOwnProxy(settings)) {
    return route;
  }
  std::string normalized(url);
  if (normalized.starts_with("wss://")) {
    normalized.replace(0, 3, "https");
  } else if (normalized.starts_with("ws://")) {
    normalized.replace(0, 2, "http");
  }
  const std::optional<std::string> origin = WebOriginOf(normalized);
  if (!origin) {
    return route;
  }
  route.secure = SchemeOfOrigin(*origin) == "https";
  if (settings.mode == ProxyMode::kPac) {
    route.kind = Route::Kind::kPac;
    return route;
  }
  if (IsBypassed(settings.bypass, HostOfOrigin(*origin))) {
    route.kind = Route::Kind::kBypassed;
    return route;
  }
  if (settings.mode == ProxyMode::kSsh) {
    route.kind = Route::Kind::kSsh;
    return route;
  }
  const std::optional<ProxyServer>& scheme_proxy =
      route.secure
          ? (settings.use_http_for_https && settings.http ? settings.http
                                                          : settings.https)
          : settings.http;
  if (scheme_proxy) {
    route.kind = Route::Kind::kProxy;
    route.server = *scheme_proxy;
  } else if (settings.socks) {
    route.kind = Route::Kind::kSocks;
    route.server = *settings.socks;
  } else if (settings.http || settings.https) {
    route.kind = Route::Kind::kNoScheme;
  } else {
    route.kind = Route::Kind::kNowhere;
  }
  return route;
}

}  // namespace

std::string DescribeProxyRoute(const ProfileProxySettings& settings,
                               std::string_view url) {
  const Route route = RouteOf(settings, url);
  switch (route.kind) {
    case Route::Kind::kNone:
      return {};
    case Route::Kind::kPac:
      return "Proxy chosen by the PAC file";
    case Route::Kind::kBypassed:
      return "Direct (no proxy for this site)";
    case Route::Kind::kSsh:
      return "Through SSH tunnel " + settings.ssh_host;
    case Route::Kind::kProxy:
      return "Through proxy " + route.server.ToString();
    case Route::Kind::kSocks:
      return "Through SOCKS proxy " + route.server.ToString();
    case Route::Kind::kNoScheme:
      return "Direct (no proxy for " +
             std::string(route.secure ? "HTTPS" : "HTTP") + ")";
    case Route::Kind::kNowhere:
      break;
  }
  return "Through proxy (none set: pages do not load)";
}

bool IsProxyConnectionError(int net_error) {
  // From Chromium's net_error_list.h (CEF's cef_net_error_list.h).
  constexpr int kTunnelConnectionFailed = -111;
  constexpr int kSocksConnectionFailed = -120;
  constexpr int kProxyConnectionFailed = -130;
  return net_error == kTunnelConnectionFailed ||
         net_error == kSocksConnectionFailed ||
         net_error == kProxyConnectionFailed;
}

namespace {

// What the error page says about the tunnel's state.
std::string TunnelStateText(const std::optional<TunnelSummary>& tunnel) {
  if (!tunnel) {
    return "The tunnel is not running.";
  }
  switch (tunnel->state) {
    case TunnelState::kStopped:
      return "The tunnel is disconnected. Connect starts it.";
    case TunnelState::kConnecting:
      return "The tunnel is connecting; the page loads again once it is up.";
    case TunnelState::kConnected:
      return "The tunnel is connected now; try again.";
    case TunnelState::kFailed:
      break;
  }
  std::string problem = tunnel->problem;
  while (!problem.empty() && (problem.back() == '.' || problem.back() == ' ')) {
    problem.pop_back();
  }
  return problem.empty()
             ? std::string("ssh could not connect. Show Log has its output.")
             : "ssh could not connect: " + problem +
                   ". Show Log has its output.";
}

}  // namespace

std::optional<ProxyErrorPage> DescribeProxyError(
    const ProfileProxySettings& settings,
    std::string_view url,
    const std::optional<TunnelSummary>& tunnel) {
  constexpr std::string_view kNothingDirect =
      " Brouk does not send this profile's requests without it, so nothing "
      "was sent directly.";
  const Route route = RouteOf(settings, url);
  ProxyErrorPage page;
  switch (route.kind) {
    case Route::Kind::kNone:
    case Route::Kind::kPac:
    case Route::Kind::kBypassed:
    case Route::Kind::kNoScheme:
      return std::nullopt;
    case Route::Kind::kSsh:
      if (settings.ssh_host.empty()) {
        page.title = "No SSH host is set for this profile";
        page.message =
            "Set the SSH host in the profile's connection settings." +
            std::string(kNothingDirect);
        return page;
      }
      page.title = "SSH tunnel " + settings.ssh_host + " is not connected";
      page.message = TunnelStateText(tunnel) +
                     " This profile's pages go through the tunnel." +
                     std::string(kNothingDirect);
      page.tunnel = true;
      return page;
    case Route::Kind::kProxy:
    case Route::Kind::kSocks:
      page.title =
          std::string(route.kind == Route::Kind::kSocks ? "SOCKS proxy "
                                                        : "Proxy ") +
          route.server.ToString() + " is not reachable";
      page.message =
          "The proxy did not answer or refused the connection. Check that it "
          "is running, or change the profile's connection settings." +
          std::string(kNothingDirect);
      return page;
    case Route::Kind::kNowhere:
      break;
  }
  page.title = "No proxy is set for this profile";
  page.message =
      "The profile is set to use a manual proxy, but none is given. Set one "
      "in the profile's connection settings." +
      std::string(kNothingDirect);
  return page;
}

}  // namespace brouk
