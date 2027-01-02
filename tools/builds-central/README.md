# Builds Central

Ilja's page for every build: <https://claude.ai/artifact/UV4VJ5iUjzrXCRZZWz9GQP> (pinned). Its source is `page/`; the
pictures it offers are `docs/store/*.jpg` at 960 px wide, published as `pics/`. Declare `db`, `assets` and `mcp`
(`host:ai-lanes`, `live_status`) when publishing it, and keep the Update bar.

Builds publish by themselves. The page only says what the download page shows.

At every release run, Claude (before publishing or checking):

1. Read the page's `sheets` collection. A sheet whose `savedAt` differs from its `applied` is waiting.
2. For each: `python3 tools/native-app/release_sheet.py save --version 1.873 --sheet doc.json [--file ID=picture]`
   (own pictures: read the asset by its id), commit `docs/releases/`, merge, then set the sheet's `applied` to that
   `savedAt`. For the version not built yet, also carry changed lines into `native/app/res/update-notes.txt`.
3. Set `builds/v1-873` to what is really out (`state.mac|win|linux`: `out` or `waiting`, `checked`: now). A new version
   gets its own record with `version`, `lines` and `state`.

The GitLab publish jobs run `release_sheet.py apply` after publishing, which puts each sheet on its release.
