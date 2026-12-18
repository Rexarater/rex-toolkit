# Settings and local preferences

## Using the workspace

Open **Settings** in the main navigation. The Preferences group contains General, Appearance, Notifications, Windows Integration and Data & Storage. Updates and About are under Application.

The new pages share a centered workspace up to 1,280 logical pixels wide, a 220-pixel navigation rail and a 20-pixel gap. The existing palette supplies the controls and selection colors. Rows combine a title and short description with a switch, choice menu, action or status. Switches show On or Off in text. Controls have shared drawing and hit bounds, disabled states, named Windows button counterparts and keyboard focus rings. Use Tab or Shift+Tab, the up and down arrows and Space or Enter. Themed dropdowns support arrow keys, Home, End, Page Up and Page Down. Press Enter to select or Escape to cancel. Use the mouse wheel to scroll longer lists. Content scrolls beneath the main navigation. In short windows the rail scrolls with the content when necessary.

**[Appearance](APPEARANCE.md)** has three tabs. Themes contains palette selection, accent colors and saved looks. Background Studio edits images and gradients. Interface controls materials, layout, clock and motion. Tool cards per row moved from General to Interface and still applies to both Favorites and All Tools.

### General

- Start with Windows reads the current account's Run entry. Launch minimized changes the startup command and is available only when this installation is registered. An existing tray startup command keeps its behavior. A different installation's command is left alone. Windows may independently disable registered startup apps.
- Choose Exit, Minimize to tray or Ask every time. Exiting stops in-app reminders and monitoring. An independently installed Security Center service can continue running. Optional exit confirmation reuses the updater's active-work checks.
- The tray icon can remain visible. A hidden window needs the icon even if the preference is off. If Windows refuses the icon, the window minimizes to the taskbar. The app handles an Explorer restart.
- Choose Favorites or All Tools as the start page. Opting into beta tools leaves the release channel unchanged.

### Notifications

Windows desktop delivery, sound, reminders, security, completed downloads and transfers, conversions and video compression, and automatic update announcements have global controls. The existing reminder foreground behavior has a separate switch. Security Center still decides which events warrant an alert. Its detailed filters and gaming option remain effective. Turning off desktop notifications does not stop monitoring, timers or jobs. In-app reminders remain visible.

Quiet mode uses Windows notification state and the existing foreground-window fullscreen check. Only a pending queue schedules a five-second retry. Urgent security alerts can skip the app's fullscreen rule. The app still checks Windows suppression. Deferred activity is summarized when delivery resumes. The latest 32 entries are kept in memory for the current session, with generic titles, source, time, status and relevant destinations. Older deferred counts still contribute to the summary. No message bodies or event records are written to notification history. Exiting ends the session and discards pending notifications.

**Send test** reports submission, deferral or failure. “Sent to Windows” means Windows accepted the request. It cannot confirm the user saw or heard a balloon. Windows notification policy, Focus settings and sound settings can affect delivery.

### Windows Integration

- The existing per-user **Edit in Rex's Toolkit** command checks every supported media extension against the current executable. The registration is no longer silently reapplied on startup. Windows 11 may put it under **Show more options**. Extra converter and compressor verbs were deferred because they need additional file-routing behavior. No shell extension was introduced.
- Choose one Ctrl+Alt+letter shortcut to show the app, or choose None. Registration uses RegisterHotKey and reports conflicts. The previous binding is restored on failure when available. No new input hooks were added. Per-tool global shortcuts were deferred to limit conflicts.
- The tray menu can show available Favorites in their existing order. Equalizer controls remain independently configurable.
- Desktop and Start menu launchers are per-user shell links. Their expected location, marker, target and arguments are checked before removal. Unrelated links are left alone.
- For a portable uninstall, remove the two owned shortcuts, disable Explorer integration and Start with Windows, then exit. The shortcut registration ends with the process. The repository does not supply an application uninstaller that can perform these steps after someone deletes the program folder.

### Data & Storage

Choose, open or restore the default output location. Individual tools can have their own destinations. Selection tests write access with a temporary delete-on-close file. Unavailable configured destinations no longer silently fall back in the editor and single-file conversion dialogs.

**Measure** runs on demand on a worker. It reports logical file sizes under the toolkit's application data, persistent cache and installed tools directories. Reparse points are skipped and each traversal is capped at 50,000 entries. Partial results are labeled. These figures are neither free disk space nor a total installation size.

**Clear cache** is deliberately limited to versioned artwork in the Anime Tracker cache. The confirmation gives the measured allowance. Active work blocks the action, locked files are skipped and removal is bounded by the confirmed amount. Other temporary data stays with existing maintenance policies to avoid deleting active jobs, user exports, dependencies or recovery files.

**Export**, **Import** and **Reset** cover portable application preferences only. This includes start page, columns, closing behavior, exit confirmation, tray visibility and Favorites menu visibility, global notifications and automatic checks. The columns field stores the last manual count. Auto layout and other visual preferences travel in appearance presets. Global export excludes Favorites membership and order, beta tools, global hotkeys, startup, Explorer, output paths, tool profiles, security history, credentials and other machine data. Import requires a flat version 1 JSON file with an exact set of keys, valid types and supported values. Duplicate keys, oversized content, nested data, extra fields and conflicting close settings are rejected. The preview describes affected preferences before confirmation. Reset does not erase user files or change registrations.

### Updates

Read notes opens a themed, scrollable view for the installed version or an available update. Select individual passages or use Copy all to copy the full list.

The page shows the installed build, latest known release, last successful check, failures, progress, sizes, release notes and links to release history. A failed or stale check cannot produce a current “up to date” result. An available result older than 24 hours requires another check before downloading. Startup checks and retries can be disabled. Downloads and restarts require user action. Active tasks block installation, and an open editor project triggers a save reminder. You can cancel a download or discard a prepared update.

**Trust boundary.** The app accepts its compiled HTTPS manifest location and exact versioned project package URL. It disallows metadata redirects. Before offering a newer version, it compares the version, stable publication status, full asset URL, byte count and SHA-256 digest against the [GitHub release API](https://docs.github.com/en/rest/releases/releases). Missing or inconsistent release evidence blocks installation. Release maintainers must publish the matching uploaded asset with a digest before updating the manifest.

The installer checks the actual file size and ZIP hash, restricts archive paths and expanded size, caps entry count and rejects Windows reserved device names. It checks the main executable with [Windows Authenticode](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.security/get-authenticodesignature). When either executable is signed, both must be valid with the same signer certificate. A changed certificate or transition to signing requires a manually reviewed upgrade. Existing file backups, startup confirmation, rollback and interrupted-install recovery remain.

**Unsigned releases still depend on trust in the GitHub project.** The local release build is unsigned. Its confirmation explicitly warns that both sources share the same account. The second check helps with manifest-only errors or changes. It cannot authenticate the publisher against a compromised project. Executable signing alone also does not sign the whole ZIP. No independent release signing key was supplied. Deliberately omitted automatic downloads, unattended restarts, a fake Beta channel and independently signed archive claims.

### About

The identity panel uses the existing logo, version and build date, credits Rexarater and thanks Addion. GitHub, issues and feature requests use the existing project. Support Development remains hidden pending a verified URL. The read-only notices viewer includes the packaged notices and available QuickJS-NG, Equalizer APO and Interception license files. It distinguishes bundled tools and optional installers, build dependencies, AniList and Windows codecs. It does not infer installed drivers from installer files.

**Preview & copy** displays a local allowlist of build, architecture, Windows version, JSON library version and configuration or registration states. No file paths, user names, addresses, authentication material or event history are collected for this summary. Nothing is uploaded.

### Equalizer

Open **Equalizer > Settings**. The gear opens a tool-owned view using the same row layout and returning to the tool with Back. Existing Equalizer APIs supply startup behavior, per-output memory and automatic application, database version and profile updates, clipping headroom, tray controls, audio setup, backend state and technical controls. Advanced diagnostics retain their beta gate. Headphone editing and selection stay on the main tool page. No profile conversion, new audio configuration, driver installation or backend migration is performed by opening settings.

## Persistence and implementation

The host adapters and reusable layout live in [ToolkitSettings.inl](../src/ToolkitSettings.inl). [SettingsCore.h](../src/SettingsCore.h) defines the portable schema, delivery policy and bounded history. [SettingsWindows.h](../src/SettingsWindows.h) contains the file, shell and storage helpers.

The app continues using settings.txt with the existing keys and additional global keys. New writes use UTF-8, an exclusive sibling lock, a comparison with the originally read bytes, a flushed temporary file and same-directory replacement. A stale writer cannot silently replace a newer file. New controls roll back failed saves and report the failure. Existing tool repositories, Favorites, security data and Appearance keys remain separate from the portable schema. No new service, telemetry or kernel driver was added.

## Implementation validation

- Windows x64 Release built successfully. All 11 CTest suites passed in 7.88 seconds on the validation run. These included Settings, Updates, What's New, Security, both media authentication suites, Reminders, Cache, Equalizer, Equalizer packaging and UI components.
- Settings fixtures exercised JSON round trips, unsupported versions, duplicate and malformed values, excluded fields, delivery gates, retention, read-only and conflicting writes, output probes, isolated shell link creation and ownership checks, measured bytes and cleanup exclusions.
- Updater fixtures used a loopback server, release JSON, local archives and a disposable installation. They exercised interrupted downloads, digest and source rejection, mocked signer mismatch, real unsigned PE inspection, unsafe paths, cancellation, successful handoff and rollback. No production update ran.
- A separate offscreen Win32 harness used an isolated preferences directory and disabled normal startup, input hooks and real registration. It exercised all seven categories plus Equalizer settings at 96, 144 and 192 DPI. The 144 DPI case used a 920 × 560 logical window and the light palette. The other two used 1,140 × 910 and the dark palette. It checked control bounds, labels, keyboard traversal, scrolling, saving and reloading, the old startup preference, Unicode output paths, blocked notifications, active-task detection, stale update display and diagnostic path exclusion.
- After one warmup, ten offscreen paint calls per page and DPI averaged **1.00–2.57 ms per paint** across the 24 combinations on this machine. About caches a DPI-sized copy of the existing logo. This is a drawing measurement from a local harness. It excludes startup, real desktop composition, background artwork, live audio, user input, CPU utilization and gaming performance.
- See [Appearance implementation and validation](APPEARANCE.md) for compatibility checks and rendering measurements.
- Remaining live checks include actual sign-in and reboot, tray recovery after Explorer restarts, Explorer registration, Start and Desktop folder policies, a conflicting global shortcut, assistive technology, fullscreen and Do Not Disturb delivery, audio device switching and a real published update. These should use a disposable Windows account or controlled release environment. No real registrations, startup settings, audio profiles or production installation were changed during testing.
