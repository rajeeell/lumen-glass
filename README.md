# Lumen Glass

Liquid-glass style transparency for the whole Windows 11 desktop: the taskbar,
the Start menu, system flyouts and app windows.

> **Status: preview.** The taskbar, Start menu, quick settings and
> notification center have glass: frosted, tinted and lit at the edge,
> following light and dark mode. Edge refraction, context menus and app
> windows are still being built; see the [roadmap](docs/ROADMAP.md).

## Try it

1. Get a build: a release from the
   [Releases page](https://github.com/rajeeell/lumen-glass/releases) once
   there is one, or the *Artifacts* of any
   [CI run](https://github.com/rajeeell/lumen-glass/actions/workflows/ci.yml),
   or [build it yourself](docs/BUILDING.md).
2. Keep `lumen-glass.exe` and `lumen-explorer.dll` together in one folder and
   run `lumen-glass.exe`. A tray icon appears and the taskbar and Start
   menu turn to glass. Click the tray icon (or run `lumen-glass.exe` again)
   to open the settings: switches for each part of the shell, sliders for
   blur, tint, edge light and refraction, and **Start with Windows**.
   Changes show at once.
3. Right-click the tray icon and choose **Quit** to turn it off. The taskbar
   goes back to exactly how Windows draws it.

No installer and no administrator rights are needed. The program is not
code-signed yet, so Windows SmartScreen may warn about an unknown publisher.

## What it does

Lumen Glass replaces Windows' flat backgrounds with glass that blurs and
**bends** what is behind it, with a bright rim where light catches the edge.

| Surface | How |
| --- | --- |
| App windows (title bars, frames, and apps that use Mica or Acrylic) | A glass renderer inside the Windows compositor (`dwm.exe`) |
| Taskbar, Start menu, quick settings, notification center, context menus | A module in the shell's own processes that puts glass under their content (working today on all but context menus) |

**What it can't do:** most apps paint their own solid backgrounds, so on app
windows the glass shows in the title bar and frame, not across the whole app.
No tool can change how an app draws its own content.

## Design goals

| Goal | Target |
| --- | --- |
| CPU and GPU at idle | ~0%: nothing is redrawn unless something on screen changes |
| Memory | under 25 MB for Lumen Glass's own process |
| Animations | paced to the display's refresh rate, then back to idle |
| Leaks | none: memory and handle counts stay flat in long soak tests |
| Safety | if anything looks wrong (unknown Windows build, missing symbols), Lumen Glass unhooks itself and Windows looks as it did before |
| Games and fullscreen apps | the effect steps aside |
| Battery saver, reduced motion, transparency off | respected automatically |

## Requirements

- Windows 11
- For the glass renderer, when it arrives: administrator rights, to load it
  into `dwm.exe`. The taskbar glass needs none.

> **Heads-up:** Lumen Glass modifies running Windows processes. Windows updates
> can change their internals; Lumen Glass checks the build before hooking and
> disables itself on builds it does not know.

## Documentation

- [Building](docs/BUILDING.md)
- [Configuration](docs/CONFIGURATION.md)
- [Testing](docs/TESTING.md)
- [Explorer module](docs/EXPLORER.md)
- [Shell surfaces](docs/SURFACES.md)
- [Releasing](docs/RELEASING.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Roadmap](docs/ROADMAP.md)
- [Changelog](CHANGELOG.md)

## Contributing

Contributions are welcome. Please read [CONTRIBUTING.md](CONTRIBUTING.md) and
the [Code of Conduct](CODE_OF_CONDUCT.md) before opening an issue or pull
request. Report security problems privately; see [SECURITY.md](SECURITY.md).

## License

Lumen Glass is licensed under the [Apache License 2.0](LICENSE).

Lumen Glass is an independent project. It is not affiliated with, endorsed by
or sponsored by Microsoft or Apple. All trademarks belong to their respective
owners.
