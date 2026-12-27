# Even More Indexes

A multi-source index manager for Geode's native mod browser. Add compatible index APIs, choose the active source, pin favourites, reorder priorities, and check connection health without replacing Geode's browser.

**Targets:** Geode 6.2.0 · Geometry Dash 2.2091 · Windows, Android, macOS and iOS

## Features

- Ships with Geode Official and Open Geode Index built in.
- Geode Official is selected on first launch; the last selected index is remembered.
- Select another index to route the browser through it, or force Geode Official in mod settings.
- Add, edit, delete, pin and reorder up to 32 index sources.
- Check API health and view compact connection indicators.
- Import and export complete JSON backups through the platform file picker, preserving indexes, selection, pin order and supported EMI settings.
- Cache each index website's ICO favicon as a PNG for its row icon.
- Optional Mods-layer quick-access button with automatic browser refresh on exit.
- Compact Tools tabs for Sharing, Order and Health; Developer tools appear when Developer Mode is enabled.
- Configurable index icons and deletion confirmations.
- Independently filter unverified mods.
## Install

Download the universal `.geode` package from [GitHub Actions](https://github.com/0ccularPixel/Even-More-Indexes/actions/workflows/build.yml), extract it, and install it with Geode.

## Use

1. Open **Mods → Search Filters** and open the EMI manager.
2. Geode Official and Open Geode Index are already included.
3. Select a row to switch the active index. Your selection is remembered.
4. Add another index using its HTTPS API origin (for example, `https://index.example.com`).
5. Use **Unverified** independently when the selected index supports pending entries.

Enter the API origin only—not a GitHub repository URL, website path, or individual API route. The server must implement Geode's compatible API endpoints. 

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

The workflow is in `.github/workflows/build.yml`. To build manually on GitHub, open **Actions → Build Geode Mod → Run workflow**. The workflow combines Windows, Android, macOS and iOS slices into one universal `.geode` package.

## Compatibility notes

- Built for Geode 6.2.0 and Geometry Dash 2.2091.
- Index sources must expose the Geode-compatible API.
- Open Geode-specific logo and update-route adaptation is only applied when Open Geode Index is the active source.
- Health checks are lightweight requests to `/v1/mods?limit=1`; they are diagnostic, not a full validation of every endpoint.

## Links

- [Source code](https://github.com/0ccularPixel/Even-More-Indexes)
- [Issues](https://github.com/0ccularPixel/Even-More-Indexes/issues)
- [Build workflow](https://github.com/0ccularPixel/Even-More-Indexes/actions/workflows/build.yml)
