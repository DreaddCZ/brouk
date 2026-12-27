# 017 – Proxy per profile

- **Status:** in-progress
- **Priority:** P2
- **Depends on:** 004, 005; works with 010

## Goal

Reach a client's internal sites **from one profile only**, without connecting the whole computer to the client's VPN. The user runs the client's VPN in a local container (for example Docker) that offers a proxy, or reaches the client's network through an SSH jump host. Brouk only has to send one profile's traffic to that proxy or tunnel. Other profiles, other apps and the OS stay on the normal network.

The proxy belongs to the profile and is set in Brouk, **as in Firefox**: it does not come from the OS proxy settings and cannot be overridden by Chrome group policies. (Chrome always uses the system proxy settings, which companies set by group policy, so a per-profile proxy is not possible there.)

Running VPN clients inside Brouk (the earlier plan for this spec) is dropped: it needed a different tool per VPN type, and some types cannot run without admin rights.

## Description

### Connection settings of a profile

Each profile has its own **connection settings**, chosen in the profile's settings and in the profile manager. The choices follow Firefox's "Connection Settings":

- **Use system proxy settings** (default) — as today: the OS proxy settings, including a proxy set by the company.
- **No proxy** — always connect directly, even when the OS has a proxy set.
- **Auto-detect proxy settings** — WPAD on the current network.
- **Manual proxy configuration:**
  - HTTP proxy host and port, with "Also use this proxy for HTTPS";
  - HTTPS proxy host and port (when not the same as HTTP);
  - SOCKS host and port (SOCKS v5).
  - Proxy type HTTP or HTTPS (TLS to the proxy) for the HTTP proxy.
- **Automatic proxy configuration URL** — a PAC file, from `http(s)://` or a local `file://` path. This is how only some hosts of a profile go through the proxy (split routing).
- **SSH tunnel** — Brouk starts `ssh -D` to a host and uses it as the profile's SOCKS proxy (below). Firefox has no such option; it saves running `ssh -D` by hand.

For Manual, PAC and SSH tunnel:

- **No proxy for:** a list of hosts, domains (`.example.com`), IP addresses and ranges (`10.0.0.0/8`) that connect directly. `localhost` and loopback addresses never go through the proxy, as in Firefox and Chrome.
- Only that profile's tabs, downloads, DevTools requests (006) and Brouk's own requests for that profile use the setting. Other profiles in the same window keep theirs.

### Independent of the OS and of policies

- A profile's setting other than "Use system proxy settings" ignores the OS proxy settings (macOS Network settings, Windows proxy settings and the proxy set there by group policy) and proxy environment variables.
- Brouk does not read Chrome or Chromium group policies (it never enables CEF's policy support), so a company policy such as `ProxySettings` for Chrome does not change Brouk's proxy.
- Brouk never passes global proxy switches (`--proxy-server`, `--no-proxy-server`, `--proxy-pac-url`) that would override every profile.

### SSH tunnel

- Settings: host (a name from the user's SSH config, or `user@host` and port) and, optionally, extra `ssh` options.
- Brouk runs the system's OpenSSH client (built into macOS and Windows 10 and later) as `ssh -N -D 127.0.0.1:<port>` with a free port it chooses. It uses the user's SSH config, keys and agent; the path of `ssh` can be set in settings.
- Prompts from `ssh` (key passphrase, password, one-time code, confirming an unknown host key with its fingerprint) are shown in a native dialog anchored to the profile's window. Brouk does not store SSH passwords or passphrases.
- The tunnel starts **when the profile first needs the network** (the first tab or request of that profile) and stops when the last tab of the profile closes, or after a set idle time, or at quit.
- It can be connected, disconnected and reconnected by hand from the profile group's menu in the tab strip and from the Profiles menu.
- When `ssh` exits unexpectedly, Brouk reconnects: up to 3 tries with increasing delays, then it stops and shows the failure with the output of `ssh`.
- Quitting Brouk, or Brouk crashing, stops every `ssh` it started.

### Status

- The address bar's site info (012) says "Through proxy <host:port>" or "Through SSH tunnel <host>" for tabs of a profile with a manual, PAC-chosen or SSH route.
- For an SSH tunnel, the profile's tab group label shows its state with a small icon: connecting, connected, failed, disconnected. Hover shows the host and, when connected, how long it has been up.

### Never leak past the proxy

- **Fail closed:** with Manual or SSH tunnel, when the proxy cannot be reached the profile's requests are **not** sent directly. The tab shows a Brouk error page: "Proxy <host:port> is not reachable" (or "SSH tunnel <host> is not connected", with **Connect** and **Show log**). There is no fallback to a direct connection. With a PAC file, its own `DIRECT` fallbacks apply.
- **DNS** of proxied requests is always resolved on the proxy side, for SOCKS v5 and for HTTP/HTTPS proxies alike, so internal names like `jira.client.local` work and lookups do not leak to the local DNS. There is no toggle like Firefox's "Proxy DNS when using SOCKS v5": it is always on. Only hosts in "No proxy for" and `DIRECT` results of a PAC file are resolved locally. Secure DNS (007) does not apply to proxied requests.
- **WebRTC** in a profile with a Manual, PAC or SSH route only uses the proxy (Chromium's `disable_non_proxied_udp`), so pages cannot see the local address. It can be switched off per profile, for example for video calls that need UDP.
- Prefetch, preconnect and other background requests of the profile use the route like every other request.

### Proxy sign-in

- When an HTTP or HTTPS proxy asks for a user name and password, Brouk shows its sign-in dialog (012) and can save them in the OS credential store — macOS Keychain or Windows Credential Manager — never in YAML files. SOCKS proxies with a password are not supported (Chromium cannot sign in to them).

### With link routing (010)

- Routing rules can send a client's hosts to the profile that reaches them, so a link to `https://jira.client.local` from Outlook or Teams opens in that profile, and its SSH tunnel connects on demand.

## Acceptance criteria

- [ ] Each profile's connection setting can be set to system, no proxy, auto-detect, manual (HTTP, HTTPS, SOCKS v5), PAC URL or SSH tunnel; system is the default.
- [ ] Sites opened in a profile with a manual SOCKS v5 proxy (for example a container running a VPN client and a SOCKS server) are reached through it (the "what is my IP" check shows the proxy's address); at the same time, sites opened in another profile in the same window show the normal address.
- [ ] The same works with an HTTP proxy and with a PAC file.
- [ ] Hosts in "No proxy for" connect directly; `localhost` is never proxied.
- [ ] With an OS proxy set (macOS Network settings, Windows proxy settings), a profile set to "No proxy" or to a manual proxy does not use the OS proxy, and a profile set to "Use system proxy settings" does.
- [ ] A Chrome `ProxySettings` policy set on the computer (macOS configuration profile for `com.google.Chrome`, Windows registry under `SOFTWARE\Policies\Google\Chrome` and `SOFTWARE\Policies\Chromium`) has no effect on Brouk's profiles.
- [ ] Other apps on the computer (for example `curl` in Terminal or PowerShell) are not affected by a profile's setting.
- [ ] An internal host name that only the proxy side can resolve opens in a profile with a SOCKS v5 proxy and does not resolve in other profiles.
- [ ] An SSH tunnel profile starts `ssh -D` on first use, the page loads once it is up, and the tunnel stops when the profile's last tab closes.
- [ ] A key passphrase, a password and an unknown host key from `ssh` are asked for in a native dialog.
- [ ] When the `ssh` process is killed, Brouk reconnects automatically, and after 3 failed tries it shows the failure with the output of `ssh`.
- [ ] Quitting Brouk, or Brouk crashing, leaves no `ssh` process it started running.
- [ ] While a manual proxy or an SSH tunnel is unreachable, every request of the profile shows the "not reachable" or "not connected" page; no request of the profile reaches the network directly (checked with a packet capture or a firewall log).
- [ ] WebRTC in a proxied profile does not reveal the local IP address (WebRTC leak test page), unless switched off for the profile.
- [ ] An HTTP proxy asking for a password shows the sign-in dialog, and saved proxy credentials are kept only in the OS credential store.
- [ ] The site info shows the proxy or tunnel of the current tab; the tab group of an SSH tunnel profile shows its state and has connect, disconnect and reconnect.
- [ ] Downloads started in a proxied profile go through its proxy.
- [ ] Profile export (005) includes the connection settings without passwords.
- [ ] Everything above works on macOS and Windows.
- [ ] Help describes the connection settings and an example of a VPN in a local container. (after 016)

## Out of scope

- Running VPN clients (OpenConnect, OpenVPN, WireGuard, IPsec) inside or by Brouk, and native OS VPNs or vendor VPN apps.
- Starting, stopping or managing containers. The user runs the container; Brouk only connects to its proxy.
- SOCKS v4 and SOCKS proxies with a user name and password.
- A proxy for the whole computer or for other apps.
- Several proxies in one profile at the same time, other than what a PAC file chooses.
- Non-web traffic started from a page, such as an RDP or SSH client opened by a link.
- Mobile.

## Configuration

Global (`settings.yaml`):

- `network.ssh_path`: path of `ssh`; empty (default): found automatically.

Per profile (`profiles/<id>/settings.yaml`), as the settings files store them (flat keys, like every other setting):

- `network.proxy.mode`: `system` (default), `direct`, `auto_detect`, `manual`, `pac`, `ssh`.
- Manual: `network.proxy.http` (`host:port`), `network.proxy.http_tls` (default false: the HTTP proxy is reached over TLS), `network.proxy.use_http_for_https` (default true), `network.proxy.https` (`host:port`), `network.proxy.socks` (`host:port`).
- PAC: `network.proxy.pac_url`.
- SSH tunnel: `network.proxy.ssh_host`, `network.proxy.ssh_port` (0: from the SSH config), `network.proxy.ssh_options` (optional extra arguments), `network.proxy.ssh_stop` (`when_unused` default / `idle` / `at_quit`), `network.proxy.ssh_idle_minutes` (default 10).
- `network.proxy.bypass`: hosts, domains and IP ranges, comma-separated (for `manual` and `ssh`).
- `network.webrtc_proxy_only`: default true (for `manual`, `pac`, `ssh`).

Proxy passwords are stored in the OS credential store, not in these files.

## Open questions

None.

## Notes

- 2026-12-15 (user's decision): the spec was rewritten. The VPN-per-profile design (VPN clients as user-space helpers, `brouk-vpn` with OpenVPN 3 core, a VM for IPsec) was too complicated; the user runs VPNs in a local container with a proxy instead, and Brouk offers a proxy or an SSH tunnel per profile. The proxy must work as in Firefox (own setting, not the system's, not overridable by group policy), not as in Chrome. The earlier research is in the git history of `specs/017-profile-vpn.md`.
- Choices following Firefox (rule 4 in `CLAUDE.md`): the list of modes and the default "Use system proxy settings"; "Also use this proxy for HTTPS"; "No proxy for" with `localhost` always direct. Differences: SOCKS v5 only (Chromium cannot sign in to SOCKS, and SOCKS v4 resolves names locally); SOCKS v5 always resolves names on the proxy side (Firefox's "Proxy DNS when using SOCKS v5", always on); the SSH tunnel mode is Brouk's own. WebRTC proxy-only by default is Brouk's choice, to keep the local address hidden in proxied profiles.
- Implementation hints, to be verified against the CEF headers before use (`CLAUDE.md`):
  - Chromium's `proxy` preference belongs to the profile, so it is set per request context with `CefRequestContext::SetPreference("proxy", …)` on the UI thread: modes `system`, `direct`, `auto_detect`, `fixed_servers` (server string like `http=host:port;https=host:port;socks=socks5://host:port`, `bypass_list`), `pac_script` (`pac_url`). Check that it works for Alloy-style browsers with the Chrome bootstrap, and that changing it takes effect without a restart.
  - Policies: CEF reads platform policies only when `CefSettings.chrome_policy_id` is set (`include/internal/cef_types.h`); Brouk leaves it empty and must keep doing so. A test should assert this. With no policy, `CanSetPreference("proxy")` is true.
  - WebRTC: preference `webrtc.ip_handling_policy` = `disable_non_proxied_udp` on the request context.
  - Fail closed: Chromium does not fall back to direct for `fixed_servers` unless `direct://` is listed; Brouk never adds it. Brouk's error page replaces `ERR_PROXY_CONNECTION_FAILED` / `ERR_TUNNEL_CONNECTION_FAILED` / `ERR_SOCKS_CONNECTION_FAILED`.
  - QUIC is not used through a proxy, so HTTP/3 falls back to HTTP/2 in proxied profiles.
  - Proxy authentication: `CefRequestHandler::GetAuthCredentials` with `isProxy` true.
  - SSH tunnel: supervision (start, health check by connecting to the port, restart with back-off, stop, log) is portable core code in `src/core/`, tested on Linux with a fake `ssh`. Starting processes goes through a platform interface; on macOS the child ends with Brouk (for example a pipe whose closing ends it, or a kqueue watcher), on Windows a job object with kill-on-close. Prompts go through `SSH_ASKPASS` with `SSH_ASKPASS_REQUIRE=force`, pointing at a small Brouk helper that asks the browser for the answer; check `SSH_ASKPASS_REQUIRE` support in the OpenSSH shipped with Windows.
  - Requests Brouk makes itself for a profile (006's request loader, favicons, downloads) use the profile's request context and so follow its setting. Requests not tied to a profile (update checks, the Bitwarden CLI, 010's throwaway context for link wrappers) keep the system proxy settings.
- Help text for this feature will be needed (rule 7 in `CLAUDE.md`).
- 2026-12-16 (implementation, proxy modes):
  - The proxy is set with `CefRequestContext::SetPreference("proxy", …)` in `src/cef/profile_network.cc`. A new request context cannot take preferences until it is initialized, so the profile contexts are created with a `CefRequestContextHandler` whose `OnRequestContextInitialized` applies the proxy (and spell checking); verified that the first page of a new profile already goes through the proxy. Settings changes (page or file) apply at once to open tabs.
  - **Local PAC files:** Chromium's network service does not load PAC files from `file://` (`ERR_MANDATORY_PROXY_CONFIGURATION_FAIL`), so Brouk reads the file (at most 1 MiB) and passes it as a `data:` URL; it is read again when the settings change. Remote PAC files are loaded by Chromium. The PAC file is mandatory (`pac_mandatory`): if it cannot be loaded, pages do not load.
  - **No proxy for** applies to Manual and SSH tunnel, not to PAC: Chromium's bypass list works only with fixed proxies, and Firefox also disables the field for a PAC file (the PAC file decides). Entries follow Chromium's rules: `example.com` is that host only, `.example.com` or `*.example.com` its subdomains.
  - A manual configuration with no proxy at all, or an empty PAC address, points at `127.0.0.1:1`, so pages fail instead of going direct. A scheme without its own proxy and without a SOCKS host (e.g. only an HTTP proxy with "Also use this proxy for HTTPS" off) connects directly, as in Firefox.
  - Policies: the Opengrep rule `cpp-no-policy-or-global-proxy` fails the build checks if `chrome_policy_id`, cloud management or a global proxy switch appears in `src/`.
  - Tested on macOS with local SOCKS v5 and HTTP proxies (a script in place of a VPN container, as the container runtime was not available): three profiles in one window used SOCKS, HTTP and no proxy at the same time; a host name only the proxy could resolve loaded through both proxies and failed (NXDOMAIN) in the other profile; with the proxy stopped, a page in the SOCKS profile did not load; a PAC file sent only `*.corp.test` through the proxy; switching modes in the settings file applied without a restart.
- 2026-12-16 (implementation, SSH tunnel):
  - Core: `SshTunnel` (`src/core/ssh_tunnel.cc`) supervises one `ssh -N -D 127.0.0.1:<port> -o ExitOnForwardFailure=yes -o ServerAliveInterval=30 -o ServerAliveCountMax=3 -o ConnectTimeout=20 <options> [-p port] -- <host>`: connected when the local port accepts connections; an exit is retried after 1, 2 and 4 seconds, then it fails with ssh's last output line. `ProfileTunnels` (`src/cef/`) keeps one per profile, polls them every 500 ms on the UI thread, starts a tunnel when its profile's request context is created or a tab of the profile has a page, and stops it as `ssh_stop` says ("when unused" after 3 seconds without tabs, so moving a tab to a new window does not reconnect). A local port taken by another program meanwhile gets a new port, which is applied to the profile.
  - **ssh ends with Brouk:** macOS and Linux start ssh under a small `/bin/sh` watchdog in its own process group, which kills ssh when Brouk's pipe on its standard input closes (also when Brouk crashes or is killed); `ssh -N` itself keeps running when its standard input closes, so it cannot be relied on. Windows puts ssh in a job object with `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`. Verified on macOS: `kill -9` of Brouk left no ssh.
  - **Prompts:** `SSH_ASKPASS` is Brouk's own executable with `SSH_ASKPASS_REQUIRE=force` (and `DISPLAY` on Windows, whose OpenSSH 8.1 uses askpass only with a display). Started by ssh with the prompt as its one argument and `BROUK_ASKPASS_SOCKET` set, Brouk acts as the askpass client: it sends the question with a random per-tunnel token over a Unix domain socket in a private 0700 folder of the temp folder (AF_UNIX also on Windows 10 1803 and later) and prints the answer for ssh. Questions with "(yes/no" (an unknown host key) get Connect / Cancel; other questions a hidden text field. Cancel disconnects the tunnel, as ssh would ask again on every retry. Answers are never logged or stored. Folders of a Brouk that crashed are removed at the next start.
  - **Options:** "More ssh options" accepts only `-4 -6 -C`, `-i -J -l -p` with a value and `-o` with keys that cannot run commands (no `ProxyCommand`, `LocalCommand`, `PermitLocalCommand`, `KnownHostsCommand`, `Match exec`…); the user's SSH config is read as usual.
  - The group label shows the state with a coloured dot; Connect / Disconnect / Reconnect / Show SSH tunnel log are in the group's context menu. The Profiles menu has no tunnel items yet.
  - Tested on macOS against a local `sshd`: first use started ssh, the unknown host key and the key passphrase were asked in sheets, a page loaded through the tunnel (pausing ssh with SIGSTOP made requests hang, resuming made them work), `kill -9` of ssh reconnected, a refused port failed after 3 tries with "Connection refused" on the label, fixing the setting reconnected by itself, closing the last tab stopped ssh after 3 seconds, quitting and `kill -9` of Brouk left no ssh, and with the tunnel failed requests did not go out directly. Windows is built and tested by CI only; the manual checklist covers it.
- 2026-12-16 (implementation, error page and proxy sign-in):
  - **Error page:** `TabClient::OnLoadError` reports `ERR_PROXY_CONNECTION_FAILED`, `ERR_TUNNEL_CONNECTION_FAILED` and `ERR_SOCKS_CONNECTION_FAILED` of the main frame; the platform shows a native page over Chromium's (the crash page's view, so a web page cannot imitate it), with the text from `DescribeProxyError` (`src/core/proxy_settings.cc`): which proxy (the one the URL's scheme uses) or SSH host, the tunnel's state, and that nothing was sent directly. Buttons: Try Again, and for a tunnel Connect and Show Log. It is not shown for hosts in "No proxy for", PAC files or the system settings (Chromium's page stays, as the cause may be elsewhere). Chromium reloads its error page by itself after a second; that retry reports no new error, so Brouk's page is removed only when a load ends without a proxy error. Its text follows the tunnel's state, and a tunnel that connects reloads the page as before.
  - **Proxy sign-in:** as in Chrome, the saved login fills the sign-in dialog; it is not sent without asking (so a wrong one cannot lock an account, and the dialog is where it is changed). The dialog has "Remember in Keychain" / "Remember in Credential Manager", ticked when a login is saved; signing in with it unticked removes the saved one. Logins are kept per profile and proxy (`host:port`) in the OS credential store (`src/core/proxy_logins.cc`), with a list of the profile's proxies in one more item so deleting a profile removes them all (the store cannot be searched). The store is used on CEF's file thread, as macOS may ask before answering. Chromium keeps an accepted login for the rest of the session, so the dialog comes once per proxy and run.
  - Tested on macOS with local proxies: a stopped SOCKS proxy showed Brouk's page on the first load and after Chromium's own retry, Try Again loaded the page once the proxy ran; a tunnel on a refused port showed "connecting", then ssh's error, Show Log opened the log, Connect restarted it, and fixing the port loaded the page by itself; an HTTP proxy asking for a password showed the dialog with Remember, the login was saved in the (test) keychain, filled the dialog after a restart, and was removed when signing in with Remember unticked. Windows is built by CI only; the checklist (part 3) covers it.
- 2026-12-22 (bug fixes): the user's ssh options now win over Brouk's defaults (`ServerAliveInterval`, `ServerAliveCountMax`, `ConnectTimeout`): ssh keeps the first value it gets, and the defaults came first. On Windows, waiting for a tunnel no longer freezes the windows for two seconds at a time (a closed port is retried by Windows), and tunnels work for user folders with characters outside the system's code page.
- 2026-12-22 (hardening): the jump host in the ssh options (`-J`, `ProxyJump`) must be a list of `[user@]host[:port]`, as ssh passes it to a shell. Anything else is refused in Settings.
