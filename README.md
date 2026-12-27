# Even More Indexes

Even More Indexes extends Geode's native mod browser filters with a manager for multiple selectable index sources.

## Planned features

- Manage multiple custom index sources from Search Filters.
- Add a source using a display name and GitHub repository URL.
- Edit, reorder, pin, and select sources.
- Keep index sources mutually exclusive.
- Keep Unverified Mods as an independent filter.
- Route Geode's native mod API requests through the selected source.

## Compatibility

Geode 6.1.0 / Geometry Dash 2.2091.

A GitHub repository must contain a supported Geode index API or catalog format. A plain source-code repository is not automatically a compatible index. Sources are validated before they are activated.

## Build

Set `GEODE_SDK` to your Geode SDK directory, then configure and build with CMake.
