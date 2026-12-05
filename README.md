# Lumen Dock

A lightweight glass dock for Windows 11, built natively with Direct2D and
DirectComposition.

> **Status: pre-alpha.** Lumen Dock is an early prototype. Expect rough edges,
> missing features and breaking changes between releases.

Lumen Dock is the first piece of a larger goal: a glass-style shell for Windows
(dock, launcher, quick settings and notifications) that looks great **without**
costing you CPU, GPU, memory or battery.

## Why another dock?

Glass-style mods for Windows already exist, but they tend to fall into one of
two camps: good-looking but heavy (continuous screen capture, web views, .NET
runtimes), or light but limited to a single piece of the shell. Lumen Dock aims
for both: a real refraction look and a tiny resource footprint.

## Design goals

| Goal | Target |
| --- | --- |
| CPU and GPU at idle | ~0% (nothing is drawn unless something changes) |
| Memory | under 25 MB working set |
| Screen capture | none; the glass is baked from your wallpaper |
| Windows internals | documented APIs only, no code injection into `explorer.exe` or `dwm.exe` |
| Games and fullscreen apps | the dock hides itself and stops rendering |
| Battery saver, reduced motion, transparency off | respected automatically |

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how the glass effect is
produced cheaply.

## Requirements

- Windows 11 (Windows 10 may work but is not tested)
- A GPU with Direct3D 11 support (falls back to software rendering otherwise)

## Getting started

Pre-built binaries will be published on the
[Releases](https://github.com/rajeeell/lumen-dock/releases) page once the first
version is tagged. Build instructions will be added together with the first
prototype.

## Documentation

- [Architecture](docs/ARCHITECTURE.md)
- [Roadmap](docs/ROADMAP.md)
- [Changelog](CHANGELOG.md)

## Contributing

Contributions are welcome. Please read [CONTRIBUTING.md](CONTRIBUTING.md) and
the [Code of Conduct](CODE_OF_CONDUCT.md) before opening an issue or pull
request. Security problems should be reported privately; see
[SECURITY.md](SECURITY.md).

## License

Lumen Dock is licensed under the [Apache License 2.0](LICENSE).

Lumen Dock is an independent project. It is not affiliated with, endorsed by or
sponsored by Microsoft or Apple. All trademarks belong to their respective
owners.
