# The DWM renderer (design)

This is the plan for edge refraction: the part of Liquid Glass that bends
what is behind the glass near its edges, like a lens. Only the lens recipe is
built so far. This page records what was found, what the renderer will do, and how it will
stay safe, so the work can be reviewed before any code runs inside the
Windows compositor.

## What refraction needs

Today's glass ([EXPLORER.md](EXPLORER.md#the-glass)) blurs, tints and lights
what is behind it. Refraction needs more: each pixel near the edge must show
the backdrop from a *shifted* position. The shift follows the edge's shape:

- **Lens.** For a pixel at distance *d* inside a rounded rectangle, the
  backdrop is sampled at `p + n · s · f(d)`, where *n* is the surface normal
  (the gradient of the rounded rectangle's signed distance field), *s* the
  strength, and *f* a falloff that is 1 at the edge and 0 a few pixels in.
  The middle of the glass is not shifted at all.
- **Dispersion.** Red, green and blue use slightly different strengths, which
  gives the faint coloured fringe of real glass at the edge.
- **Specular.** The rim light follows the normal, not a fixed gradient.

That is a few texture reads per pixel on the GPU, and only in a band a few
pixels wide along each edge.

The recipe is plain code in `src/core/refraction.*`, with unit tests. The
shift is `strength · t²`, where *t* runs from 1 at the edge to 0 at the inner
end of the band, so the squeeze is strongest at the rim and the backdrop never
folds over. The band is 1.6 times as wide as the shift (at least 4 DIPs), red
bends 8 % less and blue 8 % more, and the rim light fades in as `t³`,
strongest where the edge faces up. The `Refraction` setting gives the shift in
DIPs (14 by default). The shader will port this arithmetic as it is.

To judge or tune the lens without DWM, `lumen_refraction_preview` (built with
the tests) draws it over a picture:

```
lumen_refraction_preview screenshot.png out.png --scale 1.5 --refraction 14 --blur 8
```

Options: `--refraction`, `--blur` and `--radius` in DIPs, `--tint` and
`--highlight` from 0 to 1, `--rect left,top,right,bottom` in pixels (default:
the middle of the picture) and `--scale` for the display scale.

## Why it must be in DWM

Every route outside the compositor was tried or checked on Windows 11
(build 26100) and fails:

| Route | Result |
| --- | --- |
| Composition effect on a backdrop brush, through a transform | Refused: backdrop brushes cannot be transformed |
| A captured copy of the backdrop (`CompositionVisualSurface`) | Draws nothing |
| Custom shaders in composition effects | Not possible: only a fixed list of built-in effects (blur, colour matrix, blend, transforms and a few more) is accepted |
| The 3D *Scenes* API (`SceneMesh`) | Its textures are surfaces, and the backdrop is not one |
| Screen capture (`Windows.Graphics.Capture`) and our own shader | A second copy of the screen, updated continuously: GPU time and a frame of delay even when nothing on the glass changes |

Inside `dwm.exe` the backdrop is a GPU texture that DWM already made, with
blur, for the backdrop brush. Reading it with a different offset costs almost
nothing.

## What is in DWM

DWM is two parts: `udwm.dll`, which manages windows and their visual trees,
and `dwmcore.dll`, the composition engine that renders them. Microsoft
publishes their symbols (function names, not source) on its public symbol
server. On the development PC, udwm 10.0.26100.9949 has 10,791 symbols and
dwmcore 10.0.26100.9278 has 18,995. Relevant finds:

- **Backdrop rendering** (dwmcore). `CBackdropVisualImage` produces the
  backdrop that backdrop brushes sample, and `CBlurredBackdropCache` keeps its
  blurred copy. This is where the renderer reads the backdrop.
- **Effects** (dwmcore). There is one class per built-in effect
  (`CGaussianBlurEffect`, `CColorMatrixEffect`, `CSaturationEffect`, …),
  matching the effects composition accepts. There is no displacement effect,
  so refraction is a pass of our own.
- **Mesh drawing** (dwmcore). `CMeshGeometry2D`, `DrawMesh2D` and a
  `Mesh2DEffect` can draw a texture through a mesh. That is a second way to
  refract (texture coordinates bent near the edges) and needs no shader.
- **Window backdrops** (udwm). `CSystemBackdropVisual` with its Mica, Mica
  Alt and Acrylic variants, `CAccent` and `CAccentAcrylicBlurBehind` for the
  older accent policies, and `CTopLevelWindow::CalculateBackgroundType`. These
  matter later, for app windows.

## Design

### Parts

```
lumen-glass.exe (as you)
 └─ turns refraction on: asks once for administrator rights
    └─ lumen-dwm-host.exe (elevated, started by a scheduled task)
        ├─ downloads symbols for this udwm.dll and dwmcore.dll (with consent)
        ├─ finds the addresses it needs, offline, outside DWM
        ├─ loads lumen-dwm.dll into dwm.exe and hands it the addresses
        └─ watches dwm.exe: crash guard, reload after a restart
```

- **Elevation.** Loading code into `dwm.exe` needs administrator rights. When
  you turn refraction on, Windows asks once (UAC). Lumen Glass then registers
  a scheduled task that runs `lumen-dwm-host.exe` with highest privileges at
  sign-in, so you are not asked every time. Turning refraction off removes
  the task. The controller itself stays unelevated.
- **Symbols.** Function addresses change with every Windows update. The host
  downloads the matching symbol files from `msdl.microsoft.com` (a few MB, only
  file identifiers are sent), resolves the functions it needs, and caches the
  result per file version. All of this happens outside DWM.
- **Fail closed.** The module checks that the DLLs loaded in DWM are exactly
  the files the addresses came from (their PDB identity), and that each
  target starts with the bytes expected. If anything differs, it hooks
  nothing and reports why.

### Finding our glass inside DWM

DWM renders thousands of brushes. The renderer must refract only Lumen
Glass's own glass, and it must know each glass's shape. The plan: the
Explorer module already builds the glass's backdrop brush, so it marks it.
The brush's colour matrix gets a tag in a cell that has no visible effect,
holding a small number. DWM sees the effect's parameters when it renders, so
when the renderer meets a backdrop brush whose colour matrix carries the
tag:

1. it reads the brush's bounds and the visual's rounded clip (the shape);
2. after DWM made the blurred backdrop, it runs the refraction pass on the
   edge band;
3. everything else renders exactly as before.

Nothing crosses processes at runtime, and turning the Explorer glass off
removes the tag with it. Whether the colour matrix values are reachable at
the hook point is the first thing stage 2 must confirm; the mesh route above
is the fallback.

### Idle cost

The pass runs only when DWM renders a frame that includes our glass, which it
does only when something behind or on the glass changed. When the screen is
still, DWM renders nothing and the renderer costs nothing. Its shader and
constant buffer are made once per graphics device.

## Safety

A bug in `dwm.exe` blanks the screen until Windows restarts DWM (a second or
two). Repeated crashes are worse. So:

- **Crash guard.** The host holds a handle to `dwm.exe` and reads how it
  ended. Two DWM crashes within 15 minutes while the renderer is loaded turn
  refraction off and say so, like the Explorer crash guard. After a DWM
  restart the module is loaded again only if the guard allows it.
- **Known builds only.** The renderer runs on Windows builds whose symbols
  resolve fully and whose targets match. Insider builds may change any of
  this, so it may not run on them.
- **Unhook on request.** Every hook can be removed while DWM runs, putting the
  original code back. The module itself stays loaded (unloading code that
  DWM threads may still be returning to is unsafe); when inert it does nothing.
- **No allocation per frame.** GPU resources are made once and reused, so
  memory stays flat over hours. The soak test will run DWM for hours with the
  renderer on, checking DWM's memory and handles.
- **Antivirus.** Loading code into a system process is what malware does too,
  so security software may warn. The README will explain this. Signed
  releases (see [RELEASING.md](RELEASING.md)) help.

## Stages

1. **Host and an empty module.** Elevation and the scheduled task, symbol
   download and resolution, loading a module that hooks nothing, and the
   crash guard. Test: DWM's memory and stability with the module loaded,
   restarts (Win+Ctrl+Shift+B), sleep and resume.
2. **Find the glass.** Hook the backdrop rendering, detect the tag, and log
   the shapes found, without changing any pixel.
3. **Refraction.** The pass: lens, dispersion and specular, with a
   `Refraction` setting for strength. Pixel tests on the taskbar, Start and
   flyouts, and the stress test.
4. **App windows.** Glass title bars and frames through the window backdrops
   in udwm.

Each stage is its own pull request with its own live tests.

## Open questions

- Whether the effect's parameters are reachable where the backdrop is
  rendered (stage 2), or the tag must travel another way.
- How DWM's own blur cache interacts with a pass that reads outside the
  glass's bounds; the lens samples a few pixels beyond the edge.
- HDR and colour-managed displays: the pass must work in DWM's working colour
  space.
