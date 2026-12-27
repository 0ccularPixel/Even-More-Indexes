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
- **Info** — view the connection-status legend and control guide.
- **Edit** — change an index's name, API origin or priority.
- **Delete** — remove an index after confirmation.

The **Unverified** toggle is independent of the Custom toggle. It only has an effect when the selected index supports unverified or pending mods.

## Connection indicators

- **Online** — the API responded successfully and returned at least one mod.
- **Partial** — the API is reachable, but returned no mods or reported an error.
- **Offline** — no HTTP response was received.
- **Invalid** — the response was not a recognised Geode-compatible API response.
- **Paused** — health checks are disabled in the mod settings.

## Important

Add the index's HTTPS API origin, such as `https://index.example.com`. Do not enter a GitHub repository URL, website page, or API route. The server must implement the Geode-compatible API.

Even More Indexes targets Geode 6.2.0 and Geometry Dash 2.2091.
