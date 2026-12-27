# Even More Indexes

Even More Indexes adds a multi-source index selector to Geode's native mod-browser Search Filters popup.

**Target:** Geode 6.2.0 · Geometry Dash 2.2091

## Current implementation

- Adds an Even More Indexes toggle and manager shortcut above Alt. Index in Search Filters.
- Keeps Even More Indexes and Alt. Index mutually exclusive, including repairing conflicting saved state on startup.
- Keeps Unverified Mods independent.
- Persists the source list, selected source, pin state, and filter toggles.
- Adds API-compatible index endpoint sources with a display name and list priority.
- Validates HTTPS API base URLs, normalizes trailing slashes, rejects duplicate endpoints, and limits display names.
- Supports editing individual sources, changing priority, pinning, selecting, and moving sources up or down.
- Includes a scrollable source manager and a bulk editor with separate Name and API URL fields for every source.
- Warns before discarding unsaved changes in the bulk editor and Add dialog.
- Caps the saved source list at 32 entries and sanitizes invalid/duplicate persisted endpoints on load.
- Refreshes the manager after row actions without stacking duplicate manager popups.

## Still required before release

- Verify source endpoint compatibility for list/search, mod details, versions, compatibility, logos, updates, and downloads. See [the API routing design](docs/INDEX_ADAPTERS.md).
- Test the Open Geode Index special handling for unverified mods and update checks against the current server implementation.
- Verify the filter-button placement across supported screen sizes and platforms.
- Run a real Geode 6.2.0 CMake build and fix any SDK/compiler diagnostics.
- Compile and test against the Geode 6.2.0 SDK on Windows and Android.

## Important compatibility note

Sources are HTTPS origins for servers that already implement the Geode-compatible API. Even More Indexes redirects Geode's native API requests to the selected origin, following Open Geode Index's request-interception approach. A GitHub repository URL is not a valid source.

## Build

Set `GEODE_SDK` to your Geode 6.2.0 SDK directory, then configure and build with CMake.
