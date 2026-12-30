# Changelog

What changed in each release of Brouk. Written by `scripts/release` (spec 019).

## 0.9.0 – 2026-12-30

### New

- The Postman export can now include responses as examples. Choose no responses, their structure only, or full responses with known secrets hidden.

### Fixed

- The Postman export now also replaces secrets in request addresses and bodies with variables. Before, only secret headers were replaced, so tokens in addresses and passwords in bodies could end up in the exported file.

## 0.8.2 – 2026-12-27

### Changed

- SSH tunnels accept only plain host names as jump hosts, for better security.
- Your own SSH options now take priority over Brouk's defaults.

### Fixed

- A tab can be closed again after you cancel "Leave site?". Cancelling also properly stops quitting the browser or restarting for an update.
- Brouk no longer overwrites a settings, link routing or request rules file that contains a YAML error, so your settings are not lost.
- Copied passwords stay out of clipboard histories on macOS. On Windows, copied links are no longer treated as secret.
- The key icon no longer shows an empty save password prompt after you have answered it.
- Fixed a possible crash when filling in a form on pages that remove part of themselves during filling.
- Bitwarden: an open vault stays open after a mistyped password, and the Bitwarden CLI now runs with the correct PATH on Windows.
- Windows: Copy Image now works, and you can leave a page that is paused.
- Windows: waiting for an SSH tunnel no longer freezes the browser.
- Windows: SSH tunnels and data import no longer crash when your user folder name contains special characters.
- New tabs stay in the profile group of the tab that opened them.
- The blocked popup notice appears only when a popup was really blocked.
- A download whose first save to the history failed is now saved on the next update.
- Long text with accented letters or emoji is shortened correctly and no longer disappears on macOS, including in autofill labels.
- Developer tools now recognise the system you are using.

## 0.8.1 – 2026-12-17

### New

- Search your settings: a new **Search settings** field above the topics lists every matching setting under its topic, so you can find a setting without knowing where it is.

### Fixed

- With many profiles, some seemed to be missing in Settings because their tabs wrapped onto a second row. Settings now shows a **Profile** menu when the tabs do not fit on one row.

## 0.8.0 (beta) – 2026-12-16

### New

- Each profile can have its own proxy: system settings, no proxy, auto-detect, manual (HTTP, HTTPS or SOCKS v5) or a PAC file. When you set a proxy, Brouk never falls back to a direct connection.
- A profile can connect through an SSH tunnel, which Brouk starts, reconnects and stops for you. A dot on the profile's group label shows the tunnel's state, and its menu lets you connect, disconnect and see the log. Questions from SSH, such as a password, open in the profile's window and your answers are never stored.
- If a proxy or SSH tunnel cannot be reached, a new error page tells you which one and confirms that nothing was sent directly. You can try again, connect or open the log from there.
- Brouk can remember proxy sign-ins in your system's secure password storage.
- The site info now shows which proxy a page uses.

### Fixed

- PDF files open again instead of showing an empty page.
- Bitwarden: if you are no longer signed in, the unlock dialog now shows the steps to sign in again.
- Bitwarden: the unlock drop-down no longer appears after you leave the field or page, or stays on screen after its tab is closed, moved or hidden.
- Bitwarden: if the Bitwarden command-line tool crashes, you now see the actual error instead of just a version number.

## 0.7.2 – 2026-12-07

### Changed

- Updated the web engine to Chromium 158.0.8127.108, which includes the latest security and stability fixes.

## 0.7.1 – 2026-11-26

### New
- **Import from the direct download (Windows Store version):** when it first starts, and later from Settings, the Store version offers to move or copy your data from the direct download version. The import runs when Brouk restarts, before any data is opened. If you choose to move it, Brouk then opens Windows' Installed apps so you can uninstall the direct download.

### Changed
- The Windows Store version now keeps its own data and keys, separate from the direct download version.

## 0.7.0 – 2026-11-22

### New

- On Windows, keyboard shortcuts can now be changed in Settings. They default to Chrome's Windows shortcuts and accept Ctrl and Alt. Menus, the bookmarks bar and the command palette show the shortcuts currently in use.

### Fixed

- Help now matches the system you're on. On Windows it shows Windows shortcuts and menus, and it lists the shortcuts you have set yourself.
- On Windows, the bookmark manager and the task manager now use Ctrl instead of ⌘, and End process uses Del. The "another Space" setting now says "desktop" there.
- Copying or cutting the whole address from the address bar now always gives you the full URL, including `https://`.
- On macOS, the address bar no longer replaces what you are typing when the page changes, for example while a new tab is redirecting.
- Sign-in pages that use FedCM no longer crash the browser. These sites now show their normal sign-in page.

## 0.6.0 – 2026-11-22

### New

- Brouk for Windows is now available from the Microsoft Store. Stable releases are published there.
- The Store version is updated by the Store. "Check for updates" and the update settings send you to the Store.
- In the Store version, you set Brouk as your default browser through the Windows settings, as with other Store apps.
- If you already have Brouk from the installer, the Store version offers to uninstall that copy the first time it starts. Your profiles and settings stay, because both copies use the same data.

### Fixed

- Fixed a crash in the ad blocker on pages with deeply nested `blob:` links.

## 0.5.0 – 2026-11-05

### New

- Developer tools now have a Security check tab that lists security findings for the current page, with links to OWASP guidance. You can hide findings and download them as a Markdown file.
- Developer tools now have a Utilities tab with tools for testers, including regex, cron and colour helpers, plus a "decode with" menu.
- You can set a time zone, language and location for a single tab, and an environment bar shows them.
- Settings has a new Site permissions topic, where you can see, change or reset the stored decisions for each site, per profile.
- On Windows, you can now open the site information popup, and the zoom indicator updates live.

### Changed

- Profile exports can now include history, limited by number of days or pages.

### Fixed

- Fixed a crash when quitting with restored tabs that had not yet been opened.

## 0.4.0 (beta) – 2026-11-04

### New

- Drag tabs and profile groups between windows on macOS and Windows. Drop one on another window's tab strip, or outside any window to open it in a new one.
- Drag group labels to reorder profile groups.
- Tab and group menus now have "Move … to Another Window", and on macOS the Tab menu has "Move Tab to New Window". Moved tabs keep their page state without reloading.
- Brouk now keeps a log of warnings on macOS and Windows, with size-limited log files.
- A new debug logging setting records more detail for 24 hours, including Chromium's own log, to help track down problems.

### Changed

- VoiceOver can now read tabs and group labels and reach their menus.

## 0.3.3 (beta) – 2026-11-02

### New

- Sites that ask for a sign-in through the browser itself (HTTP authentication) now show Brouk's own sign-in dialog. It fills in the site's saved login, asks again if the login is refused, and offers to save or update the login once the page loads.

### Changed

- History, Passwords, Bookmarks, Downloads and the licences page now open the way Chrome opens its own pages. If one is already open, Brouk switches to it. Otherwise it opens as the last tab of the window, in the default profile's group. Closing it takes you back to the tab you opened it from.

### Fixed

- Brouk now offers to save a login when the site opens your session in a new tab after you sign in. A save prompt waiting on a background tab now shows when you come back to that tab. Sign-in buttons placed outside the login form now work too.
- On macOS, the address bar icons (star, key, shield, zoom, blocked pop-ups and others) no longer cover long addresses. They now sit side by side on the right, and the address ends before them.

## 0.3.2 (beta) – 2026-11-02

### New

- Brouk has its own beetle icon. It shows on the macOS app, the Windows program and its windows, and the Windows installer.

## 0.3.1 (beta) – 2026-11-02

### Fixed

- The Windows installer is out: the Windows build of 0.3.0 failed, so 0.3.0 was released for macOS only. 0.3.1 brings everything listed under 0.3.0 to Windows.

## 0.3.0 (beta) – 2026-11-02

### New

- **Brouk for Windows (beta).** Brouk now runs on Windows. It comes with a per-user installer that needs no administrator rights.
- Brouk updates itself on Windows. It downloads the newest release of your chosen channel and checks its signature. The update installs when you quit, or right away with Restart to update.
- You can make Brouk your default browser on Windows from Settings → Links.
- On Windows, tabs sit in the title bar, with snap layouts and light and dark mode that follow the system. You get tab tooltips, Chrome's tab menu, muting, and a speaker icon on tabs that play sound.
- Profiles on Windows: tab groups in each profile's colour, the profile manager, export and import, and dragging a tab to another profile.
- Link routing on Windows works with the profile and window picker. It shows live window previews and uses Windows virtual desktops in place of Spaces.
- Passwords on Windows: the built-in password manager or Bitwarden. Unlock with Windows Hello, and fill and save passwords on sites. Keys are kept in Windows Credential Manager, and copied passwords stay out of the clipboard history.
- Autofill on Windows: fill and save forms, with export and import in Settings → Autofill.
- Ad blocking on Windows, with the shield button and its popup, the blocked requests window and the element picker.
- Developer tools on Windows, docked in the tab or in their own window (F12, Ctrl+Shift+I/J/C). Tabs opened from a tab that has them open start with them on.
- Bookmarks on Windows: the star, the bookmarks bar with site icons and dropped links, the menu, the manager, and Undo after deleting.
- History, clear browsing data, reopening closed tabs and session restore on Windows.
- Downloads on Windows, with a list under the toolbar button and progress on the taskbar.
- On Windows: address bar suggestions, the command palette (Ctrl+K), find in page, zoom, printing, full screen, and the task manager with pause and unload.
- On Windows: page dialogs, permission prompts, the crash page with Chrome's names for crash codes, the screen sharing picker, the blocked pop-ups indicator, the settings window with live reload, and help (F1).

### Changed

- Brouk now remembers whether a window was maximised when it restores your last session.

### Fixed

- Sign-in pages that forward you on by themselves no longer clutter your history.
- New tab pages always open at 100 % zoom.

## 0.2.1 – 2026-10-29

### New

- Open-source licences page: Help → Open-Source Licences opens a tab that lists Brouk's licence and every third-party component with its licence text, including Chromium's notices. About Brouk points to it.

### Changed

- Updated the browser engine to Chromium 156 (CEF 156.0.14).

### Fixed

- Fixed a rare crash when opening a link from another app.

## 0.2.0 (beta) – 2026-10-28

### New

- **Task manager**: a new window that lists open tabs and the browser's background tasks, grouped by process, with memory, CPU, network use and process IDs. From it you can pause or unload tabs to free up resources. A paused tab shows a still picture of the page until you resume it. Settings let you adjust the task manager, and help has a new section on it.

## 0.1.2 (beta) – 2026-10-27

### New

- Profiles can now use your Bitwarden vault for passwords, through the official Bitwarden command-line tool. Brouk finds, fills, saves and updates logins in the vault. New logins can go to a folder or collection you choose.
- While the vault is locked, the key icon shows a lock. To unlock, click the key icon or a login field, then use Touch ID or your master password. A spinner shows while the vault unlocks. If you type the wrong master password, the sheet stays open so you can try again.
- Logins marked "master password re-prompt" are never filled automatically. Brouk asks before filling them.
- The vault locks after a set idle time, when your Mac sleeps or the screen locks, and when you lock it from the passwords page.
- Bitwarden logins work the way they do in Bitwarden. A login saved for a site's base domain fills on every host of that site, whether the page uses http or https. On http pages, logins still fill only when you click a login field.
- Self-hosted Bitwarden servers that use certificates your Mac trusts work out of the box.

## 0.1.1 (beta) – 2026-10-27

### New

- Help: open the built-in help from the Help menu to read how Brouk's features work. Settings and other parts of the app have "?" buttons that open the matching help section.

### Fixed

- Automatic updates now find new releases. The previous release was published without its update information, so the browser couldn't see it.
- Bold text in release notes now appears correctly in the update window.

## 0.1.0 (beta) – 2026-10-26

### New

- **Profiles side by side:** each profile keeps its own cookies, cache and storage. Its tabs form one labelled, coloured group in the tab strip, and several profiles can share a window. A profile manager creates, renames, recolours, deletes, exports and imports profiles.
- **Link routing:** set Brouk as your default browser, and links from other apps open in the right profile based on your rules. When several profiles or windows fit, a picker with window thumbnails lets you choose. Links wrapped by common mail and chat security services are routed by their real address. You can edit the rules in Settings → Links, in Settings → Profiles or in the profile manager.
- **Tabs:** pinned tabs, tabs that shrink and collapse when space runs out, close other tabs or tabs to one side, duplicate a tab, reopen closed tabs (Shift+Cmd+T), and a speaker icon that mutes tabs playing sound.
- **Session restore:** the windows and tabs open when you quit come back at the next start. After a crash, you are offered to restore your pages.
- **Address bar suggestions** from your history and your search engine, with inline completion.
- **Command palette (Cmd+K)** that finds open tabs, browser actions and settings.
- **Settings page (Cmd+,):** settings are grouped by topic, with a tab for each profile. Changes apply right away, and settings can be exported and imported. Every keyboard shortcut can be changed.
- **History (Cmd+Y)** across all profiles, grouped by site or by day. You get powerful search filters, a read-only SQL query editor, a Clean up tool that keeps the sites you care about, and Clear browsing data. You can also list sites that are never recorded.
- **Bookmarks:** star button, bookmarks bar, Bookmarks menu, bookmark manager, and HTML import and export. Bookmarks can be linked to a profile and show site icons.
- **Downloads:** a toolbar button with a progress ring, plus a downloads page (Option+Cmd+L) across all profiles. You can pause, resume, retry, open, show in Finder and drag out downloads. Each profile can have its own download folder.
- **Password manager:** saves logins and fills them in, generates passwords and shows 2FA codes. It can read a site's 2FA QR code straight from the page. A passwords page (Option+Cmd+P) is protected by Touch ID and offers CSV import and export and a checkup for weak, reused and breached passwords. Profile exports can include passwords, protected by an export password.
- **Autofill** for contact, address and company details (including Czech and EU company and VAT IDs and IBANs). It avoids saving duplicates, and you can manage entries in Settings → Autofill.
- **Built-in ad blocking:** filter lists for each profile, your own filters, an element picker, a shield button that shows what was blocked, and optional Secure DNS.
- **Developer tools:** Chromium DevTools docked in the tab. Extra tools for requests (with Postman export), JWT tokens and site data. Rules can redirect, block or change headers, and JSON is shown as a searchable tree.
- **Site permissions** prompts like Chrome's, and a site info popover with connection security and certificate details.
- **Everyday browsing:** find in page, zoom remembered per site, printing, page full screen, Chrome-style context menus, and a pop-up blocker with an address bar indicator. Brouk asks before opening links in other apps, lets you choose which screen or window to share, and shows a crash page with reload.
- **Automatic updates** on a stable or beta channel.
