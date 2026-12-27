# Index source architecture

## Source model

An Even More Indexes source is an HTTPS base URL for a server that implements the Geode-compatible index API. It is not a GitHub repository, a GitHub Releases feed, or a project to crawl for mods.

The Geode loader makes native requests to `https://api.geode-sdk.org`, including `/v1/mods`, mod detail/version routes, logos, and update checks. Open Geode Index follows this model by intercepting those requests and redirecting the API host to its own service (`open-geode.ir`) while retaining Geode's expected API paths and response schema.

## Request routing

- If Even More Indexes is enabled, rewrite the Geode API origin to the selected source's configured HTTPS origin.
- If Alt. Index is enabled instead, rewrite the origin to Open Geode Index (`https://open-geode.ir`).
- If neither is enabled, leave requests untouched so Geode uses its official index.
- Unverified Mods remains an independent request filter. It must not select or override the index host.
- Keep the original request URL in `X-Upstream-Url` for compatibility with index proxy implementations.

## Endpoint requirements

Each configured source must implement the Geode API contract for list/search, mod details, versions, compatibility, logos, update checks, and downloadable assets. The response payloads must remain compatible with the Geode loader's native parsers. The endpoint must serve HTTPS and the API paths at its origin root.

## Open Geode Index behavior

The Open Geode Index implementation intercepts `WebRequestInterceptEvent`, adds `X-Upstream-Url`, redirects `api.geode-sdk.org` to `open-geode.ir`, and preserves the native `/v1/...` request paths. It also has special handling for pending/unverified mods and its update/logo endpoints. Even More Indexes generalizes the host selection so users can choose among compatible endpoints.

## Safety and validation

- Never accept arbitrary GitHub repository URLs as index endpoints.
- Validate HTTPS origin-only URLs before saving them; do not allow credentials, paths, query strings, or fragments.
- Do not claim an endpoint is compatible merely because it responds over HTTPS.
- Validate list, detail, version, logo, update, and download behavior against fixtures before considering a source production-ready.
- Preserve Geode's native mod details and installation/update flow by keeping the server response schema compatible.

## Open Geode Index compatibility adapter

Open Geode Index's pending/unverified logo route is not identical to the standard Geode API route. When Unverified Mods is enabled and Open Geode Index is the active endpoint (either selected in Even More Indexes or enabled through Alt. Index), the client rewrites the native mod-logo request to:

`/mod.logo.php?id={mod-id}`

That special case must not be applied to arbitrary API-compatible endpoints. Custom endpoints keep their native `/v1/mods/{id}/logo` request path.

The pending status query and version-specific `latest` substitution are applied before the API host is redirected. The original URL is preserved in `X-Upstream-Url` so the index can retain the upstream request context.

## Test-index requirements

A test source must be a running HTTPS service, not just a GitHub repository containing `.geode` files. It must implement the Geode server API response schema and serve compatible mod metadata, version metadata, logos, and package downloads. The companion test-index project will provide a reproducible deployment and upload workflow once its repository exists.
