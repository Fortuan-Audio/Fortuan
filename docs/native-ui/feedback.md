# Feedback from inside the app

Ilja, 27 December 2026: people should be able to press something and give feedback, with "the least amount of work and the
least amount of clicks". So it happens in the app and not on the web page: one press, write, Cmd/Ctrl + Enter.

**Where:** the speech bubble beside ? in the top bar (`top.feedback`, off the bar as it comes since 1.874: right-click the Fortuan button, Show again), the ? menu, Help > Send
Feedback…, the command palette (`help.feedback`, `help.report`), and "Report an answer…" in the assistant's menu
(`assistant.report`).

**Code:** `native/app/feedback/` (feedback.cpp: what is sent and read; window.cpp: the window), `core/ui/text_area.*` (the text
field of several lines, for any window). Test: `fortuan_native_feedback_test`.

**Wish list:** a button in the window, also after the thank-you, opens the public list (`<server>/wishes`) in the browser.

**Rules**
- Nothing goes out before Send, not even a look for new questions. Those are read after a send and kept in the setting
  `feedback.page`; until then the app uses `feedback/public/questions.json`, which is compiled in.
- It talks to the feedback page's server (`feedback/src/worker.js`): POST and DELETE `/api/answers`, GET `/api/page`. The address
  is `feedback::server`. `src` is `app`, or `app-assistant` for an answer of the assistant.
- Version and system are shown on the tick that sends them. Songs are never sent. PRIVACY.md says the same: change both.
- The words are kept (`feedback.draft`) until they have arrived: closing the window, a restart or no connection lose nothing.
- The topic is picked by what is open (note editor, Mixer, Live); one click changes it. The plus adds a topic of one's own (Ilja,
  28 December 2026), sent as `own:<name>`; the last three stay. Topic names are one or two short words.
- After the thank-you comes one statement at a time, at most three, never one that was answered before.

**Screenshot** (Ilja, 28 December 2026: a button "Screenshot"; then: the box "like the marquee tool or like a transformer",
with handles, "draw it, then resize it, and then you press take a screenshot on a button"; `feedback/screenshot.*`). The window
steps aside, Fortuan stands still and dim, the drawn box stays bright with the marquee's walking line and eight handles; a drag
inside moves it. "Take screenshot" under the box (or Enter, or a double click in it) takes it, without a box the whole window;
Escape or Cancel none. The picture is made from what Fortuan has drawn itself (`Window::photo()`), so no right to record the
screen is needed; other programs and the windows of plug-ins are not in it. It is only in memory, is sent after the words
(PUT `/api/answers/<id>/picture`, JPEG, at most 1600 pixels wide and 480 KB), and a picture without words can be sent too.

The start after a crash is in the same folder: [crash-reports.md](crash-reports.md).
