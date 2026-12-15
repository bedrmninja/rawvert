# Rawvert

Turns RAW photos into film-look JPEGs on your phone. iOS first (iPhone 13 and later), Android later. The first supported camera is the Panasonic Lumix GF1 (RW2).

The technical plan is in [the plan doc](https://claude.ai/artifact/6jPJBG4byDQvVzvy884jcd).

## Layout

| Path | What |
| --- | --- |
| `Core/` | Portable C++ processing core with a C API (`Core/include/rawvert_core.h`). Shared with Android later. |
| `App/Rawvert/` | SwiftUI iOS app. |
| `scripts/build-libraw.sh` | Fetches LibRaw at a pinned tag and builds it for iOS or for your computer. |
| `project.yml` | XcodeGen spec; the `.xcodeproj` is generated, not committed. |

## Run it on your iPhone 13

You need a Mac with Xcode 26 or later, and the iPhone on iOS 17 or later.

1. Install the tools once: `brew install xcodegen`
2. Build LibRaw for iOS: `scripts/build-libraw.sh ios` (takes a few minutes; makes `Vendor/LibRaw.xcframework`)
3. Generate the Xcode project: `xcodegen generate`
4. Save your Apple team ID once so `xcodegen generate` stops clearing it: `scripts/set-team.sh YOURTEAMID` (add a bundle ID as a second argument if Xcode says `com.bedrmninja.rawvert` is taken). This writes `Config/Signing.local.xcconfig`, which git ignores. To find the team ID, pick your Apple ID as the Team under **Signing & Capabilities** once, then read **Build Settings > Development Team**. A free Apple account works; builds expire after 7 days.
5. Re-run `xcodegen generate` and open `Rawvert.xcodeproj`.
6. Connect the iPhone by cable, turn on **Settings > Privacy & Security > Developer Mode** on the phone, pick it as the run destination, and press Run.
7. The first time, trust the developer profile on the phone: **Settings > General > VPN & Device Management**.

Getting GF1 files onto the phone: a Lightning SD card reader imports them into Photos, or AirDrop them from a Mac into Files.

## Desktop core tests

```sh
scripts/build-libraw.sh host
cmake -S Core -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
ctest --test-dir build --output-on-failure

# Render a RAW file to a PPM preview (auto exposure, 1600 px long edge):
build/rv_cli photo.RW2 out.ppm auto 1600
```

## Milestone 1 status

- Open an RW2 from Photos or Files; LibRaw decodes and demosaics it (AHD).
- Auto exposure that finds faces (Apple Vision) and exposes for bright, airy skin, falling back to a centre-weighted, highlight-protected rule with manual Exposure, Contrast, Highlights and Shadows.
- Denoise, on by default (60%): a noise-adaptive wavelet denoiser that measures each photo's noise per brightness level and detail scale, smooths colour noise hard and keeps some fine luma texture. This is the classical stage before the ML denoiser. The preview is decoded at half size, so it shows less noise than the full-size export.
- Pinch or double-tap to zoom (double-tap goes to 100%), drag to pan. When zoomed in, the visible area is re-rendered from the full-resolution image, so you see the real export detail and noise.
- Export JPEG with a quality setting (60 to 100), full or half size, to Photos or the share sheet.
- Film look engine: point tone curve, whites/blacks, saturation, 8-band HSL, split toning, clarity and grain.
- Default preset **Warm Neg 700**: a warm, soft colour-negative look. Its curve, HSL, split toning and grain came from a free Lightroom preset (slider values only); its tone and colour balance were fitted with `tools/fit_look` so Jay's P1090340 matches his Lightroom Classic export. Re-fit it to real film scans before any public release, and keep film brand names out of preset names.

The ML denoiser, more presets and learned auto exposure are later milestones.

## Licences

LibRaw is used under the CDDL 1.0 / LGPL 2.1 dual licence (it is not committed here; the build script fetches it).
