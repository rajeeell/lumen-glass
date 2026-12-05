# Configuration

Lumen Glass keeps its settings in a plain text file:

```
%APPDATA%\LumenGlass\settings.ini
```

The file is created with comments and default values the first time Lumen
Glass runs. To edit it, choose **Open settings file** from the tray icon's
menu, save your changes, then choose **Reload settings**.

> **Pre-release note:** in the current development builds, `Enabled` and
> `Taskbar` work: they make the taskbar background see-through. The other
> settings are read but take effect in later releases; see the
> [roadmap](ROADMAP.md).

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
Refraction=14
```

| Section | Key | Values | Default | Meaning |
| --- | --- | --- | --- | --- |
| `General` | `Enabled` | on/off | `1` | Master switch. `0` turns every effect off. |
| `Surfaces` | `Taskbar` | on/off | `1` | Glass on the taskbar. Today: makes its background see-through ([how](EXPLORER.md)) |
| `Surfaces` | `Start` | on/off | `1` | Glass on the Start menu |
| `Surfaces` | `Flyouts` | on/off | `1` | Glass on quick settings, the notification center and context menus |
| `Surfaces` | `Windows` | on/off | `1` | Glass on app title bars and frames |
| `Glass` | `Blur` | 0 to 30 | `8` | How frosted the glass is (the blur's standard deviation, in DIPs) |
| `Glass` | `Refraction` | 0 to 40 | `14` | How far the glass edge bends what is behind it, in DIPs |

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

## Command line

```
lumen-glass [--config-dir <folder>] [--instance <name>] [--no-explorer]
lumen-glass --dump-taskbar
```

| Option | Meaning |
| --- | --- |
| `--config-dir <folder>` | Read `settings.ini` from another folder, for example for a portable copy |
| `--instance <name>` | Run a separate copy beside the normal one. Used by the tests. 1 to 32 letters, digits, `.`, `-` or `_` |
| `--no-explorer` | Leave the taskbar alone. Used by the tests |
| `--dump-taskbar` | Write the taskbar's element tree to `%TEMP%umenglass	askbar-tree.txt` and exit. useful for bug reports |
| `--help` | Show the options |

Only one copy runs per instance name. Starting a second one does nothing
(exit code 3).
