---
marp: true
title: Why Brouk
paginate: true
---

<!-- Slides are separated by "---". The file renders as a deck with Marp (VS Code extension or `npx @marp-team/marp-cli`) and reads fine as plain Markdown. Speaker notes are in HTML comments. -->

# Brouk 🪲

### A browser built for how we actually work

Many client accounts in one window · full control over every page · nothing you don't need

<!-- Brouk is Czech for "beetle" — a browser made by someone who hunts bugs for a living. Built on Chromium, so sites work exactly as in Chrome. -->

---

## Sound familiar?

- Three Microsoft accounts, two Azure tenants, a client Jira and our own — and Chrome keeps logging you into the wrong one
- Five Chrome windows, one per profile, and no idea which window is which client
- A link from Teams opens in the wrong profile, so you copy it, switch windows, paste
- Private windows as a "second account" — and you log in again every single time
- Testing an API means DevTools, a JWT site in another tab and retyping the request in Postman

<!-- Ask the room: who has more than two Microsoft logins open right now? -->

---

## The idea

**Brouk is Chromium with a work-first shell.**

- Same engine as Chrome: sites, sign-ins, Teams, Azure portal and DevTools work the same
- Local profiles that live **side by side in one window**
- Links that go to the **right profile by themselves**
- Developer tools for **testing**, not just debugging
- No sign-in, no news feed, no promotions, nothing sent anywhere

---

## Many accounts, one window

- A **profile** is a fully separate browser: own cookies, logins, storage, history and passwords
- Tabs of several profiles share **one window** — each profile is a coloured, collapsible tab group
- Put the groups in any order, and drag a tab or a whole group into another window or a new one — the page keeps running
- `Client A` (blue) · `Client B` (green) · `Internal` (grey), right next to each other
- Logging into Azure in Client A never touches Client B
- No Google or Microsoft account needed for a profile — it is local only

**Chrome:** one profile per window · **Firefox containers:** separate cookies, but shared history and settings · **Brouk:** full isolation, same window

<!-- This is the main reason the browser exists. Demo: open portal.azure.com in two groups side by side, each signed into a different tenant. -->

---

## Links open in the right profile

- Simple rules: `*.atlassian.net/clientA` → Client A, `github.com/our-org/*` → Internal, `portal.azure.com/#@clientb.onmicrosoft.com/*` → Client B
- One profile in the rule → it just opens there. Several → a quick picker (press `1`, `2`, `3`)
- Works for links from **Outlook and Teams**, including **Safe Links**, Proofpoint and Mimecast wrappers — routed by the real address, while the company link check still runs
- Several windows? The picker shows thumbnails of each window and its profile groups
- Set it up in Settings → Links, and make Brouk the default browser with one button
- Sign-in redirects and popups never jump profiles, so logins don't break

<!-- Demo: click a Jira link in Teams; it lands in the right client's group without touching the clipboard. -->

---

## Full control over the page

Chromium DevTools, plus tools we usually open five other sites for — in **one dock**:

| Tool | What it does |
|---|---|
| **Site data** | View and **edit** cookies, local/session storage, IndexedDB; clear a site in one click |
| **Tokens** | Finds JWTs in headers, cookies and storage; decodes them; "expires in 12 min" |
| **Requests** | Filtered list of the tab's API calls |
| **Request rules** | Add, change or remove headers, redirect or block — live, per profile |
| **JSON viewer** | Any JSON response as a searchable, collapsible tree |
| **Utilities** | Base64, Unix time, URL/HTML encoding, hashes, UUIDs, regex, cron, colours — offline, so tokens never go to converter sites; right-click → Decode With |
| **Security check** | Missing or weak CSP, HSTS, cookie flags, CORS, tokens in URLs — rated like OWASP ZAP, passive, one click to a bug report |
| **Tab environment** | The tab sees another time zone, language, location, user agent or dark mode — only while its dev tools are on |

Dev tools are switched **per tab** with an always-visible toggle — rules never leak into normal browsing.

<!-- Request rules: e.g. add a feature-flag header, swap the API host for a local one, block a tracking script — without a proxy or an extension. -->

---

## From the browser to Postman or Bruno in seconds

- Select requests → **Export** → a Postman v2.1 collection that Postman and Bruno both import
- Method, URL, headers and body kept; grouped by host
- **Secrets become variables:** `Authorization`, cookies and API keys go into a separate environment file — or nowhere
- **Responses as examples**, if you want them: structure only, or full with known secrets hidden — ready for AI-written tests
- Hosts become `{{baseUrl}}`, so the same collection runs against test, staging or production
- **Remote debugging** for Playwright and Puppeteer: off by default, localhost only, clearly shown when on

<!-- Typical case: reproduce a bug a client reported. Click through it once, export, hand the collection to a colleague — no tokens leaked in Slack. -->

---

## Passwords and company tools

- Each profile chooses its password source: **built-in** or the company **Bitwarden** vault (through the official CLI)
- Exact-origin filling (Bitwarden profiles follow the vault's match settings), a password generator, and **2FA codes** — even read from the QR code on the page
- **Autofill** made for us: Czech/EU company fields (IČO, DIČ, VAT, IBAN), custom fields, and no duplicate addresses
- One shared **bookmark** tree; a bookmark can belong to a profile and only show there

---

## Quiet, fast, and yours

- **Ad, tracker and cookie-banner blocking** built in (Brave's engine), allowlist per profile
- **History you can search properly:** by host, with filters, even with read-only SQL — and a clean-up that keeps only what you choose
- **Session restore,** command palette, every shortcut remappable
- **Task manager:** which tab eats the CPU or memory, its process ID for Activity Monitor; end, pause or unload it
- Tabs that never get so small you close the wrong one
- Settings in plain YAML files: back them up, share them, version them
- Updates itself automatically

---

## Coming later: a proxy for one profile

- Send one profile through a **proxy or SSH tunnel** — for example a client's VPN running in a local container
- Your computer, other apps and other profiles stay on the normal network
- Set in Brouk, as in Firefox: not taken from the system, not overridden by Chrome policies
- If the proxy is down, the profile **stops** instead of leaking to the internet, and the tab says which proxy is not reachable
- A proxy's password can be remembered in the Keychain or Credential Manager

*Being built — everything above works and is being tested on macOS and Windows.*

---

## Brouk vs. Chrome vs. Firefox

| | Chrome | Firefox | **Brouk** |
|---|---|---|---|
| Several accounts in one window | ✗ one profile per window | ~ containers, shared history | ✓ isolated profiles, one window |
| Links from Teams/Outlook to the right account | ✗ | ~ add-on | ✓ rules, Safe Links aware |
| Edit cookies and storage | ~ DevTools only | ~ DevTools only | ✓ Site data tool |
| JWT decoding, header rules | ✗ extensions | ✗ add-ons | ✓ built in |
| Export to Postman/Bruno, secrets removed | ✗ HAR only | ✗ HAR only | ✓ |
| Account sign-in, promotions, telemetry | yes | some | none |
| Chrome extensions | ✓ | own add-ons | ✗ |

---

## Honest limits

- **macOS and Windows** only; the Windows installer is not code-signed (SmartScreen warns), the Microsoft Store version is signed by the Store
- **No Chrome extensions.** Most of what we install them for is built in; Bitwarden works through its CLI
- **No passkeys in iCloud Keychain** until the app is signed (security keys work)
- **No sync** between computers — profiles and settings are exported and imported as files
- A young project: built and tested by one person so far — your bug reports shape it

---

## Where it stands

| Area | Status |
|---|---|
| Browsing, tabs, profiles side by side, session restore | ✅ in use |
| Dragging tabs and profile groups between windows | ✅ in use |
| History, bookmarks, ad blocking | ✅ in use |
| Developer tools | ✅ in use |
| Utilities for testers and tab environment (time zone, language, location) | ✅ in use |
| Security check of the page (cookies, headers, CSP; OWASP ZAP ratings) | ✅ in use |
| Passwords (built-in manager and Bitwarden) | ✅ in use |
| Form autofill (Czech and EU company details) | ✅ in use |
| Downloads (one list for all profiles) | ✅ in use |
| Link routing (rules, picker, Safe Links and other wrappers) | ✅ in use |
| Built-in help, with "?" links from every page | ✅ in use |
| Task manager (pause, unload, end tabs; graph) | ✅ in use |
| Log for bug reports, with debug logging that switches itself off | ✅ in use |
| Signed releases with automatic updates (stable since 0.5.0, beta channel too) | ✅ in use |
| Open source (Apache 2.0), with a page of third-party licences | ✅ in use |
| Windows app (the everyday browser and the work features: passwords with Windows Hello, Bitwarden, autofill, ad blocking, developer tools, link routing with the picker, default browser, per-user installer and automatic updates; stable 0.5.0 out, not code-signed; screen readers next) | 🔧 being built |
| Microsoft Store (Windows, signed by the Store, updated by the Store; data imported from the direct download) | ✅ in use |
| Proxy per profile (manual, PAC, SSH tunnel) | 🔧 being built |

<!-- Update this slide before each presentation. -->

---

## Try it

- On Windows: get it from the [Microsoft Store](https://apps.microsoft.com/detail/9PDWZPW6RZ0Z)
- Builds for macOS (signed by Apple) and Windows **update themselves**: download from [the releases page](https://github.com/DreaddCZ/brouk-releases/releases)
- Bring your worst case: the most accounts, the most clients, the most tabs
- Tell us what breaks and what is missing — features are specified together with the people who use them

**Questions?**
