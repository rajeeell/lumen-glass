# Configuration

Lumen Glass keeps its settings in a plain text file:

```
%APPDATA%\LumenGlass\settings.ini
```

The file is created with comments and default values the first time Lumen
Glass runs.

## The settings window

Click the tray icon, choose **Settings** from its menu, or run
`lumen-glass.exe` again while it runs. The window has:

- **Glass**, the master switch (`Enabled`). The other settings are greyed
  out while it is off.
- **Where**: Taskbar (with Alt+Tab, Task View, menus and window previews),
  Start menu, and quick settings and notifications (with jump lists).
- **Look**: sliders for Blur, Tint, Edge light (`Highlight`) and
  Refraction. Clicking a slider moves it to that point; the arrow keys,
  Page Up, Page Down, Home and End work too.
- **Start with Windows** (only in the normal copy, not one started with
  `--instance`).
- **Reset to defaults** and **Open settings file**.

Every change shows at once. The window writes the file 0.4 s after the last
change, and changes only the values in it: comments, other keys and the
order of the lines stay as they were. It follows the dark or light app mode
and the accent color, works with the keyboard (Tab, Space, Esc closes it)
and frees everything it used when it closes.

To edit the file by hand instead, choose **Open settings file**, save your
changes, then choose **Reload settings** from the tray icon's menu.

> **Pre-release note:** in the current development builds, `Enabled`,
> `Taskbar`, `Start`, `Blur`, `Tint` and `Highlight` work: they give the
> taskbar and Start menu glass. The other settings are read but take effect
> in later releases; see
> the [roadmap](ROADMAP.md).

## Settings

```ini
[General]
Enabled=1

[Surfaces]
Taskbar=1
Start=1
Flyouts=1
Windows=1

[Glass]
Blur=8
Tint=20
Highlight=60
Refraction=24
```

| Section | Key | Values | Default | Meaning |
| --- | --- | --- | --- | --- |
| `General` | `Enabled` | on/off | `1` | Master switch. `0` turns every effect off. |
| `Surfaces` | `Taskbar` | on/off | `1` | Glass on the taskbar, and a tint and edge light on Alt+Tab, Task View, Explorer's menus (Win+X) and the window previews ([how](EXPLORER.md#alt-tab-task-view-menus-and-previews)) |
| `Surfaces` | `Start` | on/off | `1` | Glass on the Start menu and its side panel ([how](EXPLORER.md#the-start-menu)). Start is tinted a little more than the taskbar, for its small text |
| `Surfaces` | `Flyouts` | on/off | `1` | Glass on quick settings, the notification center, pop-up notifications and the taskbar's jump lists |
| `Surfaces` | `Windows` | on/off | `1` | Glass on app title bars and frames |
| `Glass` | `Blur` | 0 to 30 | `8` | How frosted the glass is (the blur's standard deviation, in DIPs). `0` is clear glass |
| `Glass` | `Tint` | 0 to 100 | `20` | How much the glass darkens what is behind it (lightens it in the light theme), so icons and text stay readable |
| `Glass` | `Highlight` | 0 to 100 | `60` | Brightness of the light on the glass: the bright top edge, the glow under it and the sheen. `0` turns it off |
| `Glass` | `Refraction` | 0 to 40 | `24` | How far the glass edge bends what is behind it, in DIPs, on the taskbar, Start and the flyouts ([how](DWM.md)). Needs the DWM host: the first time, Lumen Glass asks once for administrator rights to set it up ([why](DWM.md#how-lumen-glass-starts-the-host)). `0` turns it off |

The glass follows Windows' light or dark mode (Settings > Personalization >
Colors) and changes when you switch.

## How the file is read

- **On/off values** accept `1`/`0`, `true`/`false`, `yes`/`no` and `on`/`off`,
  in any case.
- **Numbers** use a dot as the decimal point (`2.5`). Values outside the range
  are clamped to it.
- **Anything invalid keeps its default.** A typo can never leave Lumen Glass
  in a broken state. If the whole file cannot be read (for example, it is
  over 1 MB), Lumen Glass uses the defaults and says so in the tray icon's
  tooltip.
- Section and key names are not case-sensitive. If a key appears twice, the
  last one wins.
- Lines starting with `;` or `#` are comments.
- The file can be saved as UTF-8 (with or without a byte order mark) or
  UTF-16.
- If you delete the file, Lumen Glass writes a fresh default one the next time
  it loads settings.

## Start with Windows

Off by default. Choose **Start with Windows** in the tray icon's menu to
have Lumen Glass start when you sign in; choose it again to stop. It adds a
`LumenGlass` entry to your own startup list
(`HKCU\Software\Microsoft\Windows\CurrentVersion\Run`), so it needs no
administrator rights, and it shows up in Task Manager's *Startup apps* page,
where you can turn it off too.

- The entry starts the copy of `lumen-glass.exe` you turned it on from. If
  you move the program, the menu shows it unchecked: turn it on again.
- A copy started with `--config-dir` (a portable copy) starts with the same
  settings folder.
- Turning it on from the menu also clears a "disabled" choice made in Task
  Manager. Turning it off removes the entry completely.

## safety.ini

Lumen Glass also writes `safety.ini` in the same folder: the state of its
crash guard, which turns the taskbar glass off if Explorer crashes twice in
15 minutes while it runs, and likewise the glass of Start, quick settings or
the notification center if their process does
([details](EXPLORER.md#the-crash-guard)). Its sections are `[Explorer]` (the
taskbar), `[Start]`, `[QuickSettings]` and `[Notifications]`. It is not a
settings file. To turn the glass back on, choose **Turn taskbar glass back
on** (or Start, quick settings, notification) in the tray menu, or delete the
file and restart Lumen Glass.

## Command line

```
lumen-glass [--config-dir <folder>] [--instance <name>] [--no-explorer]
lumen-glass --dump-<part>
```

| Option | Meaning |
| --- | --- |
| `--config-dir <folder>` | Read `settings.ini` from another folder, for example for a portable copy |
| `--instance <name>` | Run a separate copy beside the normal one. Used by the tests. 1 to 32 letters, digits, `.`, `-` or `_` |
| `--no-explorer` | Leave the shell alone. Used by the tests |
| `--dump-<part>` | Write the element tree of one part of the shell to `%TEMP%\LumenGlass\<part>-tree.txt` and exit. Parts: `taskbar`, `start`, `quick-settings`, `notifications`. Useful for bug reports; see [EXPLORER.md](EXPLORER.md#finding-element-names-on-a-new-windows-build) |
| `--help` | Show the options |

Only one copy runs per instance name. Starting a second one does nothing
(exit code 3).
