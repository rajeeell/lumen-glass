# The DWM renderer

This is the plan for edge refraction: the part of Liquid Glass that bends
what is behind the glass near its edges, like a lens. This page records what
was found, what the renderer will do, and how it stays safe. Built so far:
the lens recipe, and stage 1 (the host that loads a module into DWM, and a
module that checks DWM's build and changes nothing); see
[Stage 1 as built](#stage-1-as-built). The app does not use either yet.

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
removes the tag with it.

The probe (below) showed that this plan must change: the colour matrix
effect's code is never called while DWM draws. DWM turns each effect brush
into one pixel shader when the brush's graph is built, and runs only that
shader afterwards. See [What the probe found](#what-the-probe-found).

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

1. **Host and an empty module** (done). The host, the build check, loading a
   module that hooks nothing, and the crash guard. Tested on DWM's memory and
   handles with the module loaded, and DWM restarts and crashes.
2. **Find the glass** (in progress). Symbol download and resolution, and the
   probe, are built; see [What the probe found](#what-the-probe-found) and
   [How DWM builds the blur](#how-dwm-builds-the-blur). Next: recognise our
   brushes' kernel effects, still without changing any pixel.
3. **Refraction.** The pass: lens, dispersion and specular, with a
   `Refraction` setting for strength. The controller starts the host: the
   UAC prompt and the scheduled task. Pixel tests on the taskbar, Start and
   flyouts, the stress test, and sleep and resume.
4. **App windows.** Glass title bars and frames through the window backdrops
   in udwm.

Each stage is its own pull request with its own live tests.

## Stage 1 as built

| File | What |
| --- | --- |
| `src/dwm/module.cpp` | `lumen-dwm.dll`. `DllMain` does nothing. Its one export, `LumenDwmStart`, takes the handshake and checks that the `udwm.dll` and `dwmcore.dll` loaded in DWM are the builds the host read. It hooks nothing yet. |
| `src/dwm/handshake.h` | The handshake, shared by both sides, and the start results. |
| `src/dwm/injector.*` | Finding DWM, loading the module into it and starting it, and securing the data folder. |
| `src/dwm/host.cpp` | `lumen-dwm-host.exe`, which runs elevated. |
| `src/core/pe_identity.*` | Reads a DLL's build identity (its PDB's GUID and age) from the file on disk or from the copy loaded in memory. |

The host:

```
lumen-dwm-host           load the module and keep it loaded
lumen-dwm-host --once    load it, then exit
lumen-dwm-host --stop    ask a running host to stop (needs no elevation)
```

1. Makes `%ProgramData%\LumenGlass`, or takes it over: owner Administrators;
   SYSTEM and Administrators may change it; everyone may read it; nothing
   inherited. ProgramData itself lets any user add files, and code loaded
   into DWM must not be replaceable by them.
2. Copies `lumen-dwm.dll` from its own folder into it as
   `lumen-dwm-<hash>.dll`. The name follows the content, so a new build
   never clashes with a copy DWM still has loaded. The copy is made fresh,
   never reusing a file already there, and older copies are removed once
   nothing has them loaded.
3. Reads the build identities of `udwm.dll` and `dwmcore.dll` in System32.
4. Waits for this session's `dwm.exe` with both DLLs loaded, loads the module
   (`LoadLibraryW` on a thread of DWM's) unless it is there already, and runs
   `LumenDwmStart` with the handshake. If the DLLs in memory differ from those
   on disk (Windows updated them and has not restarted yet), the module stays
   inert and the host exits with code 4.
5. Waits for DWM to end, then records the exit in the crash guard
   (`dwm-safety.ini`, section `[DWM]`, the same rules as Explorer's: two
   crashes within 15 minutes turn it off until Windows or Lumen Glass is
   updated or the file is deleted). After 2 seconds it loads the module into
   the new DWM.

It logs to `dwm-host.log` in the same folder, at most 256 KB plus one older
file.

| Exit code | Meaning |
| --- | --- |
| 0 | Stopped, or `--once` succeeded |
| 1 | Error (see the log); also `--stop` when no host runs |
| 2 | Bad arguments |
| 3 | The crash guard has turned the renderer off |
| 4 | DWM's DLLs are not the builds on disk: nothing done |
| 5 | Not elevated |
| 6 | Another host is running |

The module is about 130 KB, because it carries its own C runtime as the rest
of Lumen Glass does. The live test is in [TESTING.md](TESTING.md#live-test-of-the-dwm-host).

## What the probe found

The probe (`tests/live/dwm_probe.cpp`) is a development tool. It points every
entry of some of `dwmcore.dll`'s C++ function tables at stubs in the module
(`src/dwm/probe_stubs.asm`). Each stub counts the call, notes the first two
arguments and jumps on to the original, so DWM behaves exactly as before.
Then it puts the tables back.

- **Safe to do.** The table addresses come from the symbols, and so do the
  table lengths. `dwmcore.dll` is built without C++ type information, so its
  tables sit back to back with nothing in memory to mark where one ends.
  The stubs are valid targets for Control Flow Guard, which DWM's calls check
  (`dwmcore.dll` does not use the stricter eXtended Flow Guard; the module
  checks). DWM ran normally with the stubs in place, and every entry was the
  original again afterwards.
- **The colour matrix is not where to look.** Opening Start, quick settings
  and the notification center for about 12 seconds made no call into
  `CColorMatrixEffect`'s table, with or without our glass.
- **Effect graphs become shaders once.** With our glass, the surfaces' brushes
  made 22 calls to `CEffectBrush::EnsureBrushGraph` and 22 to
  `CCustomKernelEffect::GetSubgraphShaderLinkingBody`. Without it: 0 and 2.
  DWM builds each brush's effect graph when the brush first draws. Each
  effect in it hands DWM a *shader linking body*, a compiled piece of HLSL.
  DWM links the pieces into one pixel shader with Direct3D's function
  linking, and from then on runs only that shader.
- **What that means for refraction.** The blur in our graph is a
  `CCustomKernelEffect`: a kernel that samples its input at fixed offsets. If
  the renderer hands DWM a body of its own for our glass's kernel, one that
  samples at the lens's offsets instead, refraction runs inside DWM's own
  shader. That means no extra pass, nothing extra per frame, and our glass
  only. The next step is to read the bodies DWM links (their HLSL signature
  and constants), and to tell our brushes from others when the graph is
  built.

| Function | still, 15 s | surfaces, our glass on | surfaces, our glass off |
| --- | ---: | ---: | ---: |
| `CEffectBrush::EnsureBrushGraph` | 1 | 22 | 0 |
| `CCustomKernelEffect::GetSubgraphShaderLinkingBody` | 12 | 22 | 2 |
| `CPassthroughEffect::GetSubgraphShaderLinkingBody` | 6 | 11 | 1 |
| `CBrush::Draw` (effect brushes) | 60 | 970 | 1,206 |
| `CEffectBrush::IsReadyToDraw` | 383 | 3,342 | 2,773 |
| `CColorMatrixEffect`, any function | 0 | 0 | 0 |

(Windows 11 build 26300, `dwmcore.dll` 10.0.26100.9278. The surfaces phase
opens and closes Start, quick settings and the notification center, each for
2.5 seconds.)

## How DWM builds the blur

Read from `dwmcore.dll` on disk (10.0.26100.9278), without touching DWM.

- **The pieces are HLSL libraries inside `dwmcore.dll`.** It holds 13
  compiled function libraries (`lib_4_0`, each with a Direct3D 9 fallback).
  The blur's are `SymmetricKernelX1` to `X8` and `SymmetricKernelMax`, each
  also in `MM` and `CC` forms that take one more input. The rest are colour
  conversions, sampling, lighting, shadows and gradients.
- **One blur kernel is a short function.**
  `float4 SymmetricKernelXn(float2 uv0, float4 samplerDataExt)` reads
  `texture0` with `sampler0` and the constant buffer
  `Constants { float4 g_tapInfos[n]; }`. For each tap it samples at
  `uv0 ± tap.xy * samplerDataExt.zw` (`zw` is the size of one texel) and adds
  both samples times `tap.z`. A Gaussian blur is two of these, one per
  direction (`CBlurRenderingGraphBuilder::BuildOnePass`), with up to 128 taps
  per pass.
- **A body is a 48-byte record.** `ShaderLinkingBody` holds the number of
  arguments and a pointer to them, the library's size and address, the
  function's name, the constant buffer's size, and the shader profile.
  `CCustomKernelEffect` keeps its own body in the object (from offset `0xB0`
  in this build) and `GetSubgraphShaderLinkingBody` returns a copy. It writes
  the function's name into the object itself, so changing one object's body
  changes nothing shared.
- **Linked shaders are cached by layout, not by body.** `BuildOnePass` gives
  every kernel effect the shared cache for its tap count
  (`CCustomKernelEffect::s_rgspCache`, nine of them). The cache key comes from
  the linking configuration: input formats and sampling. So two kernels with
  the same number of taps share one linked shader, whatever their bodies.
  A kernel with a body of ours needs its own cache, or DWM would draw other
  blurs with our lens, or ours without it.

So the renderer's job for one glass brush is, when its graph is built:

1. Recognise the brush's kernel effects as ours.
2. Point their body at a library of ours with the same signature
   ([`src/dwm/shaders/lens_kernel.hlsl`](../src/dwm/shaders/lens_kernel.hlsl),
   a prototype that compiles to the same shape). Its last two constant rows
   carry the lens: the glass's rectangle and the corner radius, band and
   bend. It bends the sampling position, then blurs as DWM does.
3. Give them a cache of their own.

Step 1 is still open: the effects are made inside the builder, which is not
reached through a function table, so it needs either a patch to the code
itself or a way to find the objects after they are made.

## Open questions

- Whether the effect's parameters are reachable where the backdrop is
  rendered (stage 2), or the tag must travel another way.
- How DWM's own blur cache interacts with a pass that reads outside the
  glass's bounds; the lens samples a few pixels beyond the edge.
- HDR and colour-managed displays: the pass must work in DWM's working colour
  space.
