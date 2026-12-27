# Even More Indexes

A multi-source index manager for Geode's native mod browser. Add compatible index APIs, choose the active source, pin favourites, reorder priorities, and check connection health without replacing Geode's browser.

**Targets:** Geode 6.2.0 · Geometry Dash 2.2091 · Windows, Android, macOS and iOS

## Features

- Manage up to 32 Geode-compatible index API origins.
- Add, edit, remove, select, pin and reorder sources.
- Preserve the active source and original order when pinning/unpinning.
- Independently control custom indexes and unverified mods.
- Check API health, show connection status, inspect per-index HTTP status and response time, and configure timeout/visibility.
- Open manager help and mod settings in-game.
- Open the active API origin in the system browser or copy it directly to the clipboard.
- Export a portable clipboard backup containing sources, pin order, selected source, and filter toggles; restore by merging or replacing.
- Add Geode Official, Open Geode Index, and the EMI Example Index from built-in presets.
- Open the Index Tools dashboard for a live health summary and a shareable diagnostics report.
- Import a plain API origin or a portable single-index share string from the clipboard, with URL validation and duplicate checks; copy an individual source to share it.
- Sort by health state, pin/unpin the selected source, move it to the top of its priority group, enable the selected custom source, or disable custom routing without changing the saved list.
- Remove confirmed Offline/Invalid sources in one confirmed cleanup operation while preserving the active source when possible.
- Sort sources A–Z within pinned/unpinned groups, bulk-pin sources confirmed Online, clear all pins, or select Geode Official in one action.
- Bulk-edit multiple source names and API origins in one pass.
- Automatically add Open Geode Index when its companion mod is installed.

## Install

Download the platform-matching `.geode` artifact from [GitHub Actions](https://github.com/0ccularPixel/Even-More-Indexes/actions/workflows/build.yml), extract it, and install the package with Geode.

## Use

1. Open **Mods → Search Filters**.
2. Enable **Custom** and open its settings icon.
3. Add an index using its HTTPS API origin (for example, `https://index.example.com`).
4. Select the source with its checkbox. Pinning keeps it above unpinned sources; arrows adjust order within the same group.
5. Use **Unverified** independently when the selected index supports pending/unverified entries.

Enter the API origin only—not a GitHub repository URL, website path, or individual API route. The server must implement Geode's compatible API endpoints. The included [EMI Example Index](https://github.com/0ccularPixel/EMI-Example-Index) is a test service.

## Build from source

### Requirements

- Git
- [Geode CLI](https://geode-sdk.org/)
- [Geode SDK 6.2.0](https://github.com/geode-sdk/geode) (or let the CLI/action resolve the version from `mod.json`)
- CMake 3.21+ and a C++23-capable compiler/toolchain

### Windows (PowerShell)

```powershell
git clone https://github.com/0ccularPixel/Even-More-Indexes.git
cd Even-More-Indexes

# Point this terminal at your Geode SDK checkout
$env:GEODE_SDK = "C:\GeodeSDK"

# Configure and build for the current Geode CLI profile/platform
geode build
```

If your Geode CLI setup does not provide a build profile, configure CMake directly:

```powershell
cmake -S . -B build
cmake --build build --config RelWithDebInfo
```

The project uses CMake's `setup_geode_mod` and requires `GEODE_SDK` to point to the SDK directory. The resulting `.geode` package is produced by the Geode build setup (typically under the build/output directory, depending on the CLI/toolchain).

### Other platforms

Use a platform-appropriate Geode CLI profile and toolchain. The GitHub Actions workflow builds **Win64**, **Android64**, **MacOS**, and **iOS** packages automatically on pushes to `main`. Linux is not currently included as a supported Geode build target in this workflow.

### CI builds

The workflow is in `.github/workflows/build.yml`. To build manually on GitHub, open **Actions → Build Geode Mod → Run workflow**. Each successful platform job uploads its own installable `.geode` artifact.

## Compatibility notes

- Built for Geode 6.2.0 and Geometry Dash 2.2091.
- Index sources must expose the Geode-compatible API.
- Open Geode-specific logo and update-route adaptation is only applied when Open Geode Index is the active source.
- Health checks are lightweight requests to `/v1/mods?limit=1`; they are diagnostic, not a full validation of every endpoint.

## Links

- [Source code](https://github.com/0ccularPixel/Even-More-Indexes)
- [Issues](https://github.com/0ccularPixel/Even-More-Indexes/issues)
- [Example Index](https://github.com/0ccularPixel/EMI-Example-Index)
- [Build workflow](https://github.com/0ccularPixel/Even-More-Indexes/actions/workflows/build.yml)
