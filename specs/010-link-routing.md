# 010 – Link routing and window picker

- **Status:** done
- **Priority:** P1
- **Depends on:** 001, 003, 005

## Goal

Open every link in the right profile and window without manual copying between profiles: automatically when a rule says where a link belongs, and with a quick choice when there are several valid options. This is a main reason for building this browser — neither Chrome nor Firefox handles links across profiles this way.

## Description

The browser keeps a live model of all its windows and tabs, including which display each window is on and whether it is on the current desktop/Space.

**Routing rules** map URL patterns to one or more profiles:

- Patterns: a host (`companya.atlassian.net`), a subdomain wildcard (`*.atlassian.net`) or a path prefix (`github.com/company-a/*`). Path prefixes matter for services where all accounts share one host, such as GitHub.
- The most specific matching rule wins.
- A rule with **one** profile opens the link in that profile without asking.
- A rule with **several** profiles shows the picker, listing only those profiles (e.g. `portal.azure.com` → A, B or C).
- Only a few rules are expected, for the most used sites: Atlassian products, cloud providers, git providers and similar.
- Rules are edited in Settings → Links, and per profile in the profile manager: a profile's edit form lists the links that open in it (one pattern per line, editable). Saving there adds the profile to the rule for each pattern (or creates the rule) and takes it out of rules no longer listed; a rule shared with other profiles says so.

**Which link opens are routed:**

- Links opened from other apps: always.
- New tabs and windows the user opens from inside the browser (Cmd-click, middle-click, "open in new tab", links that open a new tab): yes.
- URLs typed in the address bar: only when typed into a new tab.
- Navigation within a tab, including redirects: never. Otherwise sign-in flows (Microsoft, Google, GitHub) would jump to another profile and break.
- Popups opened by page scripts (e.g. sign-in popups that report back to the page): never; they always stay in the opener's profile, for the same reason.

**Link wrappers (safe links):** links from Outlook, Teams and other mail and chat tools often point to a security wrapper first: Microsoft Safe Links, Proofpoint URL Defense, Mimecast and others. The wrapper checks the link and then redirects to the real page. Routing always uses the **real URL**, never the wrapper's. Otherwise every wrapped link would match no rule, and the redirect would never change profile.

- **Known wrappers:**
  - Brouk has a built-in list of wrappers. Each entry says how to find the real URL.
  - The user can add their own wrapper hosts in settings: either the name of the URL parameter that holds the real URL, or "opaque".
- **Built-in decodable wrappers** (the real URL can be read from the link itself):
  - Microsoft Safe Links: `*.safelinks.protection.outlook.com` and the Teams Safe Links page (parameter `url`);
  - Proofpoint URL Defense: `urldefense.com`, `urldefense.proofpoint.com` (formats v1, v2 and v3);
  - Barracuda `linkprotect.cudasvc.com` (`a`);
  - Cisco `secure-web.cisco.com`;
  - Google `www.google.com/url` (`q` or `url`).
- **Built-in opaque wrappers** (the real URL is known only after loading): Mimecast `protect-*.mimecast.com`, `url.uk.m.mimecastprotect.com` and similar.
- **Decodable wrapper:**
  1. Brouk reads the real URL. Wrappers inside wrappers are unwrapped too, up to 5 levels.
  2. It routes by the real URL, choosing the profile and window, with the picker if needed.
  3. It then opens the **wrapper URL** in the chosen tab, so the company's check still runs and the click is logged.
  4. The wrapper redirects to the real page inside that tab, in the same profile, as for any redirect.
  - The decoded URL is treated as untrusted. If it is not a valid `http`/`https` URL, the wrapper is handled as opaque.
- **Opaque wrapper:**
  1. Brouk loads the wrapper in a **neutral, temporary context**: in memory only, no cookies or storage kept, deleted afterwards, and in no profile. No tab is shown.
  2. When the wrapper navigates or redirects to a host that is not a wrapper, Brouk stops that navigation and routes that URL as a link from the original source.
  3. If the wrapper does not leave its host within 5 seconds, it has a page of its own: a warning, a "continue" button, or an error. That page is shown in a small separate **"Checking link"** window. When the user continues and the page leaves the wrapper host, the window closes and the URL is routed.
  4. A download started in the neutral context is cancelled, and its URL is routed instead.
- **The picker and the "Always open…" checkbox use the real URL.** The picker shows "via Safe Links", "via Mimecast", etc. next to it.
- **Which links are unwrapped:** the same link opens that are routed (from other apps, new tabs, typed into a new tab). Clicking a wrapped link that navigates within the current tab is not routed, as before.

**When no rule matches:**

- Link from inside the browser: stays in the current profile.
- Link from another app: opens in the default profile's group of the most recently used window on the current screen.

**Destination window,** once the profile is known:

- Default profile: its group is always present in every window (see 003), so the link opens in the most recently used window on the current screen.
- The profile's group exists in exactly one window → open there.
- It exists in several windows → the user chooses the window.
- It exists in no window → open as a new group in the frontmost window.

**Picker:** one native dialog for choosing the profile and, when needed, the window.

- **Where it appears:**
  - centred on the current screen, in front of all windows;
  - for a link from another app, Brouk comes to the front first.
- **Top of the dialog:** the URL being opened (host in bold) and where it came from (the app's name, or "from <profile>" for a link inside the browser).
- **Step 1 – profile** (only when a rule lists several profiles):
  - the rule's profiles in the order of the rule, each with its colour, name and number key (1–9);
  - below the list, a checkbox **"Always open links matching `<pattern>` in this profile"**. If it is checked, the matched rule is changed to the chosen profile only, and the user can change it back in settings.
- **Step 2 – window** (only when the chosen profile's group is in several windows):
  - one entry per window, most recently used first;
  - each entry shows:
    - a **thumbnail** of the window's active tab;
    - the active tab's favicon and title;
    - the window's **profile groups** as coloured chips with tab counts (e.g. "Work 5 · Main 2"), with the chosen profile's group marked;
  - the last entry is always **"New window"**;
  - when step 1 was shown, Esc or ← goes back to it.
- **Keyboard:** number keys choose an entry at once; ↑/↓ plus Enter also work; Esc in the first step cancels, and the link is not opened. The mouse works too.
- **Thumbnails** come from the browser's own rendering, so they need no screen recording permission. A tab with nothing rendered yet (e.g. never shown since start) shows its favicon instead.
- **Chosen window on another Space:** depends on a setting.
  - **Switch to that Space** (default): macOS switches to the window's Space, as it does when the window is activated.
  - **Move the window here:** the window moves to the current Space.

## Acceptance criteria

- [x] With a rule `companya.atlassian.net` → A, opening `https://companya.atlassian.net/browse/X-1` from another app opens it in profile A without a prompt.
- [x] With a rule `portal.azure.com` → A, B, C, opening a matching link shows the picker with exactly A, B and C; a profile can be chosen with the keyboard alone.
- [x] When several rules match, the most specific one is used (path prefix over host over subdomain wildcard).
- [x] Redirects and navigation within a tab never change the tab's profile; a sign-in redirect to another domain completes in the original profile.
- [x] Cmd-click and "open in new tab" are routed by the rules.
- [x] A URL typed into a new tab is routed; a URL typed into an existing tab stays in that tab's profile.
- [x] Popups opened by page scripts stay in the opener's profile, whatever the rules say.
- [x] A link from another app that matches no rule opens in the default profile's group of the most recently used window on the current screen.
- [x] A link from inside the browser that matches no rule stays in the current profile.
- [x] The destination window follows the rules above (default profile → most recent window on the current screen; other profiles: one window → there; several → user chooses; none → new group in the frontmost window).
- [x] Routing rules can be added, edited and deleted in settings.
- [x] A profile's edit form in the profile manager lists the links that open in it; adding, changing or removing a pattern there changes the rules accordingly, and an invalid pattern is shown and nothing is saved.

**Link wrappers**
- [x] A Safe Links link from Outlook or Teams to `https://companya.atlassian.net/browse/X-1`, with a rule `companya.atlassian.net` → A, opens in profile A without a prompt. The wrapper URL is loaded first in that tab, and the tab ends on the Jira page.
- [x] The same works for Proofpoint URL Defense v1, v2 and v3, Barracuda, Cisco and Google redirect links, and for wrappers inside wrappers.
- [x] A Mimecast link is resolved in the neutral context and opens in the profile the rules give for the final URL. That context keeps no cookies, and no data from it reaches any profile.
- [x] An opaque wrapper that shows its own page (e.g. a warning) shows it in the "Checking link" window. After the user continues, the final URL is routed.
- [x] The picker shows the real URL with "via <wrapper>". "Always open links matching …" changes the rule that matches the real URL, never one for the wrapper's host.
- [x] A wrapper host added in settings, with a parameter name or as opaque, is unwrapped the same way.
- [x] The picker shows the URL and where the link came from. In the window step, each window shows a thumbnail of its active tab, the active tab's favicon and title, and its profile groups with tab counts. "New window" is always the last entry.
- [x] Choosing "New window" opens the link in a new window, in the chosen profile.
- [x] Every picker step works with the keyboard alone (number keys, arrows plus Enter); Esc in the first step cancels without opening the link.
- [x] Checking "Always open links matching … in this profile" changes the matched rule to that profile only; the next matching link opens without the picker.
- [x] With the default setting, choosing a window on another Space switches to that Space; with "Move the window here", the window comes to the current Space.

## Out of scope

- Showing which Space a window is on, or listing Spaces by name (needs private macOS APIs).
- Choosing a tab position or a specific tab in the picker.
- Thumbnails of all tabs of a window (only the active tab).
- Rules based on anything other than the URL (e.g. the app the link came from).
- Skipping the company's link check: Brouk always loads the wrapper (or lets it run in the neutral context) and never opens the real URL without it.

## Configuration

| Setting | Default | Scope |
|---|---|---|
| Routing rules (pattern → one or more profiles) | none | global |
| When the chosen window is on another Space | switch to that Space (alternative: move the window here) | global |
| Link wrappers | built-in list (see Description) plus the user's own entries (host pattern + parameter name, or opaque) | global |

## Open questions

None.

## Notes

- 2026-10-21 (UI and profiles review): spec widened from "window picker" to link routing by profile; moved from idea/P2 to draft/P1. Rule format, routed sources, no-match behaviour and destination window agreed. Because the default profile's group is in every window, the earlier setting "no-match link from another app: most recent window or default profile" was dropped: both choices now lead to the default profile in the most recent window on the current screen.
- Displays: fully supported by public APIs on macOS and Windows.
- macOS Spaces: public APIs only tell whether a window is on the *active* Space and notify when the active Space changes. Listing all Spaces, knowing which Space a window is on, or moving a window to another Space needs private APIs (fragile, may break with macOS updates, not allowed in the Mac App Store).
- Windows virtual desktops: a public API reports a window's desktop and can move our own windows between desktops; listing desktops and their names is undocumented.
- Page thumbnails do not need screen recording permission: the browser renders its own content.
- 2026-10-23 (picker review with the user):
  - Window entries show a thumbnail of the active tab, its favicon and title, and the window's profile groups with tab counts.
  - "New window" is always the last entry.
  - A window on another Space: by default macOS switches to it; a setting moves the window to the current Space instead. That uses the public `NSWindowCollectionBehaviorMoveToActiveSpace`; verify it in the SDK headers.
  - The picker can save the choice by narrowing the matched rule to one profile.
  - Spec set to `ready`.
- 2026-10-23 (with the user): mail and chat tools wrap links in security redirects (Safe Links, URL Defense, Mimecast), so routing by the first URL would send every wrapped link to the default profile.
  - Agreed: route by the real URL.
  - For decodable wrappers, still load the wrapper in the chosen profile so the company check runs.
  - Resolve opaque wrappers in a neutral throwaway request context, showing their page only when it needs the user.
  - The decoders (Proofpoint v3 in particular) are pure core functions; cover them with unit tests using real sample links.
- 2026-10-23: the user will provide real wrapped links from their Outlook and Teams during development. When implementing the wrappers, ask for them; until then, use the public format descriptions.
- 2026-10-25 (user's decisions, implementation):
  - A link from inside the browser whose rule lists several profiles, including the source tab's own, stays in that profile without the picker. The picker appears for links from other apps, for addresses typed into a new tab, and for links from a profile the rule does not list.
  - A link from another app for the default profile with no window on the current screen opens in the most recently used window anywhere; with no window at all, in a new window.
- 2026-10-25 (implementation):
  - Core: `src/core/link_routing_rules` (the rules file), `src/core/link_unwrap` (wrapper decoders), `src/core/link_router` (profile and window decisions), all unit-tested. macOS: `link_routing_controller`, `link_picker`, `link_resolver` in `src/platform/mac/`; settings messages in `src/cef/link_routing_settings`; the Links section of the settings page in `web/settings/links_*`.
  - Rules and the user's wrappers are global, in `link-routing.yaml` next to `settings.yaml` (a list of structured entries does not fit the flat settings file). Profiles are named by id, so renaming a profile keeps its rules. The file is reloaded when it changes, like the settings files. A rule naming a deleted profile skips it; with none left it counts as no match. The Space behaviour is the setting `links.other_space` (`switch` or `move`).
  - Specificity: a longer path prefix first (any path beats none), then an exact host over a wildcard, then the longer host, then a port; of equally specific rules the first wins. Patterns may end in `/*` (`github.com/company-a/*` is the prefix `/company-a/`).
  - Links from other apps reach Brouk only when it is the default browser. As in Chrome, Brouk registers for `http` and `https` and Settings → Links has "Make Brouk the default browser" (macOS asks to confirm). HTML files opened from Finder are not handled yet. URLs given on the command line (or a second launch) are routed like links from other apps, unless `--profile` names the profile. The picker names the app that sent the link (from the Apple event).
  - Which opens are routed: Cmd-click, middle-click, Shift-click, "Open Link in New Tab/Window", links with `target=_blank`, and addresses typed or chosen from the suggestions in a new, unused tab. Popups that ask for a window (`window.open` with size features) are never routed. CEF does not tell a `target=_blank` link from `window.open()` without features, so the latter is routed too; it keeps no opener only when routing moves it to another profile.
  - 2026-10-25 (user's testing): Teams (web) opens links from its own script, after an asynchronous step or into a tab it opened blank and then sends to the address, so those were not routed. Now new tabs a page opens are routed whether or not Chromium still counts a click (the popup blocker has let them through), and a tab opened blank is routed at its first web page; if that goes to another profile, the blank tab closes. Typical use: a Confluence page in one Microsoft account links to SharePoint or Azure in another; Cmd-click or a click on a `target=_blank` link opens it in the profile of its rule.
  - A background tab (Cmd-click) routed to another window opens as that window's active tab but does not bring the window forward; links from other apps and foreground opens bring the target window forward. The Space setting applies whenever a window on another Space is brought forward, not only one chosen in the picker.
  - Picker: number keys, arrows plus Return, Esc (back from the window step, else cancel), "A" ticks "Always open…" (Tab reaches checkboxes only with macOS's full keyboard navigation), plus Back and Cancel buttons for the mouse. Thumbnails are screenshots of the active tab through the DevTools protocol (`Page.captureScreenshot`); a tab not loaded yet shows its favicon. Links that arrive while the picker is open wait for it.
  - Opaque wrappers: the neutral context is a request context with its own folder `web/link-check-<random>`, deleted when the check ends; leftovers (after a crash) are deleted at the next start. An in-memory (incognito) context would match the spec better, but under CEF's Chrome bootstrap its browser never starts loading. The check stops at the first main-frame navigation, popup or download that leaves the wrapper hosts. Closing the "Checking link" window cancels the link.
  - The real wrapped links from the user's Outlook and Teams are still to be checked against the decoders (the tests use the public formats and Proofpoint's own v3 example).
- 2026-10-25 (user's request): the profile manager's edit form also lists the profile's links (see Description). A pattern written differently but equal (`https://GitHub.com/a/*` and `github.com/a/`) joins the existing rule; a new profile's links are saved right after it is created.
- 2026-10-26 (user's testing, user's decision): Azure portal links name the tenant in the fragment (`https://portal.azure.com/#@tenant.onmicrosoft.com/…`), and such a pattern was rejected. Link routing patterns may now end in a fragment prefix: `portal.azure.com/#@tenant.onmicrosoft.com/*` matches that tenant's links only, so each tenant can open in its own profile. The fragment is compared as a prefix and with case, like the path, and comes right after the path in specificity. Azure links without a tenant (`portal.azure.com/#home`) do not match it. Chrome has nothing comparable. Other patterns (request rules, history, ad blocking allowlist, link wrappers) still reject fragments: requests never carry one.
- 2026-10-26 (user's testing): links from the Teams desktop app opened in the default profile. Teams now wraps them in its Safe Links page on `teams.public.onecdn.static.microsoft` (same path `/evergreen-assets/safelinks/…` and `url` parameter as on `statics.teams.cdn.office.net`), which was not known as a wrapper, so the wrapper page itself was routed (no rule → default profile) and forwarded to the real page there. Both hosts are now built-in. Outlook's Safe Links links from the user's mail decode correctly. To explain such cases, each routed link writes one line to the macOS log ("Link routing: …", process `brouk`): source, the link and the URL it was routed by (host, path start and parameter names only, never values), the wrapper and the decision.
- 2026-10-26 (settings page): "Links that open in this profile" is also in Settings → Profiles, under each profile's tab, and works as in the profile manager (same browser code, `src/cef/profile_links.cc`): a link is saved when its field is left, nothing is saved while one is not a valid pattern, and a link shared with other profiles says so. Settings → Links shows the change at once.
- 2026-11-03 (user's decision): tested by the user with real links from the work chat and mail apps (Safe Links wrappers included); routing works well. Spec done.
- 2026-12-22 (bug fix): after a link routed to another profile, the next tab opened from the same page could land behind it and split that profile's tab group in two. New tabs now stay in their opener's group.
