<p align="center">
  <img src="assets/rex_toolkit_logo.png" alt="Rex's Toolkit logo" width="180">
</p>

<h1 align="center">Rex's Toolkit</h1>

<p align="center">
  A free, all-in-one Windows utility app built to keep useful everyday tools in one polished place.
</p>

<p align="center">
  <a href="https://github.com/Rexarater/rex-toolkit/releases/latest"><strong>Download the latest release</strong></a>
  &nbsp;|&nbsp;
  <a href="https://github.com/Rexarater/rex-toolkit/issues/new">Report an issue</a>
</p>

Rex's Toolkit is a native Windows desktop app with a customizable interface, saved favorites, multiple themes, built-in update support, and a growing collection of practical tools. It is free to download and use.

## Getting Started

1. Open the [latest release](https://github.com/Rexarater/rex-toolkit/releases/latest).
2. Download the `RexsToolkit_v*.zip` file under **Assets**.
3. Extract the entire ZIP to a folder of your choice.
4. Run `RexToolkit.exe`.

Keep `RexToolkit.exe` and the included `tools` folder together. The release already contains the helper programs needed by features such as media downloading, music analysis, file transfer, and driver-enhanced macro playback.

Rex's Toolkit currently supports Windows 10 and Windows 11. Windows may show a SmartScreen prompt for a newly downloaded build; review the publisher and file before choosing to run it.

## Included Tools

| Tool | What it does |
| --- | --- |
| **Auto Clicker** | Repeats a keyboard or mouse output while an activation bind is held, or toggles clicking on and off when Toggle Mode is enabled. Supports keyboard keys, mouse buttons, alternating outputs, adjustable speed, and remembered binds. The activation bind only runs while the Auto Clicker page is open. |
| **Macro Recorder** | Records keyboard and mouse actions with timing, lets you test a recording before saving it, and replays it with configurable looping and emergency-stop controls. A compact always-on-top control strip is included for games and other full-screen workflows. |
| **File Converter** | Converts one or more images between WEBP, PNG, JPG/JPEG, and BMP with drag-and-drop, save-location prompts, conflict handling, and format-specific options. Available WEBP support depends on the Windows codecs installed on the computer. |
| **Video Compressor** | Compresses a video to fit under a chosen file size using FFmpeg. Accurate mode uses two-pass H.264 encoding; Fast mode uses a quicker one-pass encode. The tool verifies output size and can retry automatically at a lower bitrate. |
| **Video & Image Editor** | Trims, splits, combines, and reorders video clips on a simple timeline, or crops, rotates, and draws on images. Supports drag-and-drop, clipboard paste, undo/redo, quality presets, and optional per-user File Explorer integration. |
| **YouTube & SoundCloud Downloader** | Analyzes direct YouTube video and SoundCloud track links, then saves authorized media as MP4, editor-compatible MOV, MP3, or WAV. Quality selection, metadata preview, and a beta Essentia-powered BPM and key finder are included. |
| **Equalizer** | Applies headphone-specific recommended EQ and simple sound preferences to supported Windows audio outputs. Includes per-output profiles, automatic clipping protection, graphic and parametric editing, local measurement import, and tray shortcuts. The complete Rex's Toolkit bundle includes an optional, guided Equalizer APO setup for real system-wide processing. |
| **Anime Tracker** | Searches AniList, displays anime details, characters, and voice actors, and keeps a local watchlist with episode progress, statuses, notes, airing information, and sequels. Public AniList and MyAnimeList profiles can be imported without sharing a password. |
| **Reminders** | Creates local reminders using regular date/time controls or smart titles such as `Call HCC on the 25th at 11am`. Supports recurring reminders, categories, priorities, notification sounds, and tray/startup behavior so alerts can continue in the background. |
| **Security Center** | Reviews sign-ins, Windows protections, startup changes, security events, network neighbors and PC connections. Away reports summarize noteworthy activity between departures and returns. |
| **(Beta) Smart File Transfer** | Sends files directly between Rex's Toolkit users with a transfer code. It tries LAN first, can attempt Direct Host through temporary port mapping, and includes a manual WebRTC peer-to-peer fallback. Availability depends on both users' networks. |

## App Features

- Click a favorite to open it, or hold the left mouse button and drag to rearrange it. Move near the top or bottom to scroll, release to save, or press **Esc** to cancel. New favorites appear at the end. All Tools keeps its original order.
- Searchable **All Tools** grid. Choose 1–6 cards per row for both All Tools and Favorites in **Settings > General > Tool cards per row**. Narrow windows show fewer columns when needed.
- Dark, light, and additional color themes
- Configurable default download folder and clock format
- Choice of opening to Favorites or All Tools
- Optional minimize-to-tray and start-with-Windows behavior
- Automatic background update checks with an in-app installer
- Remembered window size and position

See [Settings and local preferences](docs/SETTINGS.md) for notification rules, Windows shortcuts, portable backups, storage cleanup and validation. Open **Equalizer > Settings** for audio preferences.

## Security Center

Open **All Tools > Security Center** to review recent activity. **Login & access history** includes Windows Hello failures, explicit fingerprint logon rejections and all available Windows Security failed-logon types. If an older service is installed, choose **Update helper** on that page for full logon type coverage. Check **View coverage** before interpreting an empty timeline. Windows can withhold logs or omit individual failures.

On first open, choose **Enable** to set up enhanced monitoring with one Windows administrator prompt, or **Use limited monitoring** to continue with your account's permissions. The optional service starts automatically after a reboot and watches selected Windows events even while the app is closed. Updating, repairing or removing the service requires administrator approval. Open **View coverage > Sign-ins & unlocks** to check availability. Keep the app running in the tray for live alerts, startup comparisons and network checks.

**Security Center > Settings** saves changes automatically. Choose a sign-in threshold, toggle six notification categories, send a test notification, defer noncritical alerts during fullscreen use and set network discovery frequency. The defaults are three attempts in five minutes and 30 days of history. Exported JSON files are unencrypted and may contain sensitive details. [Security coverage and privacy](docs/SECURITY.md) explains the sources, limitations and recovery behavior.

## Age-restricted Downloads

If Analyze or Download fails because a video requires age verification, a popup matching the app's theme offers Chrome, Edge, Firefox, and Brave. Choose a browser where you can already play the video, then select **Use session and retry**. Rex's Toolkit locates the browser's most recently used cookie database automatically, including Firefox profiles registered outside its standard folder. No cookie-file selection is needed for browser mode. Normal downloads do not show this popup.

If the browser locks its cookie database, the popup waits for you to close its windows and background processes, then continues automatically. **Cancel**, closing the popup, or selecting another browser stops that wait; Rex's Toolkit never closes your browser itself. Missing sign-in data, inaccessible files, invalid cookie files, and unsupported encryption have separate explanations. A failed authenticated attempt returns to the same themed prompt for a manual retry or another browser choice.

If browser access is blocked, Rex's Toolkit automatically checks the Windows Downloads folder for cookie-named `.txt` exports and retries once with the newest matching export. It checks Netscape format, the current site's login cookie names, and expiration dates. It does not search nested folders or browser databases. An export that fails does not start another automatic retry.

Chrome does not automatically create a readable `cookies.txt` backup. If no usable export exists, the popup offers **Export instructions** and **Find export and retry**: export the signed-in site's cookies to Downloads once, then Rex's Toolkit can locate them without a file picker. The **Use a cookies file** option remains available for exports saved elsewhere. Some Windows browser encryption cannot be read by yt-dlp, even after closing the browser; locating the encrypted database again does not remove that limitation. See [yt-dlp's YouTube cookie export instructions](https://github.com/yt-dlp/yt-dlp/wiki/Extractors#exporting-youtube-cookies).

The choice applies only to the current video and is not saved in settings. Imported or automatically selected export files may be refreshed by yt-dlp when used. Local format and expiration checks do not guarantee that a session is still accepted by the site or that every video can be downloaded.

## Media engine and cache

Analyze keeps up to 16 public, on-demand previews in memory for five minutes from retrieval. Repeating an exact link reuses its title, duration, thumbnail link and format summary. Live, age-restricted and signed-in analyses bypass this cache. **Clear** removes all previews. A failed download invalidates that link, and replacing the extractor invalidates its previews.

The downloader, video compressor and editor share an FFmpeg hardware check. A successful GPU check lasts up to 30 minutes. A CPU fallback lasts one minute so a busy GPU gets another chance. Replacing FFmpeg or failing a hardware encode triggers a fresh check on the next request.

Each download uses a temporary folder beside its destination. Rex's Toolkit moves the finished file into place without overwriting an existing file and cleans up the job's fragments on cancellation or failure. If Windows blocks the final move, the error shows where to recover the finished file.

## Reminder Notifications

Reminder banners stay below the navigation bar on every page. Blue means **Due soon**, amber means **Due now**, and red means **Overdue**; each banner also names its status. Newly due reminders take precedence over older overdue ones, and the banner shows how many other alerts are waiting.

- **Complete** finishes a one-time reminder, or advances a recurring reminder to its next occurrence.
- **Snooze** immediately postpones the alert for four hours.
- **View** opens that reminder for editing.

Smart titles accept second-based durations such as `in 30 seconds`, `in 15s`, and `in 1 minute and 15 seconds`. The time field accepts optional seconds, such as `9:30:15`. Reminders are checked every second while the app is running, including in the tray; Windows scheduling or sleep can delay delivery.

Reminder regression checks can be run after configuring the release preset:

```powershell
cmake --build --preset windows-release --target RexToolkitReminderTests
ctest --test-dir build/windows-release -R RexToolkitReminderTests --output-on-failure
```

## Video Compressor Notes

Video Compressor version 1 accepts MP4, MOV, MKV, WEBM, AVI, and M4V inputs and creates MP4 output. CPU encoding is the quality-first default and Accurate mode uses two passes. Automatic GPU mode detects supported NVIDIA, Intel, or AMD hardware and falls back to CPU when hardware encoding is unavailable. Very small targets can cause poor visual quality. Metadata is removed by default; subtitles and additional audio tracks may not be preserved.

## Equalizer Notes

Equalizer uses a replaceable backend architecture and currently integrates with [Equalizer APO](https://sourceforge.net/projects/equalizerapo/) for real system-wide processing. The complete Rex's Toolkit bundle includes the unmodified official Equalizer APO 1.4.2 x64 installer, so no separate download is needed. Installation is optional and never starts without explicit consent: Rex's Toolkit verifies the bundled package, shows the exact Windows playback output it will configure, explains the system change, and waits for approval before Windows requests administrator access.

After approval, Rex's Toolkit runs the verified installer, enables the selected output through Equalizer APO's official Device Selector, and waits for its compatibility check. Existing configured outputs are preserved. If the endpoint cannot be matched exactly or Equalizer APO reports a compatibility issue, the official selector remains visible for manual confirmation instead of Rex's Toolkit guessing. Rex's Toolkit then creates a one-time backup, adds one managed Include line without replacing existing commands, and keeps its filters in a separate `rexs_toolkit_equalizer.txt` file. An existing compatible Equalizer APO installation is detected and reused. If setup requires an audio-service restart, Windows restart, or app restart, Rex's Toolkit records the pending setup locally and resumes with the correct next step.

The EQ applies to supported Windows audio on configured output endpoints. ASIO, WASAPI exclusive mode, and other paths that bypass normal Windows system effects may bypass it. True simultaneous per-application EQ is not exposed because this backend integration cannot honestly provide audio-session-specific DSP.

Headphone results are not bundled. **Update Profiles** opt-in downloads AutoEq's public result directory over HTTPS, and choosing an uncached model downloads its precomputed parametric-EQ result. Profile source and version are retained. Custom measurements can be imported and optimized locally with Rex's bounded native optimizer. Recommended correction is measurement-based and may vary with the individual unit, fit, seal, pad wear, and listener anatomy.

See [Equalizer Help](docs/EQUALIZER.md) for setup, supported paths, profile storage, imports, and advanced controls. See [Third-Party Notices](THIRD_PARTY_LICENSES.md) and the bundled [Equalizer APO source record](tools/equalizerapo/SOURCE.md) for licensing, source, and package-integrity details.
## Privacy and Safety

- Settings, favorites, reminders, macros, and anime progress are stored locally in the user's Windows AppData folders.
- Rex's Toolkit does not require an account.
- Network access is used only when a feature needs it, such as checking for updates, retrieving AniList data, importing a public anime list, analyzing a media link, or transferring a file.
- Smart File Transfer does not upload files to project-owned cloud storage. LAN and Direct Host use temporary HTTP hosting; manual P2P uses encrypted WebRTC data channels and public STUN servers. Direct Host may be unavailable on networks that block inbound connections or use CGNAT.
- The downloader is intended only for media the user is authorized to save. DRM-protected media is not bypassed.
- Equalizer audio processing and optimization are local. Profile updates download data only after the user requests them; audio, device identifiers, headphone selections, EQ settings, and measurements are not uploaded.
- Global macro shortcuts are available with Macro Recorder or its control strip open. Leaving both releases idle shortcuts and disarms recording. An active recording or playback keeps its stop controls. Sending the app to the tray stops Auto Clicker and releases its hooks.
- Standard Macro Recorder input needs no extra driver. Driver-enhanced input uses the optional Interception driver, which may conflict with anti-cheat software. Installation requires administrator approval and a restart. Switching to Standard or closing the app leaves installed Windows drivers in place.

## Updates

If a check times out, the network is unavailable or the release server reports a temporary failure, the toolkit quietly retries after 1 minute, then 5 minutes, then 15 minutes, then hourly while the app is running. A manual check replaces the scheduled retry. Downloading and installing still require your approval.

Rex's Toolkit checks for new releases at startup by default. You can turn off automatic checks or check manually in **Settings > Updates**. Before offering a newer package, the app checks its URL, size and SHA-256 digest against the published GitHub release. Both sources trust the same GitHub project. Unsigned releases lack independent publisher authentication. For signed installations, the replacement executable must have a valid matching signing certificate.

The update banner and **Settings > Updates** show download progress and a **Cancel** button. If the server omits the total size, the toolkit shows how much data has arrived. Closing the banner hides alerts for that version for three days. A newer release can still appear immediately. Hiding an active download leaves it running and defers the restart.

The toolkit stays open during preparation. Finish active jobs, save open projects and choose **Install & restart** when ready. You can discard the prepared update from **Settings > Updates** with **Cancel update**. Exiting before the restart also discards it.

The installer waits for the toolkit to exit, replaces the executable last and keeps the backup until the expected version opens its main window. If replacement fails or the new version exits before confirming startup, the installer attempts to restore and reopen the previous version and reports the failure. Unrelated files and local settings stay in place.

If Windows shuts down during installation, a process stays locked or automatic recovery fails, keep the `.rex-update-{…}\backup` folder beside the executable. An interrupted installation is flagged on the next normal launch. If the app cannot open, extract the complete official ZIP to a fresh folder.

The installer removes temporary files when it finishes. Startup maintenance checks for abandoned downloads and installation folders at least 24 hours old. It skips active updates, pending recovery and backups the installer has not explicitly marked as safe to remove.

Installing the app in a protected Windows folder may prevent an update from replacing files. A normal user-owned folder, such as a folder inside Documents, is recommended.

After an upgrade, **What's new** shows up to four highlights or the full changelog for releases with sections or a sign-off. It works offline. If the toolkit starts in the tray, the summary waits until you restore it. Dismiss it with **Got it**, the close button or Escape. Fresh installations start quietly.

Version 0.10.0 uses the [holiday changelog](docs/holiday-release-2026.json). Each name in `releaseFeatures` emphasizes the matching text in the corresponding opening bullet. Subsequent bullets appear under **Improvements**. For the next release, replace `releaseNotes`, remove `releaseGreeting` and `releaseSignature`, and update or remove `releaseFeatures`. Run `RexToolkitWhatsNewTests.exe --preview` to generate the dark and light previews.

When preparing a release, update `APP_VERSION` in `src/AppConstants.h` and `latestVersion` in `latest.json` before building. Add a short array of user-facing changes under a versioned key such as `highlights.0.9.0`. Keep previous arrays for people skipping releases. The popup falls back to the matching `releaseNotes` when there are no curated highlights. Build and run `RexToolkitWhatsNewTests` to check the bundled notes and dialog.

**Before publishing** build and run `RexToolkitUpdateTests` through CTest. Package the final build as `RexsToolkit_vX.Y.Z.zip`, including the executable, tools, assets, docs and notices. Set `downloadUrl` to `https://github.com/Rexarater/rex-toolkit/releases/download/vX.Y.Z/RexsToolkit_vX.Y.Z.zip`. Run `Get-FileHash -Algorithm SHA256 -LiteralPath .\dist\RexsToolkit_vX.Y.Z.zip` and copy the 64-character hash to the `sha256` field in `latest.json`. Upload that exact ZIP before publishing the manifest. Recalculate the hash if the ZIP changes. The updater trusts the HTTPS manifest and checks package integrity against it. Publisher signatures are not currently used.

## Building From Source

Most users only need the packaged ZIP from the Releases page. To build the project yourself, install:

- Windows 10 or newer
- CMake 3.20 or newer
- Visual Studio with **Desktop development with C++**

From a Developer PowerShell or Developer Command Prompt:

```powershell
cmake --preset windows-release
cmake --build --preset windows-release
```

The executable is created at:

```text
build\windows-release\RexToolkit.exe
```

Visual Studio can also open the repository as a CMake project. Select the `windows-debug` or `windows-release` preset. If an older configuration used the wrong generator, remove the generated `build` folder and configure the project again.

New tools are registered in `CreateToolRegistry()` inside `src/ToolkitApp.cpp`. The registry supplies navigation, search, favorites, and launch metadata.

## Third-Party Components

Rex's Toolkit bundles or integrates with several third-party projects:

- [yt-dlp](https://github.com/yt-dlp/yt-dlp) for supported media retrieval
- [FFmpeg](https://ffmpeg.org/) for media processing and conversion
- [Essentia](https://essentia.upf.edu/) for music analysis
- [libdatachannel](https://github.com/paullouisageneau/libdatachannel) and [OpenSSL](https://www.openssl.org/) for WebRTC file transfer
- [Interception](https://github.com/oblitum/Interception) for optional driver-enhanced macro input
- [Equalizer APO](https://sourceforge.net/projects/equalizerapo/) as the optional system-wide audio backend; the complete x64 bundle carries its unmodified official 1.4.2 installer and GPL-2.0 license
- [AutoEq](https://github.com/jaakkopasanen/AutoEq) result documents for opt-in headphone profiles; the AutoEq application and measurement database are not bundled
- Windows Imaging Component for image conversion
- AniList's public API for anime metadata

Applicable third-party license files are included with bundled components. Equalizer-specific notices are in [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md).

## Feedback

Found a bug or have an idea for another useful tool? [Open a GitHub issue](https://github.com/Rexarater/rex-toolkit/issues/new) with a clear description, the Windows version being used, and steps to reproduce the problem when possible.

Developed by **Rexarater**, with special thanks to **Addion**.
