# Wayland software rendering benchmark

Benchmark date 2026-11-27. The test used the ARM64 Lima preview, Pixman,
and a fixed 1464×918 physical output. Both workloads used a 562×380
logical-pixel window. The table reports the mean of two run-level 95th
percentiles for active compositor commits. CPU is the percentage of one
guest core used by the native edit client and compositor combined.

| Scale | Native edit commit, ms | Native edit CPU | Workspace drag commit, ms |
| --- | ---: | ---: | ---: |
| 100% | 2.00 → 0.38 | 13.38% → 7.85% | 1.76 → 1.27 |
| 125% | 4.20 → 0.65 | 27.39% → 9.63% | 2.62 → 2.27 |
| 150% | 4.65 → 0.59 | 30.07% → 8.16% | 2.90 → 4.03 |
| 175% | 4.77 → 0.81 | 31.34% → 11.28% | 3.42 → 3.33 |
| 200% | 5.31 → 0.81 | 32.44% → 11.90% | 3.79 → 3.99 |

At 200%, native edit CPU was 28.20% → 5.05%
for the compositor and 4.24% → 6.84% for the client.
The repaint's p95 presentation interval was 20.26ms → 21.00ms.
Workspace drags sustained about 60 guest presentations per second.
At 200%, drag commit CPU was 19.16% → 19.91%.
The two 150% drag runs after the change measured 2.95ms and 5.12ms. A
focused repeat at 150% measured 3.20ms and 2.82ms on the baseline, then
1.45ms and 2.55ms on the candidate, with about 60 presentations per second
in each run.

## Optimization

The baseline copied the entire retained Cairo image into shared memory and
damaged the entire Wayland surface for every native repaint. Pixman in the
compositor accounted for 85.1% of the sampled CPU during the 200% edit.

The [backend](../Libraries/gnustep/back/Source/cairo/WaylandCairoShmSurface.m)
rounds the AppKit dirty rectangle outward in buffer pixels. It accumulates
surface damage from the last commit and copy damage independently for each
shared buffer from the last time that buffer was synchronized. A reused buffer
receives all the edits it missed. Wayland receives just the current surface
damage. New buffers get a full copy, and sending a full frame covers new
attachments and unknown damage. The backend reuses Cairo regions and falls back
to a full update when tracking would exceed 32 rectangles.
[Cairo regions](https://www.cairographics.org/manual/cairo-Regions.html) ·
[Wayland buffer damage](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_surface-request-damage_buffer) ·
[wlroots buffer damage history](https://wlroots.pages.freedesktop.org/wlroots/wlr/types/wlr_damage_ring.h.html#wlr_damage_ring_rotate_buffer)

## Reproduction and verification

- Run one workload at a time in the existing preview VM with browsers and
  toolkit demos stopped. Use the same output mode, window size and input
  sequence for both packages. Run each pass at 100%, 125%, 150%, 175% and
  200%, then repeat in reverse order. Drive 180 updates at 60Hz per scale.
- Move the static Workspace File Viewer with the compositor's `move` command.
  From 8 logical pixels right and 2 down inside the work area, add
  `round(22 + 20 sin(i / 9))` to x and `round(6 + 5 cos(i / 9))` to y
  for update `i`. For repaint, leave the window in place and edit one
  68.5×25.25 logical-pixel text cell at a time, cycling through four cells
  using AppKit's `setNeedsDisplayInRect:`.
- Time `wlr_scene_output_commit` and count `wlr_output_send_present` events in
  the guest. Use commit calls over 80µs for the active-commit percentile.
  Sample process CPU from `/proc/PID/stat` around the edit workload.
  The local drivers and baseline samples are in `.build/rendering-qa/`.
  Samples and receipts for the final pass are in its `refinement/` directory.
- Compare compositor captures across repeated edits, recycled buffers, scale
  changes and both logical sizes, 562×380 and 587×403. The 60 captured window
  images matched at all five scales, and the Wayland trace confirmed buffer
  reuse for each size and scale. A focused test also checked region reuse
  and the full-update fallback on the 33rd rectangle.
- Use the [established preview workflow](MacBook-Preview.md) for the packaged
  desktop check. The refined package passed live payload verification and
  hands-on repaint checks at 125%. Chromium's color picker can clip at
  200%. The same behavior reproduced in the baseline package.

## Opaque window compositing

The 200% drag profile on 2026-11-28 put 96% of sampled compositor CPU in
Pixman. NEXTSPACE now advertises an opaque region for server-decorated native
windows when every submitted pixel in the viewport crop and its one-pixel
sampling border is opaque. The compositor can then skip blending and drawing
covered pixels. The check uses the actual ARGB buffer crop at each scale. [Wayland opaque regions](https://wayland.freedesktop.org/docs/html/apa.html#protocol-spec-wl_surface-request-set_opaque_region)

After the initial check, the backend inspects damaged pixels. When an edit
introduces transparency, the same commit withdraws the region. A later edit
that covers the known transparent pixel can restore the hint. Resize and
viewport changes recheck the crop.

The transparency fixture compared 30 compositor captures at the same five
scales and two window sizes. Every capture matched the baseline. The protocol
trace showed the hint being set, withdrawn, and restored after a partial
edit at all ten scale and size combinations.

The same-session drag test alternated enabling and suppressing the opaque
region on the same build. It used the original 562×380 workspace window,
1464×918 output, and two 180-move passes per condition at each scale.
The table averages the two runs for each condition.

| Scale | Drag commit p95, ms | Commit CPU, % of one guest core |
| --- | ---: | ---: |
| 100% | 1.23 → 0.79 | 6.39 → 3.50 |
| 125% | 2.93 → 1.34 | 14.17 → 4.62 |
| 150% | 2.83 → 1.55 | 14.46 → 5.04 |
| 175% | 3.03 → 1.61 | 16.07 → 7.25 |
| 200% | 3.57 → 1.84 | 18.81 → 8.39 |

The five Workspace window captures matched exactly. Guest presentation
rate stayed near 60 per second. All 60 repeated opaque repaint captures
also matched the baseline. The final package passed live payload and
hands-on preview checks at 125%. Local samples and receipts are in
`.build/rendering-qa/opacity/`.

## Cached window shadows

After opaque-region culling, stretched shadow strips were the largest
measured drawing cost at every scale. The earlier wlroots patch resampled
each eligible strip once into an 8-bit alpha mask and reused it for the same
transform and physical size. Fractional rounding can produce
several sizes as a window moves. Each immutable shadow buffer owns up to
512KiB of masks and releases them when the buffer is destroyed.

The paired runs used the same 562×380 Workspace window, 180 moves per run,
and 1464×918 output with the opaque-region optimization enabled throughout.
The test toggled shadow caching within one session. All 30 paired images
matched exactly across all five scales, two heights, and three positions,
including the area outside the window frame.

The timing repeat ran both conditions back to back at each scale and averaged
two runs per condition. The repeat kept every sample. The earlier sweep had
guest input scheduling spikes and is preserved with the repeat in
`.build/rendering-qa/pixman/`.

| Scale | Drag commit p95, ms | Commit CPU, % of one guest core |
| --- | ---: | ---: |
| 100% | 1.01 → 0.70 | 3.59 → 2.86 |
| 125% | 1.10 → 0.86 | 5.13 → 4.09 |
| 150% | 1.29 → 1.12 | 6.08 → 5.20 |
| 175% | 1.62 → 1.37 | 7.95 → 6.23 |
| 200% | 1.71 → 1.50 | 8.07 → 7.25 |

Presentation stayed at about 60 frames per second. Small text-cell repaints
completed at all five scales with no failed commits. They touched few shadow
pixels and showed no consistent timing gain. All seven compositor tests passed.
The ordinary preview at 125% passed hands-on checks, and the live compositor
mapped the wlroots library from the verified package.

## Compiler optimization trial

With shadow caching enabled, the 200% drag profile attributed 87% of 205 CPU
samples to the guest's stock Pixman library. The trial rebuilt the compositor
and pinned wlroots with Meson's `debugoptimized` setting (`-O2`), retaining
debug symbols and assertions. Across two 180-move runs per scale, p95 commit
time changed by at most 0.03ms after rounding. CPU use fell at 175% and 200%
and rose at 100% and 125%. The trial was dropped. Local logs are in
`.build/rendering-qa/optimized-build/`. [Meson build options](https://mesonbuild.com/Builtin-options.html#details-for-buildtype)

## NEXTSPACE shadow generation with stock libraries

NEXTSPACE now computes the Gaussian coverage once per axis sample and
reuses each immutable shadow image across windows at the same density.
Stable frames skip updates to their shadow nodes. The shadow raster is
byte-identical at the five preview densities and at the 50% and 800% bounds.

The ARM64 guest measured fresh shadow creation, including allocation and
release. Each value is the median of three 240-image CPU-time runs.

| Scale | Shadow creation CPU time, before → after |
| --- | ---: |
| 100% | 150.03 → 18.85µs |
| 125% | 245.88 → 28.50µs |
| 150% | 335.23 → 39.82µs |
| 175% | 463.47 → 53.47µs |
| 200% | 534.48 → 61.43µs |

The [NEXTSPACE render pass](../Applications/Compositor/src/window-shadow.h)
owns the bounded mask cache. It applies the same Pixman sampling to the
shared shadow strips using the destination size calculated by the scene.
Stock drawing handles other textures, rotated outputs and oversized strips.

Stock wlroots discards an IME batch whose serial differs from its latest
`done`. The [NEXTSPACE relay](../Applications/Compositor/src/text-input.h)
reads the batch during Wayland request dispatch and applies it in wire order
if its serial still belongs to the active focus and content context. The
[clipboard adapter](../Applications/Compositor/src/clipboard.h) intercepts
the shared library's selection entry point. A completed authenticated menu
click can issue a single fresh serial to the same focused client. The
original wlroots function validates it and handles selection ordering.
[Wayland server API](https://wayland.freedesktop.org/docs/html/apc.html)

## Stock-library comparison

On 2026-11-28 the candidate mapped Debian's wlroots 0.18.2-3 and Pixman
0.44.0-3. The reference compositor and wlroots binaries matched the existing
review archive. Both used the same 1464×918 physical output and 562×380 window.
Each entry averages two runs, except 100% drag, which averages three runs
with both windows positioned clear of the detached Workspace menu.

| Scale | Drag commit p95, ms | Drag commit CPU, % of one guest core | Repaint commit p95, ms |
| --- | ---: | ---: | ---: |
| 100% | 0.64 → 0.63 | 2.78 → 3.09 | 0.29 → 0.27 |
| 125% | 0.94 → 1.00 | 4.25 → 4.43 | 0.43 → 0.33 |
| 150% | 1.17 → 1.25 | 5.58 → 5.63 | 0.41 → 0.33 |
| 175% | 1.31 → 1.40 | 5.97 → 6.00 | 0.44 → 0.36 |
| 200% | 1.55 → 1.54 | 7.30 → 7.47 | 0.39 → 0.35 |

Drag p95 rose by 0.07–0.09ms at 125–175%. Repaint commits were faster at all
five densities and their p95 presentation intervals rose by 1.4–3.5ms.
Both workloads sustained about 60 presentations per second with zero failed
commits. One 100% candidate run had a 31.08ms drag presentation p95 while
the other two were below 19ms.

All 16 Workspace captures at 125–200% matched pixel for pixel across two
heights and positions. The four repeated 100% captures differed only in
Workspace's live disk-space counter. All seven compositor tests and the IME
fixture passed, including ordering of a delayed edit between two forwarded
keys. The normal Mac preview at 100% passed detached Copy, Cut and Paste in
both browsers, along with selection, scrolling, resize, zoom and dropdown
checks. The ordinary-browser gate passed all five densities and verified
that each session shut down cleanly. Logs and captures are in
`.build/rendering-qa/stock-libraries/`.

## wlroots 0.20.2 and Pixman 0.46.4

The review compositor builds against unmodified upstream sources. It carries
Wayland 1.26.0, libdrm 2.4.129 and libxkbcommon 1.13.1 privately, with
wayland-protocols 1.47 used at build time.

Shadow generation now scales each horizontal coverage sample once. Doubling
alpha before truncation preserves the half step used for integer rounding.
The old and new rasters matched byte for byte at each of the 901 accepted
scale values. These ARM64 CPU times include creating and releasing a raster.
They are medians of three interleaved 1,800-image runs per version at `-O2`.

| Scale | Fresh shadow CPU time, before → after |
| --- | ---: |
| 100% | 7.37 → 4.80µs |
| 125% | 10.22 → 5.59µs |
| 150% | 14.26 → 7.72µs |
| 175% | 18.84 → 9.98µs |
| 200% | 24.10 → 12.93µs |

The compositor now defaults to Meson's `debugoptimized` build, which keeps
symbols and assertions. This gain applies when creating a fresh shadow.

A separate trial clipped transparent borders from cached shadow masks.
Its captures matched apart from Workspace's live disk-space counter.
Drag and native repaint timings showed no consistent gain across the five
densities, so the trial was dropped. Raw data and scheduling outliers are
in `.build/rendering-qa/latest-libraries/benchmark.log`.

### Packaged performance and verification

The final comparison ran two 180-update passes per workload and per build
against the preceding review package. Both used the same 1464×918 physical
output and 562×380 logical window. At 100%, the Workspace window was clear
of its detached menu in both builds. The table averages the per-run p95s.

| Scale | Drag commit p95, ms | Drag presentation p95, ms | Repaint commit p95, ms | Repaint presentation p95, ms |
| --- | ---: | ---: | ---: | ---: |
| 100% | 0.66 → 0.64 | 18.55 → 19.42 | 0.32 → 0.30 | 22.37 → 22.22 |
| 125% | 0.91 → 1.17 | 18.56 → 18.30 | 0.35 → 0.38 | 22.43 → 21.91 |
| 150% | 1.27 → 1.29 | 18.14 → 19.08 | 0.38 → 0.36 | 21.58 → 22.12 |
| 175% | 1.37 → 1.69 | 18.77 → 19.07 | 0.40 → 0.43 | 21.94 → 22.57 |
| 200% | 1.55 → 1.59 | 18.94 → 18.56 | 0.37 → 0.36 | 22.12 → 20.86 |

Drag commits took about 0.25ms longer at 125% and 0.32ms longer at 175%.
Their CPU use rose from 3.94% to 5.21% and 6.09% to 7.62% of one guest
core at those scales. Both workloads sustained about 60 presentations per
second at every density, with zero failed commits. The final sample includes
all runs. Drag input scheduling p95 stayed below 1.9ms.

Sixteen Workspace captures matched exactly. The four 100% captures differed
in the live disk-space counter. Native repaint content matched in all ten
captures. Two 175% captures differed in the title frame by at most four
levels on an 8-bit RGB channel.

The final runtime passed all seven compositor tests, delayed IME and
session-lock regressions, and the gamma capability check. The normal Mac
launcher verified detached Copy, Cut and Paste in both browsers, plus
selection, scrolling, resize, zoom and panel dismissal. The ordinary
browser gate passed 35 checks at each of the five densities with clean
shutdowns. The live compositor mapped all six private libraries from the
verified payload. Raw timings, captures and receipts are in
`.build/rendering-qa/latest-libraries/`.
