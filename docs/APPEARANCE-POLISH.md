# Appearance Studio final polish

## What changed on screen

The centered workspace, sidebar, fixed tabs and editing toolbar retain their positions. The canvas still measures 811 pixels wide at 2560 × 1400 with 96 DPI in the test setup. All three tabs fit at that size. The comparisons use the same High Contrast look. Recent colors and sample presets vary between test runs.

| Page | Previous | Current |
|---|---|---|
| Themes | [Before](../build/windows-release/after-0.png) | [After](../build/windows-release/polish-0.png) |
| Background Studio | [Before](../build/windows-release/after-1.png) | [After](../build/windows-release/polish-1.png) |
| Interface | [Before](../build/windows-release/after-2.png) | [After](../build/windows-release/polish-2.png) |

These are local build artifacts from the Windows rendering code. Cleaning the build directory may remove them. They stay out of source control because the fixture includes personal artwork.

## Why the finishes looked blue

The old six finishes set theme tint to between 18% and 62%. With theme blending on, the compositor applies the palette accent after the image and shade. High Contrast uses #00AAFF for that overlay. A custom control accent such as #FF0606 changes buttons and selection while leaving the wallpaper tint independent. The old Subtle finish also combined 30% image opacity with 42% theme shade. This left about 17% of the original image signal even before the blue tint and vignette.

**Both the actual finishes and the thumbnails showed this treatment.** The shared compositor starts with the unadjusted source, applies image adjustments once, applies shade using the palette background and then conditionally applies tint. I found no evidence of repeated tinting or a previous finish being composited twice. The old gallery accurately reflected a set of overly similar recipes.

A white test image confirmed the distinction. With zero tint the center stayed RGB (255, 255, 255). With tint at 50% and blending disabled it also stayed white. With blending enabled it became (200, 237, 255). Combining this tint with 42% shade produced (116, 153, 171).

## Finish choices

All eight now start with zero tint. Users can still add palette tint independently. The following are design choices for new selections. Shade is the requested amount before readability protection.

| Finish | Image opacity | Shade | Blur level | Other treatment |
|---|---:|---:|---:|---|
| Original | 100% | 0% | 0 | No adjustments. Selecting it turns off the readability floor. |
| Subtle | 100% | 14% | 0 | Original colors |
| Blurred | 100% | 20% | 40 | Saturation +8 |
| Dark Glass | 56% | 36% | 8 | Low vignette |
| Cinematic | 100% | 22% | 0 | Contrast +18, brightness +3 and high vignette |
| Vibrant | 100% | 6% | 0 | Saturation +30, contrast +6 and brightness +4 |
| Monochrome | 100% | 12% | 0 | Saturation −100 and contrast +10 |
| Minimal | 24% | 40% | 24 | Saturation −48 |

The gallery states when Original will turn off readability protection. **Undo** restores the prior look, including protection. The other finishes respect the current protection switch, which sets minimum shade to 20% in Light and 32% elsewhere. This can narrow differences on already dark images. **Before** in the editor is a temporary comparison and never commits the Original finish.

The eight tiles share one unadjusted, framed image per generation pass. Their supersampled render uses the same applied recipe and window-relative blur. The cache responds to source, framing, viewport, background color and readability changes. Accent-only edits do not retint the wallpaper. The gallery spans both columns when it clears the pinned canvas and wraps into smaller rows elsewhere. It remains collapsible.

[Compare thumbnails with applied results](../build/windows-release/finish-check.png). Each pair shows the gallery above a reduced 1920 × 1080 render, with finishes in the table order. The seven inputs include the previous anime artwork, a bright landscape, a second landscape darkened for the test, colorful artwork and synthetic grayscale, low-contrast and high-contrast patterns. The mean absolute difference over the sampled interior pixels of 56 pairs was **1.14 per channel out of 255**. The worst pair averaged 6.78. Resampling and small-scale detail account for visible differences. This comparison does not establish exact pixel equivalence at every size.

## Editing and preview

- **Themes.** A color chip, inline HEX editor and picker share one field. The chip follows valid input. Invalid input keeps the last committed value. The theme accent and High Contrast defaults are separate actions with distinct scope. Only exact swatch matches get a contrast-aware check.
- **Saved looks.** Compact cards show theme, accent, source, material, Apply, Preview and a secondary menu. The empty state keeps Save current and Import preset available. Miniatures reuse cached backdrops. A picture that is not loaded can initially have a schematic card. Opening its preview loads that picture on demand, which avoids decoding an entire library.
- **Expanded preview.** [Tools](../build/windows-release/polish-47.png), [hovered card](../build/windows-release/polish-48.png), [Settings](../build/windows-release/polish-49.png), [Dashboard](../build/windows-release/polish-50.png) and [File tool](../build/windows-release/polish-51.png) use the existing workspace. Escape and Close preview restore the editor. Scenes use the actual wallpaper, clock, spacing, material painters and palette. Hover targets are illustrative. They have no tool actions. The search outline demonstrates focus, Clear demonstrates a disabled action and the dashboard uses fixed example statuses.
- **Interface.** Solid, Translucent and Glass use the same background crop, content, border and toggle. Glass uses the existing sheen. Rendering style has its own card and contextual descriptions. Minimal, Balanced and Enhanced keep their previous settings and each produces one undoable edit. Custom appears when the values differ. Motion controls retain the existing reduced-motion behavior.
- **Hierarchy.** The selected tab uses tint and an underline. Mouse tab selection no longer forces the keyboard focus ring. Panel headings use the navigation font, regular setting labels use the body font and values have greater weight. Dense editor panels have a local opacity floor without changing wallpaper or material preferences. Interface rows have eight more logical pixels. Appearance sliders have a six-pixel track, enlarged hit area and hover handle. Other sliders retain their prior defaults. Toggle position and accessible checked state communicate the value without repeated On/Off text.
- **Persistence.** The toolbar starts with Auto-save on. Editing and processing reflect pending gestures and asset work. Successful writes set Saved and failures set Save failed. There is no simulated delay. A failed appearance write restores the prior settings. Temporary previews do not create history entries.

## Preservation and verification

The live Windows profile, saved preset library and managed pictures were left untouched. The current Windows settings file showed the default dark theme and no selected image when checked. The earlier custom High Contrast configuration was therefore validated using its retained isolated fixture. Its appearance fields and picture reference survived save and reload. Its 1920 × 1080 wallpaper hash remained 7986573458722717628. Old finish IDs keep their numbers. Loading a saved configuration retains the stored adjustment values, including tint. An older recipe can be labeled Custom until a new finish is deliberately chosen.

- The MSVC x64 Release executable built successfully with no warnings in the final build log. All 11 CTest entries passed in 8.31 seconds. The Settings tests now check eight distinct finishes, old ID compatibility, neutral tint, framing and serialized values.
- A separate optimized test harness ran the real Windows layout, input handlers and painters with startup and hooks omitted. It used isolated app data. It checked HEX validation, accent restoration, preview isolation, all eight finish applications, slider commit behavior, undo and redo, quick styles, preset application, import validation, gradient stops, automatic columns, clock, reduced motion and scroll restoration.
- The harness captured 62 views. Samples covered 920 × 560 through 3840 × 2160, simulated 96/144/192 DPI, four app scales, six themes, seven accent colors, all materials and four scenes. Layout checks reported no empty, overlapping or out-of-bounds control rectangles in the sampled cases. The 1920 × 1080 configuration had maximum scroll offsets of 203, 385 and 0 pixels for Themes, Background Studio and Interface. At 2560 × 1440 and 144 DPI, Interface needed 24 pixels of scrolling.

## Measured cost

Warm, full offscreen Settings paints averaged over ten draws. These measurements exclude display presentation and main wallpaper composition.

| Window and DPI | Themes | Background Studio | Interface |
|---|---:|---:|---:|
| 1920 × 1080 at 96 | 8.77 ms | 7.21 ms | 7.48 ms |
| 2560 × 1440 at 144 | 8.61 ms | 7.90 ms | 9.21 ms |
| 3840 × 2160 at 192 | 12.92 ms | 12.41 ms | 12.60 ms |

- First paints with the gallery visible took 23.8–36.2 ms across seven inputs. Cached redraws averaged 7.7–9.9 ms depending on input. The earlier pass before sharing the crop took 40.6–48.5 ms on a partly different sample set.
- At 1080p the Tools scene averaged 5.52 ms, 5.67 ms expanded and 5.50 ms after closing in a separate 20-draw test. The process had 41 GDI objects at each checkpoint.
- Applying a finish and waiting for full 2560 × 1400 wallpaper completion averaged 166 ms over the eight choices. Slider updates including background and settings painting averaged 14.20 ms across 20 steps at 1400 × 850.
- Two batches of 12 palette changes with layout averaged 6.73 and 6.81 ms per change. Both ended at 35 GDI objects and 50,956 KiB private memory. In short clock-only samples of about 2.1 seconds each, the seconds mode received two ticks, minute mode and disabled mode received none. Process CPU rounded to zero in these samples.

## Remaining checks

The timing runs were short and vary with machine load. They do not measure sustained frame rate, full application idle cost, minimized GPU use or long-term resource stability. Real mixed-DPI monitor transitions, screen-reader announcements, native picker interactions, failed disk writes and a production restart with the user's live profile remain unverified. The expanded scene stays inside Settings so it can reuse the wallpaper, drawing resources and current edit state. Full interactive tools, a separate preview window and library-wide image decoding were deliberately excluded to keep preview work bounded.
