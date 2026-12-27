# Even More Indexes

Even More Indexes lets you manage and switch between multiple Geode-compatible mod indexes from Geode's built-in mod browser.

## Getting started

1. Open **Mods → Search Filters**.
2. Enable **Custom**, then tap the small settings icon beside it.
3. Add an index with a display name and its HTTPS API origin.
4. Tick the checkbox beside an index to make it active.
5. Use the pin button to keep an index at the top, and the arrows to change its priority.

## Manager controls

- **Add** — add another index.
- **Refresh** — reload the list and check each index's connection.
- **Settings** — configure health checks, status labels and request timeout.
- **Info** — view the connection-status legend, inspect selected-index HTTP/latency diagnostics, open/copy the active API URL, export/restore backups, and add built-in index presets.
- **Tools** — open the health dashboard, copy a diagnostic report or an individual source, clean up confirmed Offline/Invalid sources, import an API origin or shared source from the clipboard, open the active API, add the EMI Example Index or Open Geode Index, sort alphabetically or by health, pin/unpin the selected source, pin all confirmed-online sources, move the selected source to the top of its group, enable the selected custom source, disable custom routing, clear all pins, or select Geode Official.
- **Bulk Edit** — edit the names and API origins of multiple sources together.
- **Edit** — change an index's name, API origin or priority.
- **Delete** — remove an index after confirmation.

The **Unverified** toggle is independent of the Custom toggle. It only has an effect when the selected index supports unverified or pending mods.

## Backups and presets

Open **Info** to copy the active API URL, export a portable backup to the clipboard, or restore a backup. Restore validates the backup before showing a choice: **Merge** adds missing sources without changing the current active source, while **Replace** restores the saved source list, pin order, selected source, and EMI filter toggles. Backups use a versioned plain-text format, so they can be stored in a text file or transferred between devices.

The Info panel provides one-tap presets for **Geode Official** and **Open Geode Index**. The Tools panel adds **EMI Example Index** as a quick preset. The **Bulk Edit** icon beside Add opens a multi-source editor for changing several names and API origins together.

## Connection indicators

- **Online** — the API responded successfully and returned at least one mod.
- **Partial** — the API is reachable, but returned no mods or reported an error.
- **Offline** — no HTTP response was received.
- **Invalid** — the response was not a recognised Geode-compatible API response.
- **Paused** — health checks are disabled in the mod settings.

## Important

Add the index's HTTPS API origin, such as `https://index.example.com`. Do not enter a GitHub repository URL, website page, or API route. The server must implement the Geode-compatible API.

Even More Indexes targets Geode 6.2.0 and Geometry Dash 2.2091.
