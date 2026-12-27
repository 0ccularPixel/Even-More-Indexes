# Even More Indexes

Even More Indexes extends Geode's native mod browser filters with a manager for multiple selectable index sources.

## Current implementation

- Geode 6.2.0 / Geometry Dash 2.2091 target.
- Persistent index-source list.
- Single-selection index state.
- Add and edit dialogs with name, GitHub repository URL, and priority fields.
- Reordering and pin toggles.
- Independent Unverified Mods state.
- Mutual exclusion between Alt. Index and Even More Indexes.

## In progress

- Scrollable index list and the final edit-mode / unsaved-changes confirmation flow.
- Repository validation and catalog adapters.
- Routing the selected catalog through Geode's native mod API and installation flow.
- Build and runtime verification against the Geode 6.2.0 SDK.

A GitHub repository URL is not itself a Geode index API. Each source must be identified and adapted to a supported catalog format before it can safely serve native Geode mod requests.

## Build

Set `GEODE_SDK` to your Geode 6.2.0 SDK directory, then configure and build with CMake.
