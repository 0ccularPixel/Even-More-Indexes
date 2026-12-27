# Index source adapter design

## Why a GitHub repository URL is not an API endpoint

The Geode native browser calls the Geode server API, including `GET /v1/mods`, `GET /v1/mods/{id}`, and version/download metadata endpoints. The loader parses those responses into Geode's server metadata types. Replacing only the hostname with a GitHub repository URL cannot work: GitHub's repository-search response, a repository's `mod.json`, and its Releases API are different protocols.

The native request interceptor can change request URLs and headers, but it does not provide a response-body transformation hook. Therefore, a GitHub source cannot be made into a native Geode catalog merely by rewriting the URL.

## Supported source categories to implement

### 1. Geode API-compatible endpoint

A source that exposes the Geode v1 API can be routed by changing the API base host while retaining the native paths and query parameters. This preserves Geode's normal metadata, compatibility, details, update, and download flow. Before enabling it, validate the endpoint's `/mods` response and its detail, version, logo, and update routes.

### 2. GitHub repository catalog

A GitHub repository source (the current Name + Repo UI) is a catalog definition, not a Geode API endpoint. A future adapter must:
- discover repositories or a declared manifest from that repository;
- verify each candidate has a valid Geode `mod.json`;
- parse the declared mod ID, version, Geode compatibility, GD compatibility, links, and description;
- locate a release asset matching the current platform;
- expose the data to a custom browser, or use a separately hosted translation service that implements the Geode API contract.

The AVtherix Geode Mods Not on Geode project is a concrete example of this category: it uses GitHub repository search and GitHub Releases, not a Geode v1 API endpoint. It must not be passed off as an API-compatible index.

## Safety and compatibility requirements

- Never send a native Geode API request to an arbitrary GitHub repository URL.
- Treat repository metadata and release assets as untrusted input.
- Require a valid `.geode` release asset and platform compatibility before offering installation.
- Preserve Geode's native installation/update path where the server protocol supports it. Otherwise clearly label the flow as a separate GitHub release installation, including its restart requirement.
- Do not mark a source as supported until its adapter passes request/response fixtures for list, detail, version, update, and download behavior.