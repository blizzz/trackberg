# Trackberg

A Kirigami dashboard for GitHub issue and pull request statistics across buckets of repositories.

## Build

```sh
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build
./build/bin/trackberg
```

Requires Qt 6, KF6 (Kirigami, I18n, QuickCharts), Kirigami Addons, QCoro6 and QtKeychain.

## Usage

1. Open Settings, paste a GitHub personal access token (read-only access to public repositories is enough). It is stored in the system keychain.
2. Add a bucket and its repositories (`owner/name`).
3. Optionally add views to filter out authors, bots or labels.

Data is cached in `~/.local/share/trackberg/trackberg.sqlite`. The first sync fetches the full history and resumes where it stopped if interrupted; later syncs only fetch items updated since the previous run.

## Known limits

- Label filters use the labels an item has now, not at the time of the event.
- Time to first review only looks at the first 20 reviews of a pull request, ignoring the author's own and bot reviews.
