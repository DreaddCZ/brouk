## Proxy per profile {#profile-proxy}

Each profile has its own proxy, set in Brouk as in Firefox. Use it to reach a client's internal sites from one profile only: run the client's VPN in a local container that offers a proxy, and point the profile at that proxy. Other profiles, other apps and your {mac}Mac{/mac}{win}PC{/win} stay on the normal network.

Settings → [Network](#settings-network), on the profile's tab:

- **Use system proxy settings** (the default) — the proxy set in {mac}macOS (System Settings → Network){/mac}{win}Windows (Settings → Network & internet → Proxy){/win}, including one your company sets.
- **No proxy** — always connect directly, even when the {mac}Mac{/mac}{win}PC{/win} has a proxy set.
- **Auto-detect proxy settings for this network** — the proxy the network announces (WPAD).
- **Manual proxy configuration** — an **HTTP proxy** (with **Also use this proxy for HTTPS**, or a separate **HTTPS proxy**) and a **SOCKS v5 host**, each as host and port, e.g. `127.0.0.1:1080`. Sites without an HTTP or HTTPS proxy use the SOCKS host. **Connect to the HTTP proxy over TLS** is for proxies that take HTTPS connections.
- **SSH tunnel** — Brouk connects to an SSH host and uses it as the profile's proxy (see [SSH tunnel](#profile-ssh-tunnel) below).
- **Automatic proxy configuration URL** — a PAC file, from `https://…` or a file on your {mac}Mac, e.g. `file:///Users/me/proxy.pac`{/mac}{win}PC, e.g. `file:///C:/Users/me/proxy.pac`{/win}. A PAC file can send only some sites through the proxy. A local file is read again when the settings change.

Changes apply at once, also to open tabs. Only "Use system proxy settings" looks at the computer's settings: the other choices are not changed by them, and Brouk does not read Chrome's group policies, so a company policy cannot override a profile's proxy.

### No proxy for and DNS {#profile-proxy-details}

- **No proxy for** (manual and SSH tunnel): hosts, `.example.com` for its subdomains, IP addresses and ranges such as `10.0.0.0/8`, and `<local>` for plain names without a dot, separated by commas. `localhost` and `127.0.0.1` never go through a proxy.
- Host names are looked up **on the proxy side**, for SOCKS and HTTP proxies alike, so internal names such as `jira.client.example` work when only the client's network knows them, and your local DNS never sees them. [Secure DNS](#secure-dns) does not apply to them.
- If the proxy cannot be reached, the profile's pages **do not load**: Brouk never falls back to a direct connection. The tab then shows Brouk's own page, "Proxy *host:port* is not reachable", with **Try Again**. The same happens when a PAC file cannot be loaded (there, with Chromium's error page).
- **WebRTC only through the proxy** (on by default) keeps your local address hidden from pages in a profile with its own proxy. Turn it off for the profile if video calls there need it.
- The site information button (left of the address, see [site permissions](#permissions)) says which proxy it goes through, e.g. "Through SOCKS proxy 127.0.0.1:1080".
- Requests that belong to no profile — update checks, filter list downloads, the Bitwarden CLI — use the system proxy settings.

### SSH tunnel {#profile-ssh-tunnel}

With **SSH tunnel**, Brouk runs `ssh -D` to a host and sends the profile's traffic through it, as `ssh -D 1080 me@jump.example.com` by hand would, without a terminal left open.

- **SSH host**: `user@host`, or a `Host` name from your SSH config ({mac}`~/.ssh/config`{/mac}{win}`%USERPROFILE%\.ssh\config`{/win}). **SSH port**: `0` uses the config, or 22.
- **More ssh options** (optional): e.g. `-J me@bastion.example.com` for a jump host, or `-i ~/.ssh/client_a` for a key. Options that run commands (such as `ProxyCommand`) are not accepted here; put them in your SSH config, which ssh reads as usual.
- Brouk uses the OpenSSH client of {mac}macOS (`/usr/bin/ssh`){/mac}{win}Windows (`C:\Windows\System32\OpenSSH\ssh.exe`, an optional Windows feature){/win}, with your keys, agent and config. Another `ssh` can be set in Settings → Network on the "All profiles" tab (**ssh program**).
- The tunnel starts when the profile first needs it: when one of its tabs opens or a link is routed to it. Pages opened before it is up load as soon as it connects.
- When ssh asks something — the passphrase of a key, a password, a one-time code, or whether to trust a host it has not seen (with the key's fingerprint) — Brouk asks you in a dialog on the profile's window. Brouk never saves these answers. **Cancel** disconnects the tunnel.
- **Stop the tunnel**: when the profile's last tab closes (the default), after some minutes without tabs of the profile, or when Brouk quits. Brouk never leaves an `ssh` running when it quits or crashes.
- If ssh exits — the network dropped, the host restarted — Brouk reconnects, up to 3 times with growing pauses. Then it gives up and shows the failure.

The profile's group label in the tab strip shows the tunnel's state with a dot before its name: green connected, orange connecting, red failed, hollow disconnected. Hover the label for the host and how long it has been connected, or why it failed. Right-click it for **Connect**, **Disconnect** and **Reconnect SSH tunnel**, and **Show SSH tunnel log** (ssh's output, to find out why it failed).

While the tunnel is not connected, the profile's pages do not load: nothing goes out directly. Their tabs show "SSH tunnel *host* is not connected" with the tunnel's state (connecting, or why ssh failed) and **Try Again**, **Connect** and **Show Log**. Once the tunnel connects, they load by themselves.

### Proxy sign-in {#profile-proxy-sign-in}

When an HTTP or HTTPS proxy asks for a user name and password, Brouk shows its sign-in dialog with the proxy's address. Tick **Remember in {mac}Keychain{/mac}{win}Credential Manager{/win}** to save them there; they are never written to Brouk's settings files or a profile export, and each profile keeps its own.

Next time the dialog opens filled in, so you only press **Sign In**. To forget a saved sign-in, untick **Remember** there and sign in. Deleting the profile removes its saved proxy sign-ins too.

SOCKS proxies with a user name and password are not supported (Chromium cannot sign in to them); use an SSH tunnel or an HTTP proxy instead.

### Example: a client's VPN in a container {#profile-proxy-container}

Any container image that connects to the VPN and offers a SOCKS v5 or HTTP proxy works, for example one with `openconnect` and a SOCKS server for Cisco or Fortinet SSL VPNs. Start it with its proxy port published on `127.0.0.1` only (e.g. `-p 127.0.0.1:1080:1080`), then set the client's profile to **Manual proxy configuration** with SOCKS v5 host `127.0.0.1:1080`. Add [link routing rules](#link-routing) for the client's hosts, so their links open in that profile.
