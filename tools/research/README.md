# tools/research

Not part of the library or its build. What the memory research measured with:

- `memory-probe.ps1`: starts each example of two builds hidden on Windows and prints its private working set (Task
  Manager's "Memory"), working set, commit and peak.
- `.github/workflows/memory-probe.yml` runs it on a Windows runner for this commit and for the one before bgfx's limits
  changed. Its Direct3D 11 is the software adapter (WARP): its "GPU" buffers are the process's own memory.

The workflow has not run yet. Two more, built by hand on Linux:

- `bgfx-heap.cpp`: bgfx alone with a counting allocator: bytes committed and bytes touched, per allocation site and limit.
  Links bgfx, bx, bimg and X11; needs an X server and a Vulkan driver.
- `draw-call-census.cpp`: the examples' real frames headless: draw calls now, and with a prototype planner that reorders
  draws whose quads do not overlap; compares SoftRaster's pixels in both orders. Compiled as `fg.examples` is, in place
  of `test/unit/examples.cpp`.
