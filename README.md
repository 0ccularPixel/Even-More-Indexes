# Even More Indexes

Even More Indexes adds a multi-source index selector to Geode's native mod-browser Search Filters popup.

**Target:** Geode 6.2.0 · Geometry Dash 2.2091

## Current implementation

- Adds an Even More Indexes toggle and manager shortcut above Alt. Index in Search Filters.
- Keeps Even More Indexes and Alt. Index mutually exclusive, including repairing conflicting saved state on startup.
- Keeps Unverified Mods independent.
- Persists the source list, selected source, pin state, and filter toggles.
- Adds API-compatible index endpoint sources with a display name and list priority.
- Validates HTTPS API base URLs, including hostname labels and optional ports; rejects credentials, paths, query strings, fragments, malformed ports, and duplicate endpoints.
- Parses numeric priorities without C++ exceptions for Android/cross-platform compatibility.
- Builds Windows x64, Android arm64, macOS, and iOS packages through GitHub Actions using the Geode build action.
- Supports editing individual sources, changing priority, pinning, selecting, and moving sources up or down.
- Includes a scrollable source manager and a bulk editor with separate Name and API URL fields for every source.
- Warns before discarding unsaved changes in the bulk editor and Add dialog.
- Caps the saved source list at 32 entries and sanitizes invalid/duplicate persisted endpoints on load.
- Refreshes the manager after row actions without stacking duplicate manager popups.

**Linux:** Geode's official mod build action currently does not expose a Linux target, so this project cannot produce a native Linux `.geode` build through the supported toolchain. Linux users may still run Geometry Dash through compatibility layers, but that is not the same as a supported Linux Geode target.\n\n## Still required before release

- Verify source endpoint compatibility for list/search, mod details, versions, compatibility, logos, updates, and downloads. See [the API routing design](docs/INDEX_ADAPTERS.md).
- Test the Open Geode Index special handling for unverified mods and update checks against the current server implementation.
- Verify the filter-button placement across supported screen sizes and platforms.
- Review the first GitHub Actions build results and fix any SDK/compiler diagnostics.
- Install the generated Windows and Android packages in real Geode 6.2.0 environments and test the complete browser/install flow.

## Example test index

The companion [EMI Example Index](https://github.com/0ccularPixel/EMI-Example-Index) contains test entries for RDR Port and Quotes. It is a separate API service project; add its deployed HTTPS Worker URL to the source manager, not the GitHub repository URL.

## Important compatibility note

Sources are HTTPS origins for servers that already implement the Geode-compatible API. Even More Indexes redirects Geode's native API requests to the selected origin, following Open Geode Index's request-interception approach. A GitHub repository URL is not a valid source. The built-in Open Geode logo adapter is only applied when Open Geode Index is the active endpoint; custom endpoints retain their native logo routes.

## Install a CI build

After a successful run of [Build Geode Mod](https://github.com/0ccularPixel/Even-More-Indexes/actions/workflows/build.yml), open the run's **Artifacts** section and download the matching `Even-More-Indexes-*` artifact for Windows (`Win64`), Android (`Android64`), macOS (`MacOS`), or iOS (`iOS`). Extract the ZIP and install the included `.geode` file with Geode.

The installable `.geode` contains the compiled mod, its runtime metadata, and any packaged resources. It does not contain the GitHub repository's source code, documentation, or build configuration.

## Build

Set `GEODE_SDK` to your Geode 6.2.0 SDK directory, then configure and build with CMake.
