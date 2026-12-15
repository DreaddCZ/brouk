# 017 – Proxy per profile: manual test checklist

Run on macOS and on Windows. You need a SOCKS v5 proxy and an HTTP proxy on your computer, for example:

- a container with a VPN client and a SOCKS server, published on `127.0.0.1:1080`, or
- `ssh -N -D 127.0.0.1:1080 you@some-server` for SOCKS, and any HTTP proxy (e.g. a Squid container on `127.0.0.1:3128`).

Use two profiles, "Proxy" and "Plain", in the same window. "What is my IP" means a page such as `https://ifconfig.me`.

## Part 1: proxy modes

1. Settings → **Network**, tab "Proxy": the default is **Use system proxy settings**, and no other proxy field is shown. "?" opens help at "Proxy per profile".
2. Choose **Manual proxy configuration**. Expected: HTTP proxy, TLS, "Also use this proxy for HTTPS", SOCKS v5 host, No proxy for and WebRTC appear; HTTPS proxy appears only after "Also use this proxy for HTTPS" is turned off.
3. Type `nonsense` as the SOCKS v5 host. Expected: an error under the field; the value is not saved. Type `127.0.0.1:1080`.
4. Open "what is my IP" in the Proxy profile and in the Plain profile side by side (same window). Expected: Proxy shows the proxy's (VPN's) address, Plain your normal one. (AC 2)
5. In the Proxy profile, open an internal host that only the VPN's DNS knows. Expected: it loads. The same address in Plain: "This site can't be reached" (DNS). (AC 8)
6. Click the site information button left of the address in the Proxy tab. Expected: "Through SOCKS proxy 127.0.0.1:1080". In the Plain tab: no proxy line. (AC 16)
7. In Terminal / PowerShell run `curl https://ifconfig.me`. Expected: your normal address. (AC 7)
8. Stop the proxy (stop the container or the `ssh`). Reload the page in the Proxy profile and open a new public site there. Expected: neither loads; nothing appears from your normal connection. Optional: watch with a firewall log (Little Snitch, Windows Defender Firewall log) that Brouk opens no direct connection for that profile. Start the proxy again; reloading works. (AC 13)
9. Set **HTTP proxy** `127.0.0.1:3128` and clear the SOCKS host. Repeat step 4. Expected: the HTTP proxy's address. (AC 3)
10. Turn off "Also use this proxy for HTTPS", leave HTTPS proxy empty. Expected: the site info of an `https://` page says "Direct (no proxy for HTTPS)" (as Firefox).
11. **No proxy for**: add the host of one site, e.g. `ifconfig.me`. Expected: that site shows your normal address and the site info says "Direct (no proxy for this site)"; other sites still go through the proxy. `http://localhost:…` is never proxied. (AC 4)
12. Write a PAC file, e.g.
    ```js
    function FindProxyForURL(url, host) {
      if (dnsDomainIs(host, ".internal.example")) return "SOCKS5 127.0.0.1:1080";
      return "DIRECT";
    }
    ```
    Choose **Automatic proxy configuration URL** with `file:///…/proxy.pac`. Expected: internal hosts load through the proxy, public sites directly; the site info says "Proxy chosen by the PAC file". Change the PAC file address to a file that does not exist: pages of the profile do not load. (AC 3)
13. Choose **No proxy** while the OS has a proxy set (macOS: System Settings → Network → Details → Proxies; Windows: Settings → Network & internet → Proxy). Expected: the profile connects directly; a profile on "Use system proxy settings" uses the OS proxy. (AC 5)
14. Windows, as administrator (optional, a test PC): set the Chrome policy `ProxySettings` (registry `HKLM\SOFTWARE\Policies\Google\Chrome` and `…\Chromium`, `ProxyMode` = `direct`). macOS: a configuration profile for `com.google.Chrome` with `ProxyMode` = `direct`. Expected: Brouk's profiles keep their own proxies. (AC 6)
15. With the Proxy profile on manual, open a WebRTC leak test page (e.g. `https://browserleaks.com/webrtc`). Expected: no local IP address is shown. Turn off **WebRTC only through the proxy** and reload: the local address may now appear. (AC 14)
16. Download a file in the Proxy profile. Expected: the proxy's log shows the download (or it fails when the proxy is stopped). (AC 17)
17. Change the proxy of a profile in `profiles/<id>/settings.yaml` with an editor while Brouk runs. Expected: the next page load uses the new setting; no restart needed.
18. Profile manager → export the Proxy profile. Expected: the export contains the `network:` settings. (AC 18)
