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

## Part 2: SSH tunnel

Set up an SSH host you can reach (e.g. a test server, or `sshd` in a local container), with a key with a passphrase and one without.

19. Settings → Network → profile "Tunnel": choose **SSH tunnel**. Expected: SSH host, SSH port, More ssh options, Stop the tunnel, No proxy for and WebRTC appear; "Minutes without tabs" appears only for "After some minutes without tabs". `ProxyCommand=x` in More ssh options is refused with an error. (AC 1)
20. Set the host (and port), remove the host from `~/.ssh/known_hosts` first. Open a site in the Tunnel profile. Expected: a dialog on the window asks whether to trust the host, with its fingerprint; **Connect**. With a passphrase key: a second dialog asks for the passphrase (hidden typing). The page loads once connected; the group label's dot turns green. (AC 9, 10)
21. "What is my IP" in Tunnel shows the SSH host's address; a Plain tab beside it your own. The site info says "Through SSH tunnel <host>". (AC 9, 16)
22. Hover the Tunnel label: "SSH tunnel to <host>: connected just now" (later "for N min"). Right-click it: Disconnect, Reconnect, Show SSH tunnel log. **Show SSH tunnel log** shows ssh's output; **Copy** copies it. (AC 16)
23. **Disconnect**: the dot becomes hollow; reloading the page shows an error, nothing loads directly. **Connect**: it connects again (the passphrase is asked again unless your agent has the key). (AC 13, 16)
24. Cancel the passphrase dialog. Expected: the tunnel disconnects (hollow dot) and does not ask again by itself.
25. Kill ssh (macOS: `pkill -f "ssh -N -D 127.0.0.1"`; Windows: end `ssh.exe` in Task Manager). Expected: within a few seconds the dot is orange, then green again; pages keep working. (AC 11)
26. Change the host to one that refuses connections (e.g. port 2299 on your SSH server). Open a page in the profile. Expected: after about 7 seconds (3 tries) the dot is red; hovering shows ssh's message, e.g. "Connection refused"; the log shows the 3 tries. Fix the setting: it connects by itself. (AC 11)
27. Close the profile's last tab. Expected: after about 3 seconds no `ssh` of Brouk runs (Activity Monitor / Task Manager). Open a tab again: it connects again. With "After some minutes without tabs" set to 1: ssh ends a minute after the last tab closed. With "When Brouk quits": it stays until quit. (AC 9)
28. With a tunnel connected, quit Brouk. Expected: no `ssh` left. Start again, connect, then force quit Brouk (Activity Monitor → Force Quit; Task Manager → End task). Expected: no `ssh` left either. (AC 12)
29. With a link routing rule sending `*.internal.example` to the Tunnel profile, click such a link in another app while no Tunnel tab is open. Expected: the tunnel connects and the page loads.

## Part 3: Brouk's error page and proxy sign-in

Use the Proxy and Tunnel profiles from parts 1 and 2, and an HTTP proxy that asks for a user name and password (e.g. a container with a proxy set up for basic authentication).

30. Stop the proxy of the Proxy profile and open a site in it. Expected: instead of Chromium's error, the tab shows "Proxy 127.0.0.1:<port> is not reachable" (or "SOCKS proxy …"), says nothing was sent directly, and has **Try Again**. It stays when Chromium retries by itself. Start the proxy and press **Try Again**: the page loads and the page goes away. (AC 13)
31. Open a site whose host is in "No proxy for" while the proxy is stopped, or a site in a profile with a PAC file that cannot be loaded. Expected: Chromium's usual error page, not Brouk's.
32. With the Tunnel profile's port set to one that refuses connections, open a page. Expected: "SSH tunnel <host> is not connected", first saying it is connecting, then (after about 7 seconds) why ssh failed, with **Try Again**, **Connect** and **Show Log**. **Show Log** shows ssh's output. Fix the port: the tunnel connects and the page loads by itself. Disconnect the tunnel from the group label and reload: the page says it is disconnected; **Connect** connects it and the page loads. (AC 13)
33. Point a profile at the HTTP proxy that asks for a password; open a site. Expected: the sign-in dialog names the proxy and has **Remember in Keychain** (macOS) / **Remember in Credential Manager** (Windows), unticked. Sign in with Remember ticked: the page loads. (AC 15)
34. Quit and start Brouk, open a site in that profile. Expected: the dialog opens with the user name and password filled in and Remember ticked. macOS: Keychain Access shows a "proxy-login-…" item of Brouk; Windows: Credential Manager → Windows Credentials shows it. No file in the data folder contains the password. (AC 15)
35. In the dialog, untick Remember and sign in. Quit and start again: the dialog is empty, and the item is gone from Keychain Access / Credential Manager. (AC 15)
36. Save a proxy sign-in again, then delete the profile in the profile manager. Expected: its proxy items are gone from Keychain Access / Credential Manager.
37. Wrong password: sign in with a wrong password. Expected: the dialog comes back (the proxy refused it); the right one then works.
