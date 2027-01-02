# fortuan421.com and its builder

- `src/render.cjs`: the whole page from one state (`content.json`, `site`). The builder and the real site use this same file.
- `src/downloads.js`: which version each file really is (same sha256 = same version, whatever the release is called), the Microsoft Store, Snap and what is new.
- `src/worker.js`, `wrangler.jsonc`: Cloudflare, free plan. Looks for new versions every 20 minutes. `/get/<key>` are download links that never change. fortuanaudio.com leads to fortuan421.com.
- `builder/`: the page "Website Builder" on claude.ai. `node builder/build.mjs` writes `builder/out/`, publish that folder. Ilja's choices are in its database: `site/current`, `versions/`, `answers/`, `rounds/`, `requests/`. After going online write `live/state` `{at, S, url}`.
- `check.mjs`: Windows, Mac, Linux and Fortuan OS are in the download section and each download answers. wrangler runs it before every publish and stops when it fails.
- `crop.py`: cuts the pictures from the store pictures.

Put online, only after Ilja's yes (a document in `requests/` with the exact version, or their message):
1. Copy `S` of that request into `site` of `content.json`, run `npm run downloads`.
2. `npm test`, then `npx wrangler deploy` where wrangler is signed in (the same account as `feedback/`).
3. Open both addresses, try each `/get/` link, check that the mail records (MX) are still there.
4. Write `live/state`.

Try it here: `npm run preview -- 8421`.
