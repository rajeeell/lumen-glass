# Testing

Lumen Glass promises to be light and to never leak. Those promises are checked
by tests on every pull request, not by hand.

```powershell
ctest --preset release            # everything
ctest --preset release -L unit    # unit tests only (under a second)
ctest --preset release -L soak    # soak test only (about 30 seconds)
```

Use `--preset debug` to add heap leak checks, and `--preset asan` (after
`cmake --preset asan` and `cmake --build --preset asan`) to look for memory
errors.

## Unit tests

`tests/unit` holds tests for the pure code in `src/core`: text decoding, the
INI parser, settings, command-line options and the glass geometry. They use a
small built-in harness (`tests/unit/test.h`), so there is nothing to install.

```cpp
TEST(SettingsAreRead) {
    CHECK(SettingsFromIni(IniDocument::Parse(L"[General]\nEnabled=0")).enabled == false);
}
```

- Run a subset by passing part of a test name:
  `build\Release\lumen_unit_tests.exe Ini`. A name that matches nothing is an
  error (exit code 2), so a typo can't look like a pass.
- In Debug builds, **every test also fails if it leaks heap memory**, and
  heap corruption ends the run with exit code 3.
- `RandomFilesAlwaysGiveUsableSettings` feeds 2,000 random and half-valid
  files through the settings pipeline. The seed is fixed, so failures always
  reproduce.

## Soak test

`tests/soak` (`lumen_soak.exe`) runs the real `lumen-glass.exe` with its own
temporary settings folder and instance name, and with `--no-explorer`, so it
never touches your settings, your taskbar or a copy of Lumen Glass you are
running. It:

1. checks that the default settings file is written on first run;
2. checks that a second copy with the same instance name exits with code 3;
3. checks that a bad argument exits with code 2;
4. drives the controller 3,000 times through every code path that allocates
   (settings reload, menu building, icon loading, and every tenth time
   making, drawing and closing the settings window without showing it), while rewriting
   `settings.ini` with valid, broken, random, empty, UTF-16, oversized and
   missing files, and pretending Explorer restarted;
5. **fails if private memory, kernel handles, GDI objects or USER objects keep
   growing.** After a warm-up, it samples five times, each time with the same
   settings file just loaded and once private memory has held still for two
   seconds, and fits a line through the samples: a real leak grows steadily
   with the cycles, while caches level off. The wait matters because the
   controller's segment heap gives freed pages back to Windows about a second
   after they are freed, so memory measured right after a busy burst can
   include a few hundred KB that is already free;
6. **fails if the controller uses CPU while idle** (more than 5 ms per second)
   **or uses more than 25 MB** of private memory;
7. closes the controller and requires exit code 0. In Debug builds the
   controller checks its heap at exit and returns 4 if anything leaked.

Options, for longer runs on your machine:

```powershell
build\Release\lumen_soak.exe build\Release\lumen-glass.exe --cycles 100000 --idle-seconds 60
```

| Option | Default | Meaning |
| --- | --- | --- |
| `--cycles` | 3000 | Exercise cycles |
| `--idle-seconds` | 10 | Length of the idle measurement |
| `--max-private-mb` | 25 | Private memory ceiling |
| `--max-growth-kb` | 64 | Allowed private memory growth after the warm-up (fitted trend) |

### Under AddressSanitizer

AddressSanitizer keeps freed memory aside for a while to catch use after
free, and reserves a lot of memory for itself. So in the `asan` build, the
soak test runs with a 4 MB quarantine, a 2 MB growth allowance and no 25 MB
ceiling. Its job there is finding memory errors; the Release and Debug builds
check for leaks.

`lumen-glass.exe` has no console, so sanitizer reports are written to
`build-asan\asan-logs\asan.<process id>`. CI uploads that folder when the job
fails.

`lumen-explorer.dll` is built without the sanitizer, even in the `asan`
build: it runs inside `explorer.exe`, which is not built with AddressSanitizer
and cannot load its runtime. The Explorer module's memory is checked by the
live stress test instead.

## Live tests of the Explorer module

`tests/live` checks the Explorer module against the real taskbar, Start menu
and flyouts, so these
tests are **not** part of `ctest` or CI. Run them by hand on your desktop,
with the PC unlocked: the stress and restart tests after changing anything
in `src/explorer` or `src/controller/explorer_link.*`, and the others after
changing what they cover (each section says what).

Windows keeps `lumen-explorer.dll` loaded until Explorer restarts, so after
rebuilding the module, restart Explorer first, or the old module is tested.
Run test builds from a copy of the files so the build folder is not locked.

### Stress test

```powershell
build\Release\lumen_explorer_live.exe --cycles 1000
```

It loads `lumen-explorer.dll` into Explorer if needed, then:

1. checks the module answers and tracks one taskbar background per monitor,
   and not the thumbnail popup's;
2. turns the glass on and off. It checks the module reports every taskbar
   changed, and that a taskbar pixel returns to exactly its old colour.
   **It fails if it cannot read the screen** (the PC is locked, which it
   asks Windows, or the display is off), because then it cannot see the
   taskbar;
3. repeats that many times: each cycle turns the glass on with one look,
   switches to another look and turns it off. It confirms every 100th change
   really happened, and **fails if Explorer's private memory grows by more
   than 1 MB, or its handles, GDI or USER objects grow**;
4. leaves the taskbar as Windows draws it.

**Don't touch the PC while it runs.** Explorer does a lot of its own work
while you use the PC (opening windows and menus, adding taskbar buttons):
in one 5-minute measurement of normal use its private memory grew by 100 MB
with no test running. If the keyboard or mouse is used during step 3, the
test does not judge the counts and ends with **INCONCLUSIVE** (exit code 3)
instead of passing. Run it again without touching the PC.

Results on the machine this was written on (10,000 cycles, 20,000 look
changes, PC untouched): Explorer's private memory grew by 4 KB; handles, GDI
and USER objects did not grow.

#### The Start menu

```powershell
build\Release\lumen_explorer_live.exe --surface start --cycles 1000
```

The same test against `StartMenuExperienceHost.exe`: it checks the module
tracks one to three Start panels (the menu, its side panel and, once a folder
was opened, the folder) and measures the
Start host instead of Explorer. Start is closed while it runs, so there is no
pixel check. The Start host keeps working for a while after it starts and
after Start was opened (one run started right after opening Start three
times saw 2.3 MB and 57 handles of growth that Start released later). If you
just restarted it or opened Start, wait a minute before measuring.

Results on the machine this was written on (4 runs in a row, 4,200 cycles,
Start not opened): the Start host's private memory went from 116,344 KB to
116,292 KB and its handles from 1,960 to 1,954. On screen, Start with the
glass removed matched Start before the glass at every sampled pixel.

To check Start by eye: with Lumen Glass running, open Start over a colourful
window or wallpaper. The colours should show through, frosted, under a dark
(or, in light mode, white) tint, with a bright top edge. Quit Lumen Glass and
open Start again: it must look exactly as Windows draws it. Switch between
light and dark mode with the glass on and check both.

#### Quick settings and notifications

```powershell
build\Release\lumen_explorer_live.exe --surface quick-settings --cycles 1000
build\Release\lumen_explorer_live.exe --surface notifications --cycles 1000
```

The same test against `ShellHost.exe` (quick settings: the toggles and the
media card) and `ShellExperienceHost.exe` (the notification list, the
calendar, and the pop-up notifications Windows keeps ready, up to 8). Open
each flyout once after its host starts, so its elements exist.

The notification host is suspended while the notification center is closed,
and the test asks it questions that need an answer, so **keep the
notification center open** while testing it (press Win+N, then start the
test without clicking anything, for example from a script). Quick settings
can stay closed.

Results on the machine this was written on (PC untouched): quick settings,
three runs in a row in the same host (3,000 cycles), went from 64,384 KB to
63,384 KB of private memory, and its handles from 2,406 to 2,302; the
notification center, 1,000 cycles, from 56,032 KB to 54,924 KB. Before the
module kept its layer in the panel (see
[EXPLORER.md](EXPLORER.md#a-layer-under-the-content)), quick settings grew
by about 1.5 MB per 1,000 cycles, and this test caught it. On screen, both
flyouts with the glass removed matched the flyouts before the glass, apart
from the clock and the keyboard focus outline.

To check by eye: with Lumen Glass running, open quick settings (Win+A) and
the notification center (Win+N) over a colourful window. The colours should
show through both panels, frosted and tinted, under the toggles, sliders,
notifications and calendar, with Windows' outline kept. Quit Lumen Glass, or
end it in Task Manager, and open them again: they must look exactly as
Windows draws them.

### Explorer restart test

```powershell
powershell -ExecutionPolicy Bypass -File tests\live\explorer_restart.ps1 -Dir build\Debug
```

**This restarts Explorer four times, which closes open File Explorer
windows.** Quit any running copy of Lumen Glass first. It:

1. restarts Explorer with Lumen Glass not running and checks the new
   Explorer has no module;
2. starts `lumen-glass.exe` with its own settings folder and **fails if the
   taskbar has no glass within 20 seconds, or loading the module costs
   Explorer more than 16 MB**;
3. restarts Explorer three times (`-Restarts N` to change) while Lumen Glass
   runs, and **fails unless the module is loaded into each new Explorer and
   the taskbar has glass again**, or if Lumen Glass grows;
4. quits Lumen Glass and requires exit code 0 and a restored taskbar.

Point `-Dir` at a Debug build to add the heap checks at exit, or at the
`asan` build to look for memory errors in the controller (copy the
AddressSanitizer DLL next to the exe, as the build does). The test checks the
taskbar through the module, so it also works while the PC is locked; it only
compares taskbar pixels when the PC is unlocked.

Results on the machine this was written on: loading the module cost Explorer
under 1 MB and 10 handles; after each restart the glass was back within 2
to 9 seconds (the module loads once the new Explorer has started its XAML,
which varies); Debug and AddressSanitizer builds exited cleanly, with no
sanitizer reports.

### Crash guard test

```powershell
powershell -ExecutionPolicy Bypass -File tests\live\crash_guard.ps1 -Dir build\Debug
```

**This ends Explorer four times, which closes open File Explorer windows.**
Quit any running copy of Lumen Glass first. It ends Explorer with chosen exit
codes (`TerminateProcess`), which is how a crash looks to Lumen Glass without
crashing anything for real, and checks that:

1. a kill (exit code -1, as Task Manager does) is not counted and the glass
   comes back;
2. one crash (access violation) is counted and the glass still comes back;
3. a second crash (a XAML failure code) turns the glass off: the module is
   not loaded into the new Explorer;
4. it stays off when Lumen Glass restarts;
5. **Turn taskbar glass back on** brings it back and resets the count;
6. Lumen Glass exits with code 0 and the taskbar is restored.

Run it after changing the crash guard. Results on the machine this was
written on: passed with the Debug build and the AddressSanitizer build (no
sanitizer reports).

### Start with Windows test

```powershell
powershell -ExecutionPolicy Bypass -File tests\live\start_with_windows.ps1 -Dir build\Debug
```

**This writes the `LumenGlass` value in your Run key**, and puts back
whatever was there when it ends. Quit any running copy of Lumen Glass first.
It runs the **Start with Windows** menu command through `WM_COMMAND` and
checks that turning it on writes the right command (with `--config-dir`),
clears a "disabled" choice made in Task Manager, that turning it off removes
the entry and nothing is left behind, that `lumen-glass.exe` exits with
code 0, and that a normal copy takes over the entry of a copy in another
folder, but not a portable one's. Run it after changing `src/controller/startup_entry.*`.

It does not sign out and back in. The command it writes is checked by unit
tests (`tests/unit/startup_tests.cpp`), which split it the way Windows does.

## Test of the installer

`tests/setup/setup_test.ps1` runs the installer for real, on a machine that
is thrown away afterwards: CI runs it on every pull request, and the release
workflow on the installer it is about to publish. It starts the portable copy
and installs over it, turns Start with Windows off and updates, opens the
Start menu's shortcut, and uninstalls. It checks the files, the shortcut, the
Settings > Apps entry, the startup entry, that exactly one copy runs, that the
shell let go of the module, and that the settings stay. It refuses to run
where Lumen Glass is installed or has settings.

It keeps refraction off, so removing the DWM host's task
(`lumen-dwm-host --uninstall --purge`) has to be checked by hand.

## Live test of the DWM host

From an elevated PowerShell:

```powershell
build\Release\lumen_dwm_live.exe
```

**This loads code into `dwm.exe` and restarts DWM three times**: the screen
goes black for a moment each time. Save your work first. A small test
window moves around during the soak. Options: `--soak-seconds N` (default
180). It checks, against the real DWM (see [DWM.md](DWM.md#stage-1-as-built)):

1. `--stop` with no host running says so;
2. `--once` loads the module, once only, and secures
   `%ProgramData%\LumenGlass` (owner Administrators, its own rules, nothing
   writable by users);
3. the module's checks: the right builds start it; another build of
   `dwmcore.dll`, another handshake version, or a DLL DWM does not have leave
   it inert with the matching result;
4. a soak with DWM drawing all the time (a moving window): DWM's memory and
   handles stay level;
5. the watching host: a second host refuses to run; after DWM ends normally
   it loads the module into the new DWM and counts no crash; after DWM ends
   with 0xC0000005 (how a crash looks, without crashing anything) it counts
   one crash and loads it again;
6. `--stop` ends the host with code 0;
7. finally it deletes the crash record and restarts DWM once more, so DWM
   runs without the module.

Results on the machine this was written on (Release, Windows 11 build
26300, udwm 10.0.26100.9949): passed, 32 checks. `--once` took 141 ms.
Loading the module added 0.1 MB to DWM's private memory and no handles.
Over a 180-second soak DWM went from 424.9 to 424.8 MB and 5,348 to 5,348
handles, against its own 10 MB of noise over 30 seconds without the module.

### The probe

A development tool, not a test: it shows which of `dwmcore.dll`'s virtual
functions run while DWM draws (see [DWM.md](DWM.md#what-the-probe-found)).
Start Lumen Glass, then from an elevated PowerShell:

```powershell
build\Release\lumen_dwm_probe.exe --symbols <folder with dwmcore.pdb>
build\Release\lumen_dwm_probe.exe --download
build\Release\lumen_dwm_probe.exe --symbols <folder> --resolve-only
```

`--download` fetches the PDB from Microsoft's symbol server into
`%ProgramData%\LumenGlass\symbols`. `--resolve-only` only finds the tables,
and needs no elevation. A full run takes about a minute. It opens and closes
Start, quick settings and the notification center with Lumen Glass's glass
on, closes Lumen Glass, and does the same again without it. Then it checks
that every table entry in DWM is the original again and prints the calls per
phase. It ends by restarting DWM (the screen goes black for a moment), so
save your work first. Function names in its table can be those of another
function with identical code, which the linker merged.

### The lens trial

A development tool too: it puts the lens kernel into DWM's blur for one run
(see [DWM.md](DWM.md#the-lens-as-built)). Start Lumen Glass, save your work,
then from an elevated PowerShell:

```powershell
build\Release\lumen_dwm_lens.exe --symbols <folder> --sigma 5 --sigma 6.5,7.1
build\Release\lumen_dwm_lens.exe --symbols <folder> --sigma 5 --sigma 6.5,7.1 --band 30 --bend 24 --dispersion 0.5
build\Release\lumen_dwm_lens.exe --symbols <folder> --sigma 5 --sigma 6.5,7.1 --debug 1
```

`--sigma` names blur kernels for the lens by their strength: the
Gaussian's standard deviation in texels, as `lumen_dwm_survey` prints it,
as one value (give or take 1%) or a range such as `6.5,7.1`. Give it up to
eight times (see [DWM.md](DWM.md#which-kernels)). At 125% scale, 5 is the
taskbar's glass at Blur 8. 6.5 to 7.1 covers Windows' shell acrylic (6.897),
which Start, the flyouts and most other shell surfaces share, and Widgets
(6.667) (see [SURFACES.md](SURFACES.md)). `--band`, `--bend`,
`--radius` and `--inset` shape the lens, in texels (a texel is two pixels:
DWM blurs at half resolution), and `--dispersion` (0 to 0.99, 0.3 if not
given) how far apart red and blue bend. `--debug 1` draws the mapping
instead: red and green run across the glass, blue repeats every 32 texels.
The tool shows a striped pattern behind the shell, screenshots the taskbar,
Start and quick settings, restarts DWM with the lens on, and screenshots them
again (`lens-*.bmp`, next to the tool). `--all` adds the surfaces the survey
covers (see below): the notification center, Search, the volume pop-up, the
Win+X menu, a jump list, window previews, Alt+Tab, Task View and Widgets.
The first volume shot of a session can miss the pop-up. It passes when DWM draws kernels of each
range with the lens in their constants. It also logs every call DWM makes to
the HLSL linker, with the linker's error text, and restarts DWM at the end.

Without `--debug`, it also measures the lens's cost: for ten seconds before
the restart and ten with the lens on, the pattern moves behind the taskbar
and an open Start, and the tool reports DWM's time on the GPU's 3D engines
and its CPU time (see [DWM.md](DWM.md#what-it-costs)). The GPU time comes
from the GPU Engine performance counters' running time and is checked
against their utilization, so the two figures should agree. About two
minutes.

### The surface survey

Another development tool. It opens the shell's surfaces one at a time and
records the windows each one shows and the blur kernels DWM draws for it
(see [SURFACES.md](SURFACES.md)). It changes nothing on screen. Save your
work, then from an elevated PowerShell:

```powershell
build\Release\lumen_dwm_survey.exe --symbols <folder>
```

The surfaces, in order: Start, quick settings, the notification center,
Search, Widgets, the volume pop-up, window previews (Win+T), a jump list
(Win+Alt+1), Alt+Tab, Task View, the Win+X menu, and a classic context menu
of the tool's own. Each is opened with its keys, left open for 2.5 seconds
and closed with Esc. To show the volume pop-up, the tool turns the volume up
one step and back down. For each surface, the tool prints:

- each new window, with its class, its process, and whether that process
  loads XAML or WebView2;
- each blur kernel drawn, by rows and first tap row, and its strength
  (σ), in the form `--sigma` takes.

It ends with a table of kernels by surface, then restarts DWM. Run it with
Lumen Glass running and again without it, to tell its kernels from Windows'
own. About a minute per run.

## Testing the tests

A test that never fails proves nothing, so the harness itself was checked by
planting bugs and confirming each one fails the run:

| Planted bug | Caught by |
| --- | --- |
| 256 bytes leaked per cycle | soak: memory growth, and the Debug exit check |
| One 16-byte leak in the whole run | the Debug exit check (exit code 4) |
| An event handle leaked per cycle | soak: handle growth |
| A GDI brush leaked per cycle | soak: GDI growth |
| An 8-byte heap buffer overflowed by one byte | AddressSanitizer, with file and line in the report |
| A unit test that leaks 16 bytes | the unit harness's leak check |
| The same heap overflow, in a Debug build | soak: the controller ends with exit code 5 within half a second |

Real bugs the live tests caught:

| Bug | Caught by |
| --- | --- |
| The glass attached afresh on every change (Explorer kept about 0.9 KB each time) | live stress test: Explorer's memory grew 2.7 MB over 3,000 cycles |
| An AddressSanitizer build of the module, which Explorer cannot load | restart test: the taskbar never got glass |
| The lock screen's picture read as the taskbar, so a pixel check passed | the locked-session check now in the stress and restart tests |

When you change the harness, repeat the relevant check.

### No dialogs in Debug builds

The C runtime's debug heap normally reports heap corruption and failed
assertions in a dialog box and waits for a click, so an unattended test would
hang instead of failing. Debug builds of `lumen-glass.exe` and the unit tests
write the report to stderr and the debugger instead and exit at once
(`src/win/crt_debug.h`): `lumen-glass.exe` with code 5, the unit tests with
code 3.

## Exit codes of lumen-glass.exe

| Code | Meaning |
| --- | --- |
| 0 | Closed normally |
| 1 | Could not start (for example, the window could not be created) |
| 2 | Bad command-line arguments |
| 3 | Another copy with the same instance name is already running |
| 4 | Debug builds only: heap memory was still allocated at exit |
| 5 | Debug builds only: the C runtime found heap corruption or a failed assertion |
| 6 | `--unload`: the running copy or a shell process did not end |

## Measuring by hand

The soak test prints the numbers it measures. For a quick look at a running
copy, open Task Manager, go to *Details*, and add the *Memory (private working
set)*, *Handles*, *GDI objects* and *USER objects* columns.
