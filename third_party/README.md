# Vendored third-party code

Each library lives in its own folder with its licence beside it, copied unmodified from upstream (sha256 below, taken
2026-12-16 by `git clone --depth 1`). Each is compiled in exactly one FunkGui translation unit under `src/media/` and
nowhere else; see those files' headers for how every symbol is given internal linkage.

| Folder | Upstream | Commit | Licence | Files (sha256) |
| --- | --- | --- | --- | --- |
| `stb/` | https://github.com/nothings/stb | `21866938dc8288aec83f31bb02e655a0d3847cd7` | MIT or public domain (`stb/LICENSE`) | `stb_image.h` v2.34 `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020` |
| `nanosvg/` | https://github.com/memononen/nanosvg | `239e102ec2c691f2902e20ace2ed36ee4a35cfe6` | zlib (`nanosvg/LICENSE.txt`) | `nanosvg.h` `e34fd5d084be106cea972d19ce5d27fd96d17ba89f8d06bdceee058420c8b2b0`, `nanosvgrast.h` `79a9c5f4db19debf9f3a648a1589e96d92854f245a5cb4f3d823f263785234d8` |

- **stb_image** (`src/media/StbImage.cpp`): `STB_IMAGE_STATIC` (internal linkage), `STBI_NO_STDIO`, `STBI_NO_HDR`,
  `STBI_NO_LINEAR`, `STBI_ONLY_PNG/JPEG/GIF/BMP/PNM`, `STBI_MAX_DIMENSIONS 16384`, `STBI_FAILURE_USERMSG`. The GIF
  frames are read one at a time through stb_image's internal `stbi__gif_load_next` (the loop of its
  `stbi__load_gif_main`), so a new stb_image may need that loop checked when it is updated.
- **nanosvg** (`src/media/NanoSvg.cpp`): `NANOSVG_CPLUSPLUS` / `NANOSVGRAST_CPLUSPLUS` (no `extern "C"`), included inside
  an unnamed namespace (internal linkage for its functions, types and its non-static colour table), its C headers
  included first at global scope. Known upstream behaviour FunkGui works around or documents (media/Svg.h): no default
  `preserveAspectRatio` (FunkGui writes `xMidYMid meet` into the root), a bare number in an objectBoundingBox
  gradient read as user units, and a float-to-int conversion in the rasteriser's edge setup that overflows for an edge
  that is almost horizontal (undefined behaviour in C++, harmless on x86, ARM and wasm32, where it gives a clamped or
  sentinel value that the scanline code then clips; seen only with fuzzed input in fg.media.robust).

To update one: clone upstream at the new commit, copy the same files over, update this table (commit, sha256), and
run `fg.media.*` on the `nojuce` and `web` presets.
