# Appearance Studio layout refinement

## Layout and interaction

In **Settings → Appearance**, the rail, title, tabs and action toolbar stay in view on desktop windows. Each tab remembers its scroll offset while switching tabs. The content has a single scroll region below the header. Smooth scrolling moves the controls within that region. Keyboard navigation brings focused controls below the fixed header. Narrow and short windows stack the preview and controls. At very small heights the rail can also scroll to keep every category reachable.

Only Appearance uses the wider centered workspace. It targets 81% width on large windows and uses up to 1,620 logical pixels on smaller desktops, subject to a 24-pixel minimum logical gutter. The preview stays on the right where space allows. Background Studio reserves more width for the canvas. Related groups flow side by side when their controls fit.

### Local screenshot comparison

The screenshots use the real Windows paint routines in an isolated test window at 2560 × 1400 and 96 DPI. The appearance was copied for testing. The two example presets are fixtures. Images are local build artifacts because they include a personal wallpaper. Replacing or cleaning the build directory can remove them.

| Page | Previous layout | Refined layout |
|---|---|---|
| Themes | [Before](../build/windows-release/before-0.png) | [After](../build/windows-release/after-0.png) |
| Background Studio | [Before](../build/windows-release/before-1.png) | [After](../build/windows-release/after-1.png) |
| Image finishes | [Before, scrolled](../build/windows-release/before-3.png) | [After](../build/windows-release/after-3.png) |
| Interface | [Before](../build/windows-release/before-2.png) | [After](../build/windows-release/after-2.png) |

The full workspace grew from 1,400 to 2,074 screen pixels at this size. The wallpaper canvas grew from 396 to 811 pixels wide. The maximum Background Studio scroll offset fell from 388 to zero even with the color sliders expanded. All three tabs fit in the test configuration. Extra presets, smaller windows and higher scaling can require scrolling.

## What changed

- **Themes** shows larger palette samples with contrasting text, navigation, panels, borders and controls. Selections use an accent outline, restrained tint and a check or underline. The accent group identifies Custom or Theme default and keeps swatches, recent colors, RGB picker, HEX and Use theme accent together. High Contrast defaults explain the separate changes to accent, background visibility and panels.
- **Saved looks** appear in cards with the name, palette, accent, source and material. Preview temporarily shows one representative look in the preview area. Back dismisses it without a write. Apply commits the configuration. The menu still provides rename, duplicate, update, delete and export. Import adds a library entry. The empty state explains how to get started.
- **Shared previews** include Tools, Settings, Dashboard and the File Converter sample. The dashboard uses fixed illustrative statuses and does not start monitoring. The controls and grid use existing painters, palette colors, density, tool count, DPI and clock formatting. A simulated pointer shows glow where enabled. The clock invalidates the relevant text regions and skips the wallpaper canvas.
- **Background Studio** puts Fill, Fit, Center, position reset, rotation buttons with hover hints, zoom and exact rotation below the canvas. Source and file details, adjustments and effects pair on wider screens. The filename is the locally stored name. Original dimensions come from the decoder where available. Replace, remove, drop, gradients and recent-image behavior remain available.
- **Before / After** affects the canvas alone. Before keeps Fit or Fill, pan, zoom and rotation. It sets full opacity and bypasses brightness, contrast, saturation, blur, shade, vignette, tint and the readability shade minimum. After restores the rendered result. Comparing does not change the saved look or add an undo entry.
- **Interface** groups material and clock settings alongside layout and motion where space permits. Material samples draw the actual panel treatment, border and switch over matching background details. Strength retains the existing role-dependent opacity curves. Glass retains the existing sheen. Quick styles compare all values that the style sets and show Custom after a mismatch. Motion preferences still gate glow and smooth scrolling.
- **History** stores up to 32 committed appearances during the session. Slider drags, wheel gestures, style changes, finishes and preset application each produce a single edit. Failed writes leave history untouched. Editing after Undo clears Redo. The Reset menu separates current-section reset from confirmed full reset. Presets and managed files stay on disk. No migration, file format, new dependency or change to global settings widths was required.

## What made the finishes dark

The old code started from the decoded picture and applied the finish once. It reset zoom, rotation, offsets and Fit for every tile, rendered at a fixed 180 × 58, then stretched that result into a differently shaped tile. Blur divides the render dimensions by **1 + floor(level / 4)**. A level of 24 therefore took that small image down to 25 × 8 before scaling it back up. That discarded much of the image detail. The saved finish values also genuinely suppress brightness. For example, Minimal uses 16% image opacity plus 36% theme shade. Against black this leaves roughly 10% image contribution before tint and vignette.

The gallery now retains framing, uses the window aspect ratio, scales the intermediate blur resolution to the viewport and keeps six bounded cached results. It refreshes for source, viewport, framing, palette, blend and readability changes. The same finish definitions drive preview and application. There is no artificial brightening. The gallery can collapse. Low-opacity choices can still look similar on a dark image.

Vignette is the edge alpha of a black overlay. The display shows the rounded opacity percentage of 255, so 130 reads as 51%. The numeric editor retains the original precise 0–180 alpha range. Blur is labeled as a level because this filter has no fixed pixel radius.

## Validation

The x64 MSVC Windows Release build linked RexToolkit.exe with no compiler warnings observed. All 11 CTest entries passed in 7.64 seconds. They cover Settings, UI components, updates, What's New, Security, media authentication, reminders, cache, Equalizer and its packaging smoke test. The permanent Settings tests cover workspace sizing, the history limit and branching after Undo, quick style matching and comparison framing.

A separate optimized local harness ran the toolkit's Windows layout and painting code with startup and hooks omitted. It used an isolated copy of the appearance settings and image, with separate application data and managed storage. It did not write to the user's preferences or preset library.

- **Preservation.** The test look used High Contrast, custom #FF0606, a 1616 × 906 JPEG, 86% Translucent strength, four tool columns and a 12-hour weekday clock. Saving and reloading retained the appearance values and image reference. The 1920 × 1080 wallpaper pixel hash was 7986573458722717628 in both builds for this look.
- **Editing.** The harness checked that slider movement did not save intermediate values, that release created one undoable edit, and that rotation, finish, quick style and preset edits could be undone and redone. It checked redo invalidation, preview isolation, Fit, thumbnail cache invalidation after zoom and rotation, middle gradient stop changes, automatic columns, scaling, clock seconds, reduced motion, Interface reset, image replacement, preset import validation, duplicate handling and rejection of stale wallpaper renders.
- **Navigation.** A 230-pixel scroll preserved header and canvas placement. Switching tabs and returning restored the content offset. Geometry checks found no empty, overlapping or out-of-bounds visible controls in the sampled layouts.
- **Visual checks.** The harness captured 47 post-change views with window sizes from 920 × 560 through 3840 × 2160, simulated DPI settings of 96, 144 and 192, all four app scale options, six themes and four preview scenes. Reviewed samples included the narrow layout, light gradients, a rotated image, [Before mode](../build/windows-release/after-8.png), [Settings](../build/windows-release/after-4.png), [Dashboard](../build/windows-release/after-5.png) and [File tool](../build/windows-release/after-46.png). Regression captures included General, Favorites, All Tools, File Converter, Security Center and Login & access with empty security data.

### Scroll range in screen pixels

These are maximum offsets for the sampled configuration with recent colors and two example presets. Higher DPI leaves fewer logical pixels for editing.

| Window and DPI | Themes | Background Studio | Interface |
|---|---:|---:|---:|
| 2560 × 1400 at 96 | 0 | 0 | 0 |
| 1920 × 1080 at 96 | 203 | 589 | 0 |
| 2560 × 1440 at 144 | 487 | 1066 | 0 |
| 3840 × 2160 at 192 | 410 | 1182 | 0 |

## Performance

These are short local measurements. Each cell shows the previous and refined mean time in milliseconds for ten warm, offscreen full Settings repaints. The measurements exclude main wallpaper composition and screen presentation.

| Window and DPI | Themes | Background Studio | Interface |
|---|---:|---:|---:|
| 1920 × 1080 at 96 | 5.51 → 9.32 | 5.00 → 6.34 | 8.18 → 10.48 |
| 2560 × 1440 at 144 | 7.39 → 9.22 | 7.00 → 8.31 | 12.34 → 14.83 |
| 3840 × 2160 at 192 | 11.86 → 15.10 | 10.95 → 13.05 | 23.97 → 26.58 |

Full redraws cost more in these samples. Times varied with machine load. The largest absolute time was Interface at 4K. The larger painted areas and richer samples are plausible contributors. The measurements do not isolate individual causes.

- At 1400 × 850, a simulated zoom drag including background and Settings painting averaged 15.16 ms per step across 20 steps.
- At 1520 × 1000, Interface redraws averaged 5.61 ms for Solid, 7.95 ms for Translucent and 10.12 ms for Glass over 20 paints each.
- Two rounds of 12 theme changes including layout averaged 7.12 ms per change in each round, excluding presentation and wallpaper composition. Both rounds ended with 21 GDI objects. Private memory was 49,972 KiB then 49,964 KiB. This short check cannot establish long-term resource behavior.
- In separate 2.1-second samples the clock timer fired twice with seconds, once with minute precision and zero times when disabled. Minute timing depends on the clock boundary.

## Limits and deferred work

The preset cards are schematic. The shared preview renders one selected look at a time to avoid decoding the entire library. Miniatures approximate full-size rendering. A separate expanded editor was deferred because the larger in-place canvas supports direct editing without a second set of focus, rendering and undo state.

The harness verified isolated save and reload. A full production restart with the user's profile, physical cross-monitor transitions, Windows theme changes, screen reader behavior, the complete reset confirmation path, every native picker and menu path, live monitoring and real media workloads remain unverified. GPU use, prolonged idle cost and sustained interactive frame rates were outside this run. A longer interactive profile of 4K Interface painting would help prioritize further optimizations.
