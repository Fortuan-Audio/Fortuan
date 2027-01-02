# Fortuan sign-in server

An account is never needed to use Fortuan. It is for later: settings, presets and shared pages.
Account and support fields are listed in [PRIVACY.md](../PRIVACY.md). No password is kept.

A Cloudflare Worker with a D1 database, on the free plan. `npm install && npm test` runs it on a local database;
`npm run dev` serves it. Ways in and mail services show up only when their keys are set, so it runs with none.

## One way in for everything
1. App: `POST /api/start {computer,country,version,system}` gives `id`, `wait`, a six-digit `number`, and `open`, the page for the browser.
2. Email: the mail has one button and, in its own strip under it, a six-digit code.
   Button: `GET /o/T` sends that computer's browser to `http://127.0.0.1:PORT/signin?t=T` (the app gave `port` at
   start and listens there). The app answers it and calls `POST /api/open {t}` with its wait key. Both keys must be of
   one sign-in, so a tricked press gives nobody else access, and a scanner opening the page changes nothing.
   Pressed on a phone or from another network, or with the app silent for a minute, `/o/T` shows a page that says
   to type the code instead (with a link to go on, except on a phone).
   Code (mail read elsewhere): typed in Fortuan (`POST /api/code {id, code}`) or the browser page. Five tries a
   sign-in, twenty a day an address.
   A service or a passkey: in the browser, then one press under the same number. A passkey is never required.
3. App: `GET /api/wait` with the wait key, about every 2 s while its window is open, gets the session key once.

A signed-in computer can let a new one in by its number (`POST /api/letin`), and add ways in (start with its key).
Also: `/api/me`, `/api/signout`, `/api/signout-all`, `DELETE /api/account`, `/api/ways`, `/api/health`.

## Website account and community

`/account` signs a browser in the same ways as the app (`src/web.js`). A browser is one more "computer" in the sessions table, kept 90 days in an HttpOnly cookie. Forms are accepted only from this address, and a sign-in started in a browser is finished only there.

The community (`src/community.js`) is a forum and shared music and sounds. Artist pages (`/community/artist/ID`) of members are public unless set to members only or hidden (account page). **Closed otherwise:** only the owner (`OWNER_EMAIL`) and addresses the owner invites on the account page can enter. The app uses the same things with its session key: `GET /api/community/rooms|posts?room=|post?id=|music|file/ID|preview/ID`, `POST /api/community/post|reply|share|report|block|remove`.

Server light: the sharer's browser draws the wave and cuts a 15 second preview (`src/waves.js`). Kept here: files up to 2 MB, previews up to 1 MB, 50 MB per account, `SHARE_TOTAL` bytes in all (5 GB if unset); bigger things are a link to the sharer's own cloud. `/community/send` passes a file straight from one member's browser to another's (`src/direct.js`, WebRTC, up to 500 MB): only the handshake is kept, 15 minutes. At a limit, sharing pauses; nothing is ever bought. Files lie in `FILES` (default: beside the database); without a file store (the Worker), sharing is off and the forum works.

## Users Page Draft

Target URL: `https://login.fortuan421.com/users`. Set `ORIGIN` to that HTTPS origin without a trailing slash and set
`OWNER_EMAIL` (one address or several with commas between; the code goes to each). The owner can use a code sent to those fixed addresses or a passkey already enrolled on the account with
that verified address. Native account keys and `OWNER_KEY` do not open Users. The passkey button shows only once one is saved; after a
code sign-in the Users page offers to save it. Owner activity has a separate browser
session. Set `CURRENT_VERSION` to the current released version (for example `1.873`) to show the Old version flag.

Signed-in apps can send the same three optional fields with their bearer key to `POST /api/presence` at most once per
24 hours. Old clients can omit them. Send uppercase two-letter country from the operating system's configured region,
Fortuan's numeric release version, and one of `macOS`, `Windows`, `Linux` or `Fortuan OS`. Omit unknown fields.
`GET /api/me` shows the saved news choice. `POST /api/news` accepts `{"news": true}` or `{"news": false}` with the same
key. The browser sign-in confirmation also offers the choice where an email is available. The Account client is
still in PR #1993. It needs to supply these fields and can use this API for its own news preference.

The opt-in native count calls `POST /api/daily-run` with `Content-Type: text/plain` and body `1`. The server uses
its UTC day. `DAILY_COUNT=1` enables the receiver after checking that request, edge and proxy logs cannot retain
the source address for that route. Worker observability is disabled in this draft. Leave the receiver off for
normal testing. Keep all test addresses under reserved test domains and use fake transports.

More on the design, law and PR overlap in [Users page notes](USERS-PAGE-NOTES.md).

## What keeps it working
- Amazon SES sends (main; paid per mail, `SES_DAY` caps a day, 1,000 unless set). Behind it, taking turns between two
  groups: Brevo, Mailjet, Resend, SMTP2GO, AhaSend (300 + 200 + 100 + 200 + 200 a day free, checked 30 Dec 2026; SMTP2GO and AhaSend 1,000 a month). Any of them may be left out. Set a service's keys only
  after a real test mail through it arrived in Gmail, Outlook and iCloud. Resend and Brevo stand behind Cloudflare, like this server. Error, full or
  5 s silent: the next. Limits are counted here.
- "Accepted" is not "arrived": with delivery reports set up, a mail not delivered in 30 s goes once more through the
  other group, a refused address is shown at once, and a service that is often late rests. "Send again" uses
  another service; after two mails the ways without mail stand first.
- Above 80 % of the day, mail goes only to addresses that already have an account, and OWNER_EMAIL is told.
- The three services, passkeys and letting in from another computer need no mail.
- A signed-in computer keeps its key for a year. Any server fault answers 503, never "signed out": the app
  must keep its key on anything but 401, and never make opening a song wait for this server.
- With `PASS_KEY` (an Ed25519 private key as JWK) the app gets a signed pass it can check by itself.
- A new computer on an account that has others: a mail with "sign it out".
- The same code runs on any machine with Node 22 and SQLite: `npm run node` (`src/sqlite.js`, `node.js`).
  Behind an HTTPS proxy that adds `X-Forwarded-For`; it counts 20 writes a minute for each caller. It listens on
  127.0.0.1 only (`HOST`, and `PROXY` for a proxy on another machine).
- Not built: copying accounts to a second server, a second address in the app, daily encrypted copies, a guard
  that tries a sign-in. A backup without a disk (Amazon Lambda) would need another store than SQLite.
  Until then, while Cloudflare is down, nobody new can sign in.

## Secrets (`wrangler secret put NAME`, on the Mac mini, never in a file or a chat)
`ORIGIN` (the server's own address), `PASS_KEY`, `MAIL_FROM`, `OWNER_EMAIL`, `OWNER_KEY`,
`RESEND_KEY`, `MAILJET_KEY`, `MAILJET_SECRET`, `SMTP2GO_KEY`, `BREVO_KEY`,
`SES_KEY_ID`, `SES_SECRET` (an IAM key that may only send), `SES_REGION` (eu-central-1 unless set), `SES_DAY`, `AHASEND_KEY`, `AHASEND_ACCOUNT`, `AHASEND_HOOK`, `HOOK_KEY`, `RESEND_HOOK`, `MAIL_FROM2` (optional second sender, Mailjet and SMTP2GO),
`GOOGLE_ID`, `GOOGLE_SECRET`, `MICROSOFT_ID`, `MICROSOFT_SECRET`, `DISCORD_ID`, `DISCORD_SECRET`.
Apple: `APPLE_ID` (the Services ID), `APPLE_TEAM`, `APPLE_KEY_ID`, `APPLE_KEY` (the .p8 key, line breaks as `\n`). It needs
the paid Apple Developer Program, and the sender of the sign-in mail registered there, or mail to hidden addresses is dropped.
Return address to register with each service: `ORIGIN/auth/google/back` (same for the others).

## Delivery reports (webhooks), set up at each service
Amazon: an SNS topic for Delivery, Bounce and Reject, subscribed over HTTPS to `ORIGIN/hook/ses/KEY`
(confirmed by the server itself).
Resend: `ORIGIN/hook/resend`, events delivered, bounced, failed; put its signing secret in `RESEND_HOOK`.
AhaSend: `ORIGIN/hook/ahasend`, delivered, bounced, failed; its signing secret in `AHASEND_HOOK`.
The others do not sign, so their address holds `HOOK_KEY` (32 random characters):
`ORIGIN/hook/mailjet/KEY` (sent, bounce, blocked; grouped is fine), `ORIGIN/hook/smtp2go/KEY` (delivered, bounce,
reject; JSON), `ORIGIN/hook/brevo/KEY` (delivered, hard bounce, blocked, invalid email).

Not built: the guard that signs in with real test mailboxes through each service and reads them back. It runs
outside Cloudflare, needs the server online, and must warn by something else than these mail services.

## Real-send test
`node tools/mailtest.mjs you@example.com` sends one real mail through each service that has keys in `.dev.vars`;
add `--takeover` to break the earlier services on purpose and see each backup take over.

## Before it goes online
Set ORIGIN (passkeys are tied to it). SPF, DKIM and DMARC for each mail service before the first mail.
Review PRIVACY.md against the chosen host and processors. Verify each way in on a test environment.
