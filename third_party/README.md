# Vendored third-party code

Each library lives in its own folder with its licence beside it, copied unmodified from upstream (sha256 below, taken
2026-12-16 by `git clone --depth 1`). Each is compiled in exactly one FunkGui translation unit (`src/media/`, and `src/text/` for
stb_truetype) and nowhere else; see those files' headers for how every symbol is given internal linkage.

| Folder | Upstream | Commit | Licence | Files (sha256) |
| --- | --- | --- | --- | --- |
| `stb/` | https://github.com/nothings/stb | `21866938dc8288aec83f31bb02e655a0d3847cd7` | MIT or public domain (`stb/LICENSE`) | `stb_image.h` v2.34 `dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020`, `stb_truetype.h` v1.28 `428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f` |
| `nanosvg/` | https://github.com/memononen/nanosvg | `239e102ec2c691f2902e20ace2ed36ee4a35cfe6` | zlib (`nanosvg/LICENSE.txt`) | `nanosvg.h` `e34fd5d084be106cea972d19ce5d27fd96d17ba89f8d06bdceee058420c8b2b0`, `nanosvgrast.h` `79a9c5f4db19debf9f3a648a1589e96d92854f245a5cb4f3d823f263785234d8` |

- **stb_image** (`src/media/StbImage.cpp`): `STB_IMAGE_STATIC` (internal linkage), `STBI_NO_STDIO`, `STBI_NO_HDR`,
  `STBI_NO_LINEAR`, `STBI_ONLY_PNG/JPEG/GIF/BMP/PNM`, `STBI_MAX_DIMENSIONS 16384`, `STBI_FAILURE_USERMSG`. The GIF
  frames are read one at a time through stb_image's internal `stbi__gif_load_next` (the loop of its
  `stbi__load_gif_main`), so a new stb_image may need that loop checked when it is updated. Its allocations go through
  `STBI_MALLOC` / `STBI_REALLOC` / `STBI_FREE`, defined as a counting allocator with a per-thread limit set for one call
  (`kMaxDecodeBytes` in media/Bitmap.h): a file whose decoding would hold more than that fails to decode.
- **nanosvg** (`src/media/NanoSvg.cpp`): `NANOSVG_CPLUSPLUS` / `NANOSVGRAST_CPLUSPLUS` (no `extern "C"`), included inside
  an unnamed namespace (internal linkage for its functions, types and its non-static colour table), its C headers
  included first at global scope. Known upstream behaviour FunkGui works around or documents (media/Svg.h): no default
  `preserveAspectRatio` (FunkGui writes `xMidYMid meet` into the root), a bare number in an objectBoundingBox
  gradient read as user units, and a float-to-int conversion in the rasteriser's edge setup that overflows for an edge
  that is almost horizontal (undefined behaviour in C++, harmless on x86, ARM and wasm32, where it gives a clamped or
  sentinel value that the scanline code then clips; seen only with fuzzed input in fg.media.robust).

- **stb_truetype** (`src/text/TrueType.cpp`, v0.29.0): `STBTT_STATIC`, included inside a named namespace with every C
  library function it would include a header for defined first (`STBTT_ifloor` … `STBTT_memset`), `STBTT_assert` empty,
  `STBTT_malloc` refusing more than 64 MiB. Used only for glyph outlines (TrueType and CFF) and `stbtt_Rasterize`; the
  table directory, cmap, metrics, kerning, the CFF structure (its INDEXes, FDSelect) and every TrueType glyph are read
  or checked by FunkGui with bounds first, because stb_truetype trusts the file (text/Fonts.h lists what is not
  guarded). The CFF set-up is stb_truetype's own `stbtt_InitFont_internal` sequence run on a buffer of the table's real
  length (stb_truetype gives it 512 MiB); a new stb_truetype may need that copy checked when it is updated.
  Still unmodified after the v0.29.0 security fixes, which bound the work around it instead: `TrueTypeFace::Impl::cffOps`
  is a replica of `stbtt__run_charstring` that only counts its steps (same buffer functions, stack, hint-mask skips,
  subroutine selection, errors) and refuses a glyph over the budget before stb_truetype runs it; `coverage()` makes
  `stbtt_Rasterize`'s two calls itself (`stbtt_FlattenCurves`, then `stbtt__rasterize`), counting the flattened points
  first with `stbtt__tesselate_curve`/`_cubic` in their counting mode and checking the edges' extent between the two.
  A new stb_truetype needs `cffOps` compared with its interpreter again (tools/fonts/measure_budgets.cpp counts both on
  every glyph of the fonts given to it and reports any glyph where they differ) and `stbtt_Rasterize` compared with
  that pair of calls.

To update one: clone upstream at the new commit, copy the same files over, update this table (commit, sha256), and
run `fg.media.*` (stb_truetype: `fg.text.fonts`, `fg.canvas.textrun`) on the `nojuce` and `web` presets.
