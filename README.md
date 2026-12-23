# Lumen Glass

Liquid-glass style transparency for the whole Windows 11 desktop: the taskbar,
the Start menu, system flyouts and File Explorer.

> **Status: preview.** The taskbar, Start menu, quick settings, the
> notification center, Alt+Tab, Task View, the shell's menus, jump lists,
> window previews and the volume and brightness bar have glass: frosted and
> tinted, following light and dark mode, with edge refraction drawn in the
> compositor. The emoji panel can have it too. File Explorer has
> Windows' own acrylic behind its tabs and address bar. Its menus and other
> apps are not covered; see the [roadmap](docs/ROADMAP.md).

<p align="center">
  <img src="docs/images/start.png" width="560" alt="The Start menu as glass: the coloured shapes behind it show through, blurred and bent along its edge">
</p>

## Try it

1. Download `LumenGlass-<version>-Setup.exe` from the
   [Releases page](https://github.com/rajeeell/lumen-glass/releases) and run
   it. It is not code-signed yet, so Windows may say it is from an unknown
   publisher: choose **More info**, then **Run anyway**.
2. The shell turns to glass and the settings open: switches for each part of
   the shell, sliders for blur, tint and refraction, and **Start with
   Windows**. Changes show at once. To open them again, choose **Lumen
   Glass** in the Start menu, or click its icon near the clock (it may be
   behind the `^` arrow).

   <img src="docs/images/settings.png" width="380" alt="The settings window: switches for the taskbar, Start, quick settings, File Explorer and the emoji panel, and sliders for blur, tint and refraction">

3. To turn it off, right-click that icon and choose **Quit**. The taskbar
   goes back to exactly how Windows draws it.

To update, run the new version's installer. To remove it, use **Settings >
Apps > Installed apps**. Both restart the taskbar and close open File
Explorer windows, because the shell has to let go of Lumen Glass's files.

It installs for you alone, without administrator rights. Only refraction
needs them: Windows asks once per version, to set up the task that runs it
([why](docs/DWM.md#how-lumen-glass-starts-the-host)); set `Refraction` to 0
to do without. Prefer no installer? The zip on the same page holds the whole
program: extract it and run `lumen-glass.exe`. You can also
[build it yourself](docs/BUILDING.md).

## What it does

Lumen Glass replaces Windows' flat backgrounds with glass that blurs and
**bends** what is behind it.

| Surface | How |
| --- | --- |
| Taskbar, Start menu, quick settings, notification center, Alt+Tab, Task View, the shell's menus, jump lists, window previews, the volume and brightness bar | A module in the shell's own processes that puts glass under their content |
| Emoji panel and clipboard history (off by default) | The same module, loaded into the process that also runs the touch keyboard, only once you turn it on |
| Edge refraction on the shell | A lens inside the Windows compositor (`dwm.exe`) that bends the backdrop along the glass's edge |
| File Explorer (tabs and address bar) | Windows' own acrylic, asked for from outside: frostier than the rest, no refraction, and grey while another window is active |

**What it can't do:** most apps paint their own title bars and backgrounds
over anything behind them, so app windows other than File Explorer stay as
they are. No tool can change how an app draws its own content.

## Design goals

| Goal | Target |
| --- | --- |
| CPU and GPU at idle | ~0%: nothing is redrawn unless something on screen changes |
| Memory | under 25 MB for Lumen Glass's own process |
| Animations | paced to the display's refresh rate, then back to idle |
| Leaks | none: memory and handle counts stay flat in long soak tests |
| Safety | if anything looks wrong (unknown Windows build, missing symbols), Lumen Glass unhooks itself and Windows looks as it did before |
| Battery saver, transparency effects off | the glass turns off, and comes back by itself |

## Requirements

- Windows 11
- For refraction: administrator rights once, to set up the task that loads
  the lens into `dwm.exe`. The rest of the glass needs none.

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
