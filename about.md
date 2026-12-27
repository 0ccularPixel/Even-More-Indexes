# Even More Indexes

Manage multiple Geode-compatible mod indexes from the native browser.

## Getting started

- Geode Official and Open Geode Index ship with EMI.
- Geode Official is selected on first launch.
- Select a row to switch indexes; EMI remembers your last selection.
- Use **Always Use Geode Official** in mod settings to keep browsing Geode while checking other sources.

## Manager controls

- **Add** — add an API origin.
- **Import / Export** — open a file picker to import or save a JSON backup of your indexes, selected source, pin order and supported settings.
- **Refresh** — reload the browser and check source health.
- **Settings** — configure health checks, status labels, official routing, optional quick access, index icons and deletion confirmations.
- **Info** — view the short health-colour legend and basic usage.
- **Tools** — switch between Sharing, Order and Health tabs. JSON file actions are available in Sharing.
- **Edit / Delete** — change or remove one source.

Enable **Mods Quick Access** in settings to add a separate EMI entry above Reload in the Mods layer. Closing that manager refreshes the browser automatically.

Enable **Developer Mode** to reveal the Developer tools tab with connection diagnostics.

Index website favicons are fetched as ICO files, converted to cached PNGs, and displayed beside their sources. Disable **Show Index Icons** to hide them.

## Connection indicators

- **Online** — API responded and contains mods.
- **Partial** — reachable, but empty or reporting an API error.
- **Offline** — no HTTP response.
- **Invalid** — incompatible API response.
- **Paused** — health checks are disabled.

Enter an HTTPS API origin, such as `https://index.example.com`, not a website or repository URL.

Built for Geode 6.2.0 and Geometry Dash 2.2091.
