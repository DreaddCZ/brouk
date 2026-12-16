## Proxy per profile {#profile-proxy}

Each profile has its own proxy, set in Brouk as in Firefox. Use it to reach a client's internal sites from one profile only: run the client's VPN in a local container that offers a proxy, and point the profile at that proxy. Other profiles, other apps and your {mac}Mac{/mac}{win}PC{/win} stay on the normal network.

Settings → [Network](#settings-network), on the profile's tab:

- **Use system proxy settings** (the default) — the proxy set in {mac}macOS (System Settings → Network){/mac}{win}Windows (Settings → Network & internet → Proxy){/win}, including one your company sets.
- **No proxy** — always connect directly, even when the {mac}Mac{/mac}{win}PC{/win} has a proxy set.
- **Auto-detect proxy settings for this network** — the proxy the network announces (WPAD).
- **Manual proxy configuration** — an **HTTP proxy** (with **Also use this proxy for HTTPS**, or a separate **HTTPS proxy**) and a **SOCKS v5 host**, each as host and port, e.g. `127.0.0.1:1080`. Sites without an HTTP or HTTPS proxy use the SOCKS host. **Connect to the HTTP proxy over TLS** is for proxies that take HTTPS connections.
- **Automatic proxy configuration URL** — a PAC file, from `https://…` or a file on your {mac}Mac, e.g. `file:///Users/me/proxy.pac`{/mac}{win}PC, e.g. `file:///C:/Users/me/proxy.pac`{/win}. A PAC file can send only some sites through the proxy. A local file is read again when the settings change.

Changes apply at once, also to open tabs. Only "Use system proxy settings" looks at the computer's settings: the other choices are not changed by them, and Brouk does not read Chrome's group policies, so a company policy cannot override a profile's proxy.

### No proxy for and DNS {#profile-proxy-details}

- **No proxy for** (manual): hosts, `.example.com` for its subdomains, IP addresses and ranges such as `10.0.0.0/8`, and `<local>` for plain names without a dot, separated by commas. `localhost` and `127.0.0.1` never go through a proxy.
- Host names are looked up **on the proxy side**, for SOCKS and HTTP proxies alike, so internal names such as `jira.client.example` work when only the client's network knows them, and your local DNS never sees them. [Secure DNS](#secure-dns) does not apply to them.
- If the proxy cannot be reached, the profile's pages **do not load**: Brouk never falls back to a direct connection. The same happens when a PAC file cannot be loaded.
- **WebRTC only through the proxy** (on by default) keeps your local address hidden from pages in a profile with its own proxy. Turn it off for the profile if video calls there need it.
- The site information button (left of the address, see [site permissions](#permissions)) says which proxy it goes through, e.g. "Through SOCKS proxy 127.0.0.1:1080".
- Requests that belong to no profile — update checks, filter list downloads, the Bitwarden CLI — use the system proxy settings.

### Example: a client's VPN in a container {#profile-proxy-container}

Any container image that connects to the VPN and offers a SOCKS v5 or HTTP proxy works, for example one with `openconnect` and a SOCKS server for Cisco or Fortinet SSL VPNs. Start it with its proxy port published on `127.0.0.1` only (e.g. `-p 127.0.0.1:1080:1080`), then set the client's profile to **Manual proxy configuration** with SOCKS v5 host `127.0.0.1:1080`. Add [link routing rules](#link-routing) for the client's hosts, so their links open in that profile.
