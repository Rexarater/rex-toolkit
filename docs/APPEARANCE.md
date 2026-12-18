# Appearance studio

## Before the redesign

ToolkitApp held six palettes, separate clock, theme and column keys, 29 appearance fields and three parallel implementations of layout, painting and hit testing. The old preview duplicated parts of the full wallpaper compositor. Windows Imaging Component scaled decoded images to 2560 pixels on the long side. GDI+ rendered a full bitmap synchronously and GDI blitted its native copy. Strength mapped to different opacity curves for panels, headers, controls, menus and inputs. Glass used a light overlay and border treatment. The clock polled every 200 ms.

## Compatibility contract

Keep the original settings.txt keys and enum indexes. Theme, clockFormat and toolGridColumns remain the same sources for application state. Retain relative image references, enabled state, type, opacity, blur, darken, tint, blend, offsets, zoom, rotation, vignette, effect preset, readability, both gradient colors, direction, strength and blend. Retain material, strength, highlight override and color, glow and scrolling. Legacy scaleMode and position are metadata. The original compositor always used cover geometry with normalized offsets. New fitting behavior must be opt-in. Low, Medium and High vignette correspond to edge alpha 45, 85 and 130. Existing custom High Contrast backgrounds must never be reset by selecting a palette or opening the editor.

## Implemented workspace

See the [final polish report](APPEARANCE-POLISH.md) for current screenshots and test results. The [layout report](APPEARANCE-REFINEMENT.md) describes the previous pass.

Open **Settings → Appearance**. The three tabs share the Settings rail, theme colors, typography and one layout that produces both the drawing geometry and the controls for mouse and keyboard navigation. Appearance alone uses a centered 81% desktop layout, expanding toward the window edges on smaller displays. The tabs and action toolbar remain above the scrolling controls. Each tab remembers its position during tab switches. A wide window keeps the preview beside the controls as they scroll. Narrow windows stack the preview above the controls.

The live preview uses the actual wallpaper cache, toolbar clock, grid count, surface renderer, button styles and app icons. Choose Tools, Settings, Dashboard or File tool. Use **Expand preview** to inspect the scene in the workspace. **Close preview** or Escape returns to the same scroll position. The sample dashboard uses fixed example data. Previewing a preset temporarily replaces the scene with a representative grid. Background Studio replaces the sample controls with a canvas that follows the main window aspect ratio.

### Themes and accents

- Choose Dark, Light, Midnight, Forest, Rose or High Contrast. Each miniature uses the palette definition. A check mark and a border identify the current selection.
- **Follow Windows theme** is opt-in. Map light and dark Windows app mode to separate palettes. The app listens for Windows preference changes. Choosing a palette manually takes control again.
- Accent color moved from Interface. Choose the theme default, ten swatches, the Windows RGB picker, a six-digit HEX value or one of six recent colors. Select the HEX value to edit it in place. Enter applies a valid value and Escape cancels. The accent drives active controls, selection, sliders, switches and pointer glow. Wallpaper tint still uses the palette tint so accent-only edits leave the wallpaper alone.
- **Restore High Contrast defaults** explicitly selects the palette accent, disables the background and uses solid surfaces. It keeps the picture reference. Choosing High Contrast by itself preserves customizations.

### Complete appearance presets

**Save current** stores the palette and Windows mappings, accent, wallpaper and adjustments, gradient, material, card layout, scale, spacing, clock and motion together. Choose **Apply** or use the adjacent menu to rename, duplicate, update from the current appearance, delete or export. Import adds a miniature and summary to the library first. Applying an image preset loads its picture before changing preferences. Recover a missing picture by replacing it in Background Studio and updating the preset.

The separate local library, **appearances.json**, holds up to 32 entries. Writes use the existing locked replacement mechanism. Shared **.rxtheme** files have a versioned JSON header of up to 16 KiB and, for a custom-image source, the original raster bytes. Export asks before including the image, which can carry metadata even when the background is switched off. Only share images you intend to send. The format contains no source paths, executable actions, tool profiles, network records or account settings. Import checks the format, field set, types, ranges, name and image payload. There is no archive extraction.

### Background Studio

- Switch between Default, Custom image and Gradient. The enable switch keeps the assigned source. Browse, drop a picture, replace it, select from four recent images or detach it. Operations leave original files alone.
- Drag the picture, use the wheel or enter zoom directly. Center, rotate, reset, or switch between Fill and Fit. Fill keeps the historical crop. Fit includes the rotated image bounds at 100% zoom and uses theme color around the picture. Guides are optional. Before shows the original picture with the current framing and removes all adjustments within the canvas. After returns to the edited view. Offsets remain relative to the viewport.
- Control opacity and expand brightness, contrast and saturation when needed. Eight cached thumbnails show Original, Subtle, Blurred, Dark Glass, Cinematic, Vibrant, Monochrome and Minimal. Choosing a finish replaces the color and effect adjustments, including setting theme tint to zero. Original also disables the readability shade floor. All preserve framing. Undo restores the previous settings. Blur, theme shade, continuous vignette and palette tint share the compositor. Blend controls whether the tint applies. Protect readability enforces at least 20% theme shade in Light and 32% elsewhere.
- Choose linear or radial gradients, six color pairs, intensity and blending. Linear gradients have direction shortcuts and an exact angle. Edit both endpoints and optionally add a third stop. Select a handle to edit its color by picker or HEX. Drag the middle stop or set its position from 1% to 99%.
- Newly imported PNG, JPEG, BMP and WebP images require a working Windows Imaging Component decoder. Validation reads the first frame in strips and limits inputs to 64 MiB, 64 million pixels and 16,384 pixels per side. The managed backgrounds folder accepts up to 512 MiB. New copies use SHA-256 names and matching file contents for reuse. Existing names stay valid. Reset and removal leave managed files on disk to protect preset references.

### Interface

- Compare Solid, Translucent and Glass. Strength ranges from 35% to 100% where applicable. Different control types use different opacity curves, so the value describes strength. Glass adds a light sheen and edge treatment.
- Select 90%, 100%, 110% or 125% main-window scale on top of Windows DPI. Larger values adapt to available space. **Ctrl+0** inside Appearance restores 100%. Native dialogs keep Windows sizing. Compact, Comfortable and Spacious affect grid spacing and settings rows.
- **Tool cards per row** moved from General. Auto or a preferred count of one through six applies to both Favorites and All Tools. The grid reduces the count when necessary. Long tool titles can wrap to a second line.
- **Clock and date** moved from Themes. The four legacy formats remain, along with weekday in 24-hour time, time-only formats and local short or full dates. Hide the clock or turn off seconds.
- Adjust glow intensity and radius when enabled. Under **Rendering style**, Minimal, Balanced and Enhanced set material, strength, scrolling and glow together. Other choices stay intact. Reduced motion and Windows animation preferences suppress decorative glow, switch motion and smooth scrolling where supported.

### Saving, recovery and accessibility

Ordinary changes save automatically. The toolbar reports a saved change only after the write succeeds. Slider and canvas gestures preview values during interaction and commit at the end. Wheel zoom waits 180 ms after input. Select a numeric value for exact entry, use arrow keys on a focused slider or reset it individually. Failed settings writes restore the previous configuration. **Undo** and **Redo** restore up to 32 committed looks in memory, including complete preset applications. New edits clear the redo stack. Reset theme, background or interface separately. Reset appearance asks for confirmation and leaves the library and managed files in place.

Shared button labels use a relative luminance check with a 4.5 to 1 contrast target and black or white fallback on affected fills. Keyboard focus outlines, selected check marks, named controls, numeric values and explicit On/Off text supplement color. Security severity colors stay independent. Arbitrary wallpaper and transparency combinations can still require manual adjustment. High Contrast defaults provide a recovery path.

## Migration result

**The original customized look was preserved in the migration check.** An isolated copy of the current appearance keys and referenced JPEG was used. The real settings file was left alone. High Contrast, the custom #FF0606 accent, image reference, position, zoom, rotation, opacity 100%, blur 12, shade 25%, high vignette, zero tint, disabled readability protection, Translucent at 86%, four cards and weekday 12-hour time survived. The harness compared the serialized look and separate image reference after saving and reloading, including glow, scrolling, blend and gradient fields. The 1920 × 1080 wallpaper before and after produced the same rolling pixel hash, 7986573458722717628, over premultiplied 32-bit pixels. This comparison covers the wallpaper. The settings UI itself has changed.

The app still reads and writes the legacy fields. A version 1 **appearance.studio** extension adds new choices, including the Auto layout flag, continuous vignette and explicit Fit. **appearance.recent** stores recent items separately. A missing or invalid extension leaves legacy choices in force. Portable global settings continue to store the last manual card count. Use an appearance preset to transfer the complete look.

## Implementation and resource ownership

- **AppearanceModel.h** defines Wallpaper, ThemePreferences, SurfacePreferences and Look. The same field definitions drive preset serialization and validation. **Contrast.h** holds foreground selection.
- **StudioWorkspace.inl** owns the shared preview, layout, tiles, swatches, sections, toggles, choices and sliders. **AppearanceStudio.inl** owns edits, persistence, asset operations, scaling, clock scheduling and Windows preferences. **Wallpaper.inl** provides a single compositor for full renders, drafts and image finishes.
- The original WIC decode bound of 2,560 pixels on the long edge remains. A smaller working copy up to 768 pixels supports a draft capped at 560 pixels wide. The UI coalesces drag updates. A background job works on an independent image copy for the full result. Version checks reject superseded results. The pipeline allows one full render and one asset operation at a time. Completion timers run only while work is pending.
- The native wallpaper cache releases its duplicate GDI+ bitmap after successful conversion. The preview caches seven small icons and eight image finishes. Retinting uses the existing alpha mask and a lookup table. Icons are refreshed only when their foreground changes. No extra decoded icon set is retained.
- A clock timer aligns with second or minute boundaries and stops while hidden, minimized or disabled. Glow follows pointer activity while active. These changes leave reminders, monitoring and other tool work independent. No new service, driver, elevated setup or graphics dependency was introduced.

## Initial redesign measurements, before the layout refinement

The Windows x64 Release build linked **RexToolkit.exe**. All 11 CTest entries passed in 8.12 seconds on the final run. These cover Settings, updates, What's New, security, both media authentication suites, reminders, cache, Equalizer, its packaging smoke test and UI components. Run **ctest --test-dir build/windows-release --output-on-failure** from the repository after building the release targets.

Permanent Settings tests exercise round trips, preservation of legacy fields, path checks, invalid schemas, duplicate and nested JSON, out-of-range fields, HEX parsing, grayscale contrast, rotated Fit geometry and the original six finish presets. Current tests also cover the two added finishes and legacy adjustment preservation.

A separate local MSVC optimized harness exercised the real paint and interaction functions in a hidden window with isolated settings. Startup integrations and hooks were omitted. Checks covered saving only after a slider release, undo, Fit, stop insertion and removal, keyboard layout selection, scale, clock, reduced motion, interface reset, library save and reload, preset application, missing image payload and path rejection, invalid raster rejection, deduplication, stale render handling and cache retention during accent changes. It generated views of all six themes, light gradients, narrow and wide settings, all four scale options, the tools grid, sample Favorites, File Converter, Security Center and an empty login history. The harness and screenshots are development artifacts in the local build directory.

### Wallpaper and memory

These are local elapsed times for isolated compositor calls including native conversion, using the same picture. Each full render is a single sample, with blur set to 12 or 0. Memory is process private KiB sampled after the blur-12 render. The process includes the test resources. Peak worker memory can be higher. GDI objects at those samples were 14, 15 and 15 in both versions.

| Viewport | Blur 12 before → after (ms) | Blur 0 before → after (ms) | Private KiB before → after |
|---|---:|---:|---:|
| 1920 × 1080 | 86.52 → 92.09 | 66.98 → 68.23 | 56,648 → 48,808 |
| 2560 × 1440 | 146.23 → 147.38 | 112.70 → 111.40 | 70,572 → 55,820 |
| 3840 × 2160 | 313.31 → 324.83 | 237.40 → 251.00 | 108,476 → 73,964 |

The first decode took 19.87 ms before and 28.02 ms with the added working copy. Full-size composition remains expensive. The interaction improvement comes from moving full-size work off the UI thread. The 560 × 315 draft alone averaged 8.97–9.04 ms across ten draws per viewport. Twenty simulated zoom moves with background and settings repaint at 1400 × 850 averaged 13.67 ms each. This excludes real mouse delivery and display latency.

### Settings redraw and theme switching

Warm offscreen **PaintSettings** averages over ten full repaints, excluding the main window wallpaper pass, in milliseconds. The dimensions and simulated DPI increase together.

| Viewport and DPI | Themes before → after | Background before → after | Interface before → after |
|---|---:|---:|---:|
| 1080p, 96 | 2.91 → 5.99 | 7.13 → 5.50 | 4.80 → 8.31 |
| 1440p, 144 | 4.84 → 8.28 | 10.51 → 8.57 | 6.73 → 12.35 |
| 4K, 192 | 8.22 → 11.11 | 17.55 → 10.32 | 13.87 → 21.68 |

The added controls and preview make Themes and Interface costlier to repaint. Background Studio was faster in these samples. At 1520 × 1000 the Interface tab averaged 4.39 ms for Solid, 6.25 ms for Translucent and 8.31 ms for Glass over 20 draws each.

During development, applying a palette and recalculating layout took about 202 ms per switch with the old icon pass. After optimizing that pass, two batches of 12 switches averaged 6.31 and 6.34 ms. These timings exclude settings writes, final wallpaper rendering and presentation. GDI counts stayed at 21, and both batches ended at 48,428 KiB private memory. This short run cannot establish long-term leak freedom. Comparing white and blue icon tints with the old matrix showed a maximum difference of one 8-bit channel level from rounding.

In separate approximately 2.18-second clock-only samples, seconds enabled produced two timer events. Minute mode and the hidden state produced zero events in their sample windows. Process CPU time rounded to zero in each final sample. This coarse timer check does not measure whole-app idle consumption. No GPU, gaming or live minimized/tray performance claim is supported by these results.

## Limits and remaining checks

**Partial implementations.** Glass simulates translucent material. Per-control backdrop blur would add costly passes to this GDI renderer. The preview illustrates four scenes. Preset tiles reuse available pictures. Use Preview to load a different saved picture on demand. The session history resets on exit. The gradient editor supports two anchors and one optional movable stop. Reduced motion covers shared animations and does not override every tool's internal animation. Image removal leaves files in the managed folder. There is no automatic garbage collection.

**Optional work deferred.** Additional stops and radial center or falloff controls need more editing space and validation. Global corner controls would require coordinated changes across native and custom controls. Wallpaper-derived accents and color temperature need extra image analysis or color processing. Clipboard image import would require additional format handling. Browse and drop cover local files. Expanded preview stays in the workspace. Additional page transitions and session-wide rollback remain deferred. Animated wallpapers, online sharing services, scripts and executable styles are outside the supported format.

**Outstanding manual validation.**

1. Switch Windows light and dark mode with distinct mappings. Restart, move between mixed-DPI monitors and check narrow, maximized and restored windows with long localized dates.
2. Exercise real drag and drop, native file and RGB dialogs, all modal preset actions and a transfer to another PC. Test installed codecs, a missing file, an interrupted write and a full managed folder.
3. Check keyboard-only and screen reader use, low-strength materials over bright pictures, populated event histories, media tools, Equalizer, menus, dialogs and live notifications. The automated checks do not certify accessibility across every tool.
4. Profile foreground, inactive, minimized and tray CPU and GPU use on physical hardware. Measure peak memory, prolonged switching, high-refresh scrolling and graphics recovery under load. The offscreen measurements cannot predict gaming impact.
