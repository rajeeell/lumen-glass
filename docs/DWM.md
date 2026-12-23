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
DIPs (14 by default). On a small glass the band is at most a quarter of its
shorter side (half of half), and the shift narrows in proportion, so a jump
list or a menu bends only at its rim; larger panels are unchanged. The
shader uses the same arithmetic.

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
2. **Find the glass** (in progress). Symbol download and resolution, the
   probe, and the lens trial are built; see
   [What the probe found](#what-the-probe-found),
   [How DWM builds the blur](#how-dwm-builds-the-blur) and
   [The lens, as built](#the-lens-as-built). The lens is drawn on the
   taskbar, Start, the flyouts and the rest of the shell's acrylic (see
   [SURFACES.md](SURFACES.md#on-screen)), with dispersion, and its cost is
   measured. The host turns the lens on from the settings (see
   [Turning the lens on](#turning-the-lens-on)), and Lumen Glass starts the
   host and makes the taskbar's glass again when the lens changes (see
   [How Lumen Glass starts the host](#how-lumen-glass-starts-the-host)).
3. **Refraction.** The pass: lens, dispersion and specular, with a
   `Refraction` setting for strength. Pixel tests on the taskbar, Start and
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
lumen-dwm-host [--settings <file>]          load the module and keep it loaded
lumen-dwm-host --once [--settings <file>]   load it, then exit
lumen-dwm-host --stop     ask a running host to stop (needs no elevation)
lumen-dwm-host --reload   ask it to read the settings again (needs no elevation)
lumen-dwm-host --install --settings <file>   set up the task that starts it, and start it
lumen-dwm-host --uninstall                   stop it, and remove the task and its copy
```

With `--settings`, the host also turns the lens on as that settings file
says, and reads it again on `--reload` (see
[Turning the lens on](#turning-the-lens-on)). The file is the user's own
`settings.ini`; the elevated host only parses it, and every value is held to
its range.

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
   updated or the file is deleted). It looks for the new DWM every 10 ms and
   loads the module into it as it starts, before DWM builds its effects.
   A restart the host made itself for the lens is not counted.

It logs to `dwm-host.log` in the same folder, at most 256 KB plus one older
file.

| Exit code | Meaning |
| --- | --- |
| 0 | Stopped, or `--once` succeeded |
| 1 | Error (see the log); also `--stop` or `--reload` when no host runs |
| 2 | Bad arguments |
| 3 | The crash guard has turned the renderer off |
| 4 | DWM's DLLs are not the builds on disk: nothing done |
| 5 | Not elevated |
| 6 | Another host is running |
| 7 | `--install` or `--uninstall`: the scheduled task could not be set up, started or removed |

The module is about 130 KB, because it carries its own C runtime as the rest
of Lumen Glass does. The live test is in [TESTING.md](TESTING.md#live-test-of-the-dwm-host).

### How Lumen Glass starts the host

The host must run elevated and Lumen Glass does not, so Lumen Glass starts
it through a scheduled task (`src/controller/dwm_host_link.*`,
`src/core/host_task.*`). A task that runs a program with a user's highest
rights may be started by that user without a prompt; only setting it up
needs administrator rights. So Windows asks once:

1. When the settings ask for the lens (the glass on, `Refraction` above 0,
   a surface the lens reaches on), Lumen Glass looks for the task
   `Lumen Glass DWM host <user SID>` in the Task Scheduler's root folder. It
   must run `%ProgramData%\LumenGlass\lumen-dwm-host.exe` with
   `--settings` and this settings file, and that copy and
   `lumen-dwm.dll` next to it must be byte for byte the ones next to
   `lumen-glass.exe`.
2. If not (the first time, or after an update), it runs its own
   `lumen-dwm-host.exe --install --settings <file>` as administrator: the
   UAC prompt. `--install` stops a running host, copies the host and the
   module into the data folder (only administrators may change it), sets up
   the task (the user signed in at the PC, highest rights, no trigger, no
   time limit, on battery too, one copy at a time) and starts it. If the
   prompt is refused, Lumen Glass does not ask again until **Reload
   settings**; the tooltip says why refraction is off.
3. Otherwise it starts the task, with no prompt. A host that already runs
   reads the settings again instead.

The host sets the event `Local\LumenGlassDwmHostLens` each time it has told
the module about the lens: when it loads it into a DWM, after each change,
and when it pauses it. Lumen Glass waits on it (a thread-pool wait, so it
stays idle) and then has the glass make its backdrop brush again: it flips
a bit in the look it sends the Explorer module (`GlassLook::lensEpoch`), and
the module makes a new brush for the backdrop layer only. DWM builds the new
brush's effect, and fills its constants, with the new lens; without this,
the taskbar would keep the lens it had until its glass changed for another
reason (see [Turning the lens on](#turning-the-lens-on)). Start and the
flyouts take the new lens the next time they open. Explorer modules from
before this change ignore the bit until Explorer restarts.

**Reload settings** has the host read the settings again; so does a change
of displays. With the lens no longer wanted, a running host pauses it and
stays. **Quit** stops the host, which pauses the lens. The next start of
Lumen Glass starts the host again, and it restarts DWM once, as when the
lens is first turned on.

`lumen-dwm-host --uninstall`, as administrator, stops the host and removes
the task and the copies `--install` made; the log, the crash guard and the
symbols stay. With `--purge` the whole folder goes, which is what the
uninstaller runs; the module DWM still holds is deleted when Windows next
starts. Only the normal copy of Lumen Glass starts the host (not
copies started with `--instance`). It needs an administrator account: a
standard user's highest rights cannot load the module into DWM.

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
  compiled function libraries (`lib_4_0`; the blur's has no Direct3D 9
  fallback).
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
  So a body of ours must be exactly DWM's blur for every kernel but ours.

So the renderer's job for one glass brush is, when its graph is built:

1. Recognise the brush's kernel effects as ours.
2. Point their body at a library of ours with the same signatures
   ([`src/dwm/shaders/lens_kernel.hlsl`](../src/dwm/shaders/lens_kernel.hlsl)).
   The tap rows' unused fourth components carry the lens: a marker, then
   the band, bend, corner radius, inset and dispersion. It bends the
   sampling position, then blurs as DWM does; unmarked, it is DWM's blur.

Both are built: see [The lens, as built](#the-lens-as-built).

## The lens, as built

The lens trial (`tests/live/dwm_lens.cpp`, see
[TESTING.md](TESTING.md#the-lens-trial)) is a development tool: it puts the
lens into DWM's blur for one run and takes screenshots. It restarts DWM, so
that DWM links its blur shaders again, and loads the module with two watches:

- **`GetSubgraphShaderLinkingBody`** (the `ICompiledEffect` table, entry 3).
  Every body that names `SymmetricKernelX4` to `X8` or `SymmetricKernelMax`
  gets our library and `LumenKernelX4` to `X8` or `LumenKernelMax` instead.
  All kernels of a layout and tap count share one linked shader, so the lens
  kernels are exactly DWM's blur unless a kernel's own constants turn the
  lens on.
- **`FillConstantBuffer`** (the `IEffectInstance` table, entry 9). DWM calls
  it when a kernel's constants change (see
  [Turning the lens on](#turning-the-lens-on)). For kernels of a strength the
  lens was given (`--sigma`, up to eight ranges; see
  [Which kernels](#which-kernels)), the module writes the lens into rows the
  kernel does not read. A kernel of four to eight rows has an unused fourth
  component in each row; the first four carry the marker and the shape,
  two values packed into one float where needed. A `Max` kernel keeps its
  row count in row 0's fourth component and DWM uploads all 128 of its rows,
  so the lens goes in rows 126 and 127, and a `Max` kernel of ours may have 9
  to 126 rows. Kernels of one to three rows (blurs under about two texels)
  have no room for the lens and are left alone.

What it took, on 10.0.26100.9278:

- **DWM calls the body's function with a suffix.** The body names the base
  function; DWM calls it as is, or with `MM` (reads past the edge mirrored)
  or `CC` (clamped), and those two take the source's rectangle in the
  texture as a third input. The taskbar's glass links `...X7MM`. A library
  without the variant DWM wants fails to link (`X9007: prototype is not
  found`), and DWM draws nothing for that blur and tries again every frame.
  So the lens library exports all three, each matching DWM's addressing.
- **Kernels link for `ps_4_0` only.** The blur library has no Direct3D 9
  blobs, and every kernel body carries profile 2. DWM links other shaders
  for `ps_4_0_level_9_3`.
- **The source rectangle is the glass.** The lens takes the `MM`/`CC`
  rectangle as the glass's bounds. DWM blurs at half the screen's
  resolution, so one texel is two pixels.
- **The linker is watched too.** With the lens on, the module makes a
  linker, a linking graph and a module of its own in DWM, and points the
  shared function tables of `d3dcompiler_47.dll` (`Link`, `UseLibrary`,
  `CallFunction`, `CreateModuleInstance`, `CreateInstance`) at hooks that
  log each call's result and the linker's error text. That is how the
  suffix showed up.

- **The lens kernels are DWM's, unmarked.** Every blur of the kinds the
  lens stands in for runs our code, not only our glass's. So all 18 lens
  functions (X4 to X8 and Max, each plain, `MM` and `CC`) were drawn against
  DWM's own 18 with WARP, from Gaussian taps as DWM builds them: the
  outputs are identical, or differ by at most 3e-7 for 20 rows. Marked, each
  changes the vertical pass only. DWM keeps X1 to X4 in one library and X5
  to X8 and Max in another; the swap replaces the library too, so that
  makes no difference.

The result: DWM draws the taskbar's glass with `LumenKernelX7MM`, and Start,
its side panel and quick settings with `LumenKernelMaxMM` (nine rows). The
lens bends the backdrop along their edges and rounded corners. Those nine
rows are Windows' shell acrylic, shared by nearly every shell surface, so
the same kernel reaches the volume pop-up, Search, Alt+Tab and the others
(see [SURFACES.md](SURFACES.md)).

### Which kernels

A blur kernel's taps follow from one number: the Gaussian's standard
deviation σ, in texels of the half-resolution texture. DWM weights texel i
by exp(−i²/2σ²) out to a reach that grows with σ, halves the middle texel's
weight, and pairs texels 0 and 1, 2 and 3, and so on, into one row each, at
the pair's weighted middle. So row 1's offset is 2 + w₃/(w₂ + w₃), which
gives σ whatever the reach, and row 0's offset checks that the rows are a
Gaussian's (`SigmaOfRows` in `src/dwm/handshake.h`). The taskbar's kernel
(7 rows, first row 0.6622 and 0.1189) is σ = 5 exactly: Blur 8 DIPs at 125%
is 10 pixels, 5 texels.

So the lens is given ranges of σ, not exact taps. The module works out each
kernel's σ from its rows and marks it if σ falls in a range. That covers any
Blur setting and any display scale with one rule: the taskbar's σ is
Blur × scale ÷ 2. The shell's acrylic measured σ = 6.897 and Widgets'
6.667 at 125%, about 11.0 and 10.7 DIPs.

### Turning the lens on

`lumen-dwm-host --settings <file>` turns the lens on as the settings say
(`src/core/lens_plan.*`, `src/dwm/lens_setup.*`). From `Refraction`, `Blur`,
the surfaces that are on and each display's scale it makes the plan: a σ
range for the taskbar on each display (Blur × scale ÷ 2, 2% each way), one
for the shell's acrylic and Widgets (10.4 to 11.4 DIPs), and the shape from
the primary display's scale: the bend is `Refraction` in texels, the band
1.5 times that, the corners 8 DIPs round, no dispersion. `Refraction=0`, the
master switch off, or no surface the lens reaches means no bending. It finds
the two watched entries and the shader caches in this build of
`dwmcore.dll` from its symbols, which it downloads from Microsoft's symbol
server once per build into `%ProgramData%\LumenGlass\symbols`. Only the
PDB's name and identity are sent.

What the live runs showed about DWM:

- **DWM keeps the kernel it was given.** It asks for an effect's kernel
  body once, when it builds the effect, and keeps it. Retiring the linked
  shaders makes DWM link them again, but from the bodies it kept: DWM's own
  kernels. So the lens reaches only effects DWM builds while the module is
  in, and the taskbar and Start are built long before. When the lens is to
  bend in a DWM that ran before the module was in, the host restarts DWM
  (the screen goes dark for about a second) and puts the module into the
  new one as it starts, looking for it every 10 ms. Every effect is then
  built with the lens kernels. DWM is restarted at most once in 5 minutes,
  and the crash guard does not count it.
- **DWM keeps the constants it filled.** It calls `FillConstantBuffer`
  when an effect's constants change, not every frame, and fills only the
  rows the kernel uses. Start's effects change each time it opens; the
  taskbar's only when its glass is applied again. So the module also clears
  its mark from every kernel that is not ours whenever DWM fills one: a mark
  left in a `Max` kernel's rows 126 and 127 would otherwise stay for good.
  A change to the lens reaches each surface when DWM next fills its
  constants: Start and the flyouts at once, the taskbar when its glass is
  made again (Lumen Glass does that each time the lens changes; see
  [How Lumen Glass starts the host](#how-lumen-glass-starts-the-host)).
- **Off pauses the lens.** With no σ range the lens kernels stay in and
  bend nothing, so they draw DWM's own blur, and bending again needs no
  restart. Stopping the host pauses it the same way; the lens kernels go
  when DWM next restarts.
- **Changing the lens in place.** A new handshake replaces the lens while
  its hooks are in: the module checks a watched entry by the original it
  holds.

On 10.0.26300.10075 at 125%, the host turned the lens on (one restart) and
Start bent as it did in the trial. Paused, and after the host stopped,
Start's pixels matched the unbent frame exactly (unmarked lens kernels draw
like DWM's own; see [Which kernels](#which-kernels)), and on again matched
the first time exactly. The taskbar kept the lens while paused, as above:
the test did not apply its glass again.

Started by Lumen Glass (same build and scale), the first start asked once
for administrator rights, set up the task and started the host, which
restarted DWM. Reloads to `Refraction` 12, 0 and 24 each changed the
taskbar (pixels against a striped pattern, the clock left out), and 24
again matched the first 24 exactly. Quit stopped the host; the next start
asked nothing, started the task, restarted DWM once, and the taskbar matched
the first 24 exactly. `--uninstall` removed the task and the copies.

### The look

- **The lens is drawn in the second pass.** `CBlurRenderingGraphBuilder::Build`
  builds the horizontal pass first and the vertical pass from its result, so
  the vertical pass is the last to touch the backdrop. The lens bends there,
  and anything drawn there is not smeared by the other pass.
- **Dispersion.** Inside the band, red is read from a little less far out
  than the lens bends and blue from a little further (`--dispersion`, a
  share of the bend), so edges pick up a faint fringe. It costs two more
  blurs, only for pixels in the band. Only the
  trial tool still turns it on: at 0.3, the first choice, high-contrast
  wallpapers got rainbow streaks along every edge of Start.
- **Narrower on small glass.** The band is at most half of the glass's
  shorter half-size, measured in the kernel from the rectangle it blurs, and
  the bend narrows with it (`kMaxBandShare`). Without it, a jump list about
  35 texels tall was bent across its whole height.
- **Round corners for the bend.** The bend follows a rounded rectangle whose
  corners are at least as round as the band is wide. Around the glass's own
  tight corners the bend's direction turned at once along the corner's
  diagonal and left a visible crease.
- **No rim in the kernel.** A highlight along the edge, brightened toward
  white in the blur, came out at about 1.5% brightness on Start: DWM lays the
  acrylic's tint over the blur, and that hides most of anything the blur
  adds. Refraction and dispersion only move colours, which the tint keeps. A
  highlight would belong in a layer above the tint.

### What it costs

The lens trial measures DWM while a pattern moves behind the taskbar and an
open Start, so that DWM blurs anew every frame: its running time on the GPU's
3D engines (DWM draws on the High Priority 3D engine) and its CPU time, for
ten seconds without the lens and ten with it. On 10.0.26100.9278 with AMD
graphics:

| Lens | DWM on the GPU, without | with | CPU, without | with |
| --- | --- | --- | --- | --- |
| band 24, bend 16, dispersion 0.3 | 25.6% | 27.5% | 41.4% | 41.5% |
| band 30, bend 24, dispersion 0.5 | 25.9% | 26.7% | 40.0% | 39.3% |

So about one or two points of GPU time with the backdrop changing every
frame, and nothing measurable on the CPU. When nothing behind the glass
changes, DWM does not blur again, and the lens costs nothing.

## Open questions

- Whether the effect's parameters are reachable where the backdrop is
  rendered (stage 2), or the tag must travel another way.
- What the lens should show beyond the glass's edge. It samples past the
  source rectangle, which DWM's `MM` addressing mirrors back inside; a
  larger source rectangle would show the real backdrop there.
- HDR and colour-managed displays: the pass must work in DWM's working colour
  space.
