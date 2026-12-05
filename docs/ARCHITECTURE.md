# Architecture

This document explains how Lumen Dock produces a glass look while staying close
to zero cost when idle. Read it before making changes to rendering or the
message loop.

## The core idea: bake the glass, don't capture the screen

A true glass effect needs to see what is behind the window. On Windows the only
general way to get that is continuous screen capture, which costs GPU time and
power on every frame.

Lumen Dock avoids that by noticing that a dock almost always sits over the
**desktop wallpaper**:

- The dock registers as an *app bar*, so maximized windows stop above it, the
  same way they stop above the taskbar.
- The wallpaper only changes occasionally, and Windows tells every top-level
  window when it does (`WM_SETTINGCHANGE` with `SPI_SETDESKWALLPAPER`).

So the glass can be computed **once**, from the wallpaper, and reused until the
wallpaper, the dock's size or the display configuration changes.

## The glass pipeline

When the glass needs to be rebuilt ("baked"), Lumen Dock:

1. Asks Windows for the current wallpaper and its fit mode (fill, fit, stretch,
   tile, center or span) through `IDesktopWallpaper`.
2. Decodes **only the part of the image behind the dock** with WIC (Windows
   Imaging Component), clipped and scaled to screen pixels. The full wallpaper
   is never held in memory.
3. Runs that small image through a Direct2D effect graph:
   - **Gaussian blur** to frost the background.
   - **Displacement map** to bend the background near the edges, like light
     passing through thick glass. The map is generated on the CPU from the
     signed distance to the dock's rounded outline.
   - **Saturation** boost, which keeps colors lively through the blur.
4. Composes the result inside the dock's rounded outline, adds a light tint,
   a top sheen, and a rim highlight, and draws a soft shadow underneath.
5. Stores the finished glass in one GPU bitmap and frees everything else.

Because the glass is aligned with the real wallpaper pixel for pixel, the dock
reads as transparent even though no capture happens.

**Known trade-off:** a window dragged behind the dock is not visible through
it; the dock keeps showing the wallpaper. This is the price of not capturing
the screen. An opt-in live mode is on the [roadmap](ROADMAP.md).

## Rendering

- Direct3D 11 device, a DXGI flip-model swap chain created *for composition*
  with premultiplied alpha, and DirectComposition to place it on the window.
  This gives per-pixel transparency without layered-window overhead.
- Direct2D draws each frame: the baked glass bitmap, the icons and the hover
  label. A frame is a few textured quads, so it is cheap even during
  animations.
- If no hardware device is available, Direct3D's WARP software rasterizer is
  used.

## The message loop: idle means idle

- When nothing is animating the dock blocks in `GetMessage`. No timers run.
- When an animation starts (hover magnification, a launch bounce), the loop
  switches to waiting on the swap chain's frame-latency object, so frames are
  paced by the display's refresh rate.
- When every animation has settled, the loop goes back to blocking.

## System integration

| Event | Source | Reaction |
| --- | --- | --- |
| Wallpaper changed | `WM_SETTINGCHANGE` / `SPI_SETDESKWALLPAPER` | Re-bake the glass |
| Light or dark mode changed | `WM_SETTINGCHANGE` / `ImmersiveColorSet` | Re-bake with the new tint |
| Transparency effects turned off | `WM_SETTINGCHANGE` | Draw a solid dock instead of glass |
| Animation effects turned off | `SPI_GETCLIENTAREAANIMATION` | Skip animations |
| Battery saver on | `GUID_POWER_SAVING_STATUS` notification | Skip animations |
| Fullscreen app opened | App bar `ABN_FULLSCREENAPP` | Hide the dock and stop rendering |
| Display or DPI changed | `WM_DISPLAYCHANGE`, `WM_DPICHANGED` | Re-layout and re-bake |
