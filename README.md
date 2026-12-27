# Even More Indexes

Even More Indexes adds a multi-source index selector to Geode's native mod-browser Search Filters popup.

**Target:** Geode 6.2.0 · Geometry Dash 2.2091

## Current implementation

- Adds an Even More Indexes toggle and manager shortcut above Alt. Index in Search Filters.
- Keeps Even More Indexes and Alt. Index mutually exclusive, including repairing conflicting saved state on startup.
- Keeps Unverified Mods independent.
- Persists the source list, selected source, pin state, and filter toggles.
- Adds GitHub repository sources with a display name and list priority.
- Validates repository URLs, normalizes trailing slashes and `.git` suffixes, rejects duplicate repositories, and limits display names.
- Supports editing individual sources, changing priority, pinning, selecting, and moving sources up or down.
- Includes a scrollable source manager and a bulk editor with separate Name and Repo fields for every source.
- Warns before discarding unsaved changes in both the bulk editor and the single-source Add/Edit dialog.
- Caps the saved source list at 32 entries and sanitizes invalid/duplicate persisted repositories on load.
- Refreshes the manager after row actions without stacking duplicate manager popups.

## Still required before release

- Implement the requested bulk edit screen (two fields per source) and unsaved-changes confirmation.
- Make long source lists navigable with a scrollable manager.
- Implement source-format adapters. The native browser consumes Geode's v1 API schema; GitHub repository search and Releases are a different protocol. See [the adapter design](docs/INDEX_ADAPTERS.md).
- Preserve Geode's native mod detail, compatibility, download, and update flow when a source adapter is active.
- Verify the filter-button placement across supported screen sizes and platforms.
- Run a real Geode 6.2.0 CMake build and fix any SDK/compiler diagnostics.
- Compile and test against the Geode 6.2.0 SDK on Windows and Android.

## Important compatibility note

This project deliberately does not rewrite Geode API requests to arbitrary GitHub URLs. That would send native Geode API requests to endpoints that do not implement Geode's catalog schema and could break browsing or installation. The source adapters must be implemented and validated before custom sources are activated for native catalog requests.

## Build

Set `GEODE_SDK` to your Geode 6.2.0 SDK directory, then configure and build with CMake.
