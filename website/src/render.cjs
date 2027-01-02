/* The website of Fortuan: one function that turns choices + texts + the newest downloads into the page.
   The builder (../builder) and the real site (../build.mjs) both use exactly this file, so what Ilja sees is what goes online.
   Codes never change their meaning. Every value that comes from outside is escaped with esc(). */
'use strict';
(function (root) {
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => '&#' + c.charCodeAt(0) + ';');
const WAVE = 'M176.5 512.0L178.8 507.3L181.1 502.6L183.4 497.9L185.7 493.2L188.0 488.5L190.3 483.9L192.6 479.4L194.9 474.9L197.2 470.4L199.5 466.0L201.8 461.7L204.1 457.4L206.3 453.3L208.6 449.2L210.9 445.2L213.2 441.3L215.5 437.6L217.8 433.9L220.1 430.4L222.4 427.0L224.7 423.7L227.0 420.6L229.3 417.6L231.6 414.7L233.9 412.0L236.2 409.5L238.5 407.1L240.8 404.9L243.1 402.8L245.4 400.9L247.7 399.2L250.0 397.7L252.3 396.3L254.6 395.1L256.9 394.1L259.1 393.3L261.4 392.6L263.7 392.2L266.0 391.9L268.3 391.8L270.6 391.9L272.9 392.2L275.2 392.6L277.5 393.3L279.8 394.1L282.1 395.1L284.4 396.3L286.7 397.7L289.0 399.2L291.3 400.9L293.6 402.8L295.9 404.9L298.2 407.1L300.5 409.5L302.8 412.0L305.1 414.7L307.4 417.6L309.7 420.6L312.0 423.7L314.2 427.0L316.5 430.4L318.8 433.9L321.1 437.6L323.4 441.3L325.7 445.2L328.0 449.2L330.3 453.3L332.6 457.4L334.9 461.7L337.2 466.0L339.5 470.4L341.8 474.9L344.1 479.4L346.4 483.9L348.7 488.5L351.0 493.2L353.3 497.9L355.6 502.6L357.9 507.3L360.2 512.0L362.5 516.7L364.8 521.4L367.1 526.0L369.4 530.6L371.6 535.0L373.9 539.3L376.2 543.4L378.5 547.3L380.8 551.0L383.1 554.5L385.4 557.7L387.7 560.6L390.0 563.3L392.3 565.6L394.6 567.5L396.9 569.2L399.2 570.4L401.5 571.4L403.8 571.9L406.1 572.1L408.4 571.9L410.7 571.4L413.0 570.4L415.3 569.2L417.6 567.5L419.9 565.6L422.2 563.3L424.4 560.6L426.7 557.7L429.0 554.5L431.3 551.0L433.6 547.3L435.9 543.4L438.2 539.3L440.5 535.0L442.8 530.6L445.1 526.0L447.4 521.4L449.7 516.7L452.0 512.0L454.3 507.3L456.6 502.6L458.9 498.0L461.2 493.4L463.5 489.0L465.8 484.7L468.1 480.6L470.4 476.7L472.7 473.0L475.0 469.5L477.3 466.3L479.6 463.4L481.8 460.7L484.1 458.4L486.4 456.5L488.7 454.8L491.0 453.6L493.3 452.6L495.6 452.1L497.9 451.9L500.2 452.1L502.5 452.6L504.8 453.6L507.1 454.8L509.4 456.5L511.7 458.4L514.0 460.7L516.3 463.4L518.6 466.3L520.9 469.5L523.2 473.0L525.5 476.7L527.8 480.6L530.1 484.7L532.4 489.0L534.6 493.4L536.9 498.0L539.2 502.6L541.5 507.3L543.8 512.0L546.1 516.7L548.4 521.3L550.7 525.6L553.0 529.7L555.3 533.3L557.6 536.3L559.9 538.8L562.2 540.6L564.5 541.7L566.8 542.1L569.1 541.7L571.4 540.6L573.7 538.8L576.0 536.3L578.3 533.3L580.6 529.7L582.9 525.6L585.2 521.3L587.5 516.7L589.8 512.0L592.0 507.3L594.3 502.7L596.6 498.4L598.9 494.3L601.2 490.7L603.5 487.7L605.8 485.2L608.1 483.4L610.4 482.3L612.7 481.9L615.0 482.3L617.3 483.4L619.6 485.2L621.9 487.7L624.2 490.7L626.5 494.3L628.8 498.4L631.1 502.7L633.4 507.3L635.7 512.0L638.0 516.7L640.3 521.3L642.6 525.6L644.9 529.7L647.1 533.3L649.4 536.3L651.7 538.8L654.0 540.6L656.3 541.7L658.6 542.1L660.9 541.7L663.2 540.6L665.5 538.8L667.8 536.3L670.1 533.3L672.4 529.7L674.7 525.6L677.0 521.3L679.3 516.7L681.6 512.0L683.9 507.3L686.2 502.7L688.5 498.4L690.8 494.3L693.1 490.7L695.4 487.7L697.7 485.2L700.0 483.4L702.2 482.3L704.5 481.9L706.8 482.3L709.1 483.4L711.4 485.2L713.7 487.7L716.0 490.7L718.3 494.3L720.6 498.4L722.9 502.7L725.2 507.3L727.5 512.0';
const logo = '<svg class="logo" viewBox="125 311 742 402" aria-hidden="true"><path class="pill" fill-rule="evenodd" d="M326 317h252a195 195 0 0 1 0 390h-252a195 195 0 0 1 0-390z"/><rect class="end" x="829" y="317" width="32.5" height="390" rx="16.25"/><path class="wv" d="' + WAVE + '" fill="none" stroke-width="32.5" stroke-linecap="round" stroke-linejoin="round"/></svg>';
const ic = {
  win: '<path fill="currentColor" d="M3 5.3 10.6 4.200v7.300H3zM11.600 4 21 2.700v8.800h-9.400zM3 12.500h7.600v7.300L3 18.700zM11.600 12.500H21v8.800L11.600 20z"/>',
  mac: '<path fill="currentColor" d="M4 4h16a1 1 0 0 1 1 1v11a1 1 0 0 1-1 1h-6l.6 2.500H17V21H7v-1.500h2.400L10 17H4a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zm.800 1.800v8.400h14.400V5.800z"/>',
  linux: '<path fill="currentColor" d="M3 4h18v16H3zm1.800 1.800v12.400h14.400V5.800zM6.500 8.600l1.200-1.200L11.400 11l-3.700 3.600-1.200-1.200L8.900 11zM12 13h5v1.700h-5z"/>',
  shield: '<path fill="currentColor" d="M12 2 4 5v6c0 5 3.400 9.300 8 11 4.600-1.700 8-6 8-11V5zm-1.200 14-3.700-3.700 1.400-1.400 2.300 2.300 4.900-4.900 1.400 1.400z"/>',
  ask: '<path fill="currentColor" d="M12 2 4 5v6c0 5 3.400 9.300 8 11 4.600-1.700 8-6 8-11V5zm-1 5h2v6h-2zm0 7.500h2v2h-2z"/>',
  copy: '<path fill="none" stroke="currentColor" stroke-width="2" d="M9 9h11v11H9zM15 9V4H4v11h5"/>',
  down: '<path fill="none" stroke="currentColor" stroke-width="2.200" d="M12 3v12M6.500 10 12 15.500 17.500 10M4 20.500h16"/>'
};
const icon = n => '<svg class="ic" viewBox="0 0 24 24" aria-hidden="true">' + ic[n] + '</svg>';

// deep flat grounds, the ones of the store pictures
const COL = {
  blue: ['Blue', '#1a56e8'], violet: ['Violet', '#5b25d6'], red: ['Red', '#bd2629'], green: ['Green', '#0b7a47'], sea: ['Sea', '#08739f'],
  orange: ['Orange', '#c2410c'], indigo: ['Indigo', '#3040c8'], purple: ['Purple', '#8530b5'], teal: ['Teal', '#00766c'], navy: ['Navy', '#161a4d'], night: ['Night', '#17181b'], sand: ['Sand', '#6b4516']
};
// where each button leads. /get/... on the real site forwards to the same places, so old links keep working
const GH = 'https://github.com/Fortuan421/Fortuan/releases/latest/download/';
const LINK = {
  store: 'https://get.microsoft.com/installer/download/9P05V47HX6KB', storepage: 'https://apps.microsoft.com/detail/9P05V47HX6KB', exe: GH + 'Fortuan-Windows-Setup.exe', mac: GH + 'Fortuan-macOS.pkg',
  snap: 'https://snapcraft.io/fortuan', deb: GH + 'Fortuan-Linux.deb', rpm: GH + 'Fortuan-Linux.rpm', appimage: GH + 'Fortuan-Linux.AppImage', os: GH + 'Fortuan-OS-MacBook.pkg', osimg: GH + 'Fortuan-OS-MacBook.img.xz', oshow: 'https://github.com/Fortuan421/Fortuan/blob/main/tools/own-system/README.md',
  all: 'https://github.com/Fortuan421/Fortuan/releases', code: 'https://github.com/Fortuan421/Fortuan', privacy: 'https://github.com/Fortuan421/Fortuan/blob/main/PRIVACY.md', signing: 'https://github.com/Fortuan421/Fortuan/blob/main/docs/code-signing-policy.md',
  licence: 'https://github.com/Fortuan421/Fortuan/blob/main/LICENSE', manual: 'https://github.com/Fortuan421/Fortuan/blob/main/docs/manual/index.md', wishes: 'https://fortuan-feedback.fortuan421.workers.dev/wishes'
};

// parts of the page: id, name in the builder, kind, ground, picture(s)
const PARTS = [
  { id: 'hero', name: 'Opening', kind: 'hero', col: 'blue' },
  { id: 'get', name: 'Download', kind: 'get', col: 'night' },
  { id: 'room', name: 'Mix in 3D', kind: 'feat', col: 'violet', img: 'room', w: 1600, h: 1077, alt: 'The Stage view of the Mixer: every track is a ball in a room around the listener' },
  { id: 'inst', name: 'Instruments', kind: 'many', col: 'red', imgs: [['proxima', 'Proxima Centauri, a synth in a spaceship cockpit'], ['quasar', 'Quasar, two merging black holes'], ['ballistic', 'Ballistic, two wavetables in 3D'], ['carousel', 'Carousel, notes plucked on a turning ring']] },
  { id: 'fx', name: 'Effects', kind: 'many', col: 'green', imgs: [['ceiba', 'Ceiba, an echo drawn as a tree'], ['dune', 'Dune, sound as sand'], ['serpent', 'Serpent, a loop drawn as a snake'], ['punch', 'Punch, beats cut on a punch card'], ['chimera', 'Chimera, your voice melted with another'], ['blackhole', 'Black hole, a beat falling in']] },
  { id: 'curve', name: 'Automation', kind: 'feat', col: 'sea', img: 'curve', w: 1600, h: 717, alt: 'An automation curve that swings faster and faster, with its editor' },
  { id: 'mixer', name: 'Mixer', kind: 'feat', col: 'orange', img: 'mixer', w: 1400, h: 1200, alt: 'Five channels and the master in the Console view of the Mixer' },
  { id: 'push', name: 'Push', kind: 'feat', col: 'indigo', img: 'push', w: 1300, h: 984, free: 1, alt: 'An Ableton Push 1 with coloured pads' },
  { id: 'keys', name: 'Shortcuts', kind: 'feat', col: 'purple', img: 'keys', w: 1600, h: 637, alt: 'A keyboard with the command on each key' },
  { id: 'mouse', name: 'Mouse buttons', kind: 'feat', col: 'teal', img: 'mouse', w: 1600, h: 702, alt: 'A mouse with a tool on each of its buttons' },
  { id: 'deck', name: 'Stream Deck', kind: 'feat', col: 'sea', img: 'deck', w: 1600, h: 602, free: 1, alt: 'A Stream Deck and a Loupedeck with Fortuan’s tools' },
  { id: 'os', name: 'Fortuan OS', kind: 'os', col: 'sand' },
  { id: 'more', name: 'Everything else', kind: 'more', col: 'navy' },
  { id: 'news', name: 'What’s new', kind: 'news', col: 'blue' },
  { id: 'ask', name: 'Questions', kind: 'ask', col: 'night' }
];
const P = Object.fromEntries(PARTS.map(p => [p.id, p]));

// every word of the page. A text Ilja changes in the builder wins.
const TEXT = {
  'hero.t': 'A studio you play', 'hero.p': 'Fortuan records, writes, mixes and plays live. A complete DAW for Windows, Mac and Linux, with its own sound engine.', 'hero.s': 'Open source. No time limit. Your songs stay with you.',
  'get.t': 'Get Fortuan', 'get.p': 'Alpha: still in development, with a new version almost every day.', 'get.c': 'Or paste one line',
  'room.t': 'Mix in 3D', 'room.p': 'Every track has a place in a room around you, height included. Pick a booth, a hall or a church, drag a sound closer, or draw a path and it moves through the song.',
  'inst.t': 'Around 50 instruments built in', 'inst.p': 'Advanced synthesis with every part of the sound in view: wavetables, physical models, a singing throat, two black holes on a collision course.',
  'fx.t': 'Effects that show what they do', 'fx.p': 'Around 100 effects and MIDI tools. Each one draws its own sound while it works.',
  'curve.t': 'Automation that bends', 'curve.p': 'Start from a shape, then bend it, tilt it, slide it or let it speed up. Any dial can follow.',
  'mixer.t': 'A Mixer set up your way', 'mixer.p': 'Each channel shows what you tick: clash marks, stereo picture, gain reduction, sends, loudness. Console, Focus or Stage.',
  'push.t': 'Play your song on a Push', 'push.p': 'Plug in an Ableton Push 1. Notes, drums, chords and clips on 64 pads, with 30 short lessons that light up what to press.',
  'keys.t': 'Keep the shortcuts you know', 'keys.p': 'Ableton Live, Bitwig Studio, Cubase, FL Studio, Logic Pro, Pro Tools, REAPER, Reason or Studio One: pick where you come from and those keys work here.',
  'mouse.t': 'A tool on every mouse button', 'mouse.p': 'Point at a button, press it, and pick its tool. Hold Shift, Ctrl or Alt for one more.',
  'deck.t': 'Your tools on real buttons', 'deck.p': 'Stream Deck and Loupedeck, with each tool drawn on its key.',
  'os.t': 'Fortuan OS: a MacBook that starts into your song', 'os.p': 'A small system of its own, built on Linux. Switch the computer on and you are in Fortuan, with no desktop in between. macOS stays on the disk, and you choose at each start.',
  'more.t': 'And the rest of a studio', 'news.t': 'What’s new', 'ask.t': 'Before you install'
};
const MORE = [
  ['Record and edit', ['Audio and MIDI tracks', 'Time stretching and pitch editing', 'Marquee: stretch, tilt or bend many tracks at once', 'Piano roll with quantize and swing']],
  ['Plug-ins and projects', ['VST3, CLAP and LV2', 'ARA, for Melodyne and others', 'Opens Ableton sets and DAWproject']],
  ['Sound', ['421Thalamus, our own engine', 'LUFS, true peak and mix check', 'Split a song into parts, on your computer', 'MPE controllers and modulators on any dial']],
  ['Yours', ['GPL source code, all of it', 'No account, no ads, no tracking', 'Songs are files on your own disk']]
];
// Fortuan OS. Only what is built (tools/own-system/README.md), and OSTRIED only what Ilja saw on a real MacBook: change it when that changes
const OSWHY = [
  ['Straight into Fortuan', 'No desktop, no notifications, and it never goes to sleep by itself.'],
  ['Short way to the sound card', 'A real-time Linux kernel, and Fortuan plays to the card itself, with no other sound program in between.'],
  ['Touch Bar follows the song', 'Your whole song under a finger, or volumes, the open device and the notes.'],
  ['Updates that can go back', 'A new version goes beside the old one. If it does not start, the old one comes back.'],
  ['Still a computer', 'Web, Wi-Fi, USB drives and your files open inside it.'],
  ['macOS stays', 'Your Mac starts macOS as always. Fortuan OS only takes the room you give it, or runs from a USB stick.']
];
const OSPUT = [
  ['Back up your Mac', 'Time Machine, for example.'],
  ['Open the download', 'It is not signed by Apple yet: click <b>Done</b>, then <b>Open Anyway</b> in System Settings, Privacy &amp; Security.'],
  ['Choose a place', 'A USB stick of 4 GB or more is good for a first try: the stick is erased, your Mac stays as it is. Or beside macOS, 12 GB or more. Nothing changes until you press <b>Install</b>.'],
  ['Restart and hold Option', 'Keep it held until you see the disks. Choose <b>Fortuan</b> or <b>EFI Boot</b>.']
];
const OSUSE = [
  ['Start', 'Hold Option while the Mac starts and choose Fortuan or EFI Boot. Without it, macOS starts.'],
  ['Power button', 'Restart in macOS, Shut Down, and under More: Wi-Fi and Update Fortuan.'],
  ['Three fingers sideways', 'From the song to the Mixer and to other open programs.'],
  ['Control + Option + M', 'Silence at once. Again brings the sound back.'],
  ['Remove it', 'Open the same download in macOS and choose Remove Fortuan OS.']
];
const OSTRIED = ['A test build, for one computer so far: <b>MacBook Pro 15-inch, 2017</b>. It has run on a real one since 28 December 2026: screen, trackpad and Touch Bar work.', 'Not confirmed on a real one yet: Wi-Fi, USB sound cards, Push, updating and removing. The fans can be louder than in macOS. Camera and Touch ID do not work.'];
// one line for the terminal. The worker serves both scripts from the newest release; they check the SHA-256 of what they fetch
const TERM = [
  ['mac linux', 'Mac and Linux', 'Terminal', '$', 'curl -fsSL https://fortuan421.com/install.sh | sh', 'install.sh'],
  ['win', 'Windows', 'PowerShell', 'PS&gt;', 'irm https://fortuan421.com/install.ps1 | iex', 'install.ps1']
];
const FAQ = [
  ['Is the download signed?', 'On Windows, take the Microsoft Store copy: Microsoft signs it, so it opens without a warning. On Linux, the Snap Store checks and signs its copy. The Mac copy is not signed by Apple yet, so macOS asks once before the first start.'],
  ['Why does the terminal line not ask?', 'Browsers mark what they download, and Windows and macOS stop marked files that nobody signed. A file the terminal fetches has no such mark. It is the same unsigned Fortuan: the line compares its SHA-256 with the one in the release before it installs. Smart App Control in Windows 11 can still block it; then take the Microsoft Store copy.'],
  ['What do I need?', 'Windows 10 (2004) or 11, 64-bit. macOS 12 or newer, Apple Silicon or Intel. Linux on a 64-bit PC, 2022 or newer.'],
  ['What does alpha mean?', 'It is usable and changes fast, so expect rough edges. Fortuan saves by itself and keeps backups.'],
  ['Does it send anything?', 'Your songs stay on your computer. The AI assistant is optional and off until you connect a service with your own key; what you ask it then goes to that service.'],
  ['How do updates come?', 'The Microsoft Store and the Snap Store bring them by themselves. The Mac copy and the AppImage update from inside Fortuan. The .deb and .rpm tell you when a new one is out.']
];

// choices of the whole page or of one part. part: where the builder shows it. First value = start value (my pick)
const CHOICES = [
  { c: 'TH', part: 'page', q: 'Ground of the page', s: 'The colour behind everything. The app stays the brightest part in each.', o: [[1, 'Colour fields', 'Each part has its own deep colour, like the store pictures'], [2, 'Dark', 'One dark ground, colour only from the app'], [3, 'Light', 'White ground, dark text, the app framed on it']] },
  { c: 'HE', part: 'hero', q: 'Opening', s: 'What people see in the first second.', o: [[1, 'The song', 'The arrangement, as large as it fits'], [2, 'Hieroglyph wall', 'The glowing logo on the Egyptian wall'], [3, 'Push', 'The pads beside the title'], [4, 'The room', 'The 3D mix beside the title']] },
  { c: 'DL', part: 'get', q: 'Download', s: 'How the visitor gets the right file. All three pick the newest and the signed one first.', o: [[1, 'Your system first', 'Large button for the visitor’s computer, the others under it'], [2, 'Three side by side', 'Windows, Mac and Linux at once'], [3, 'List', 'Every file in one table, versions in a column']] },
  { c: 'FT', part: 'room', q: 'Feature parts', s: 'How each feature stands on the page.', o: [[1, 'Side by side', 'Text beside the picture, sides alternate'], [2, 'Large picture', 'Text on top, the picture over the full width'], [3, 'Overlapping', 'Picture runs off the edge of the screen']] },
  { c: 'BT', part: 'hero', q: 'Main button', s: 'The download button, everywhere on the page.', o: [[1, 'Black or white', 'White on colour, black on white'], [2, 'Gold', 'The gold of the end line in the logo'], [3, 'App blue', 'The same blue as buttons in Fortuan']] },
  { c: 'HD', part: 'page', q: 'Top bar', s: 'What stays at the top.', o: [[1, 'Links and download', 'Features, What’s new, Download'], [2, 'Logo and download', 'Nothing else']] },
  { c: 'CR', part: 'page', q: 'Corners', s: 'Buttons, pictures and boxes.', o: [[1, 'Sharp', 'As in the app, 3 px'], [2, 'Soft', '10 px'], [3, 'Square', 'No rounding']] },
  { c: 'TX', part: 'hero', q: 'Title size', s: 'The opening title and the titles of the parts.', o: [[1, 'Large', ''], [2, 'Very large', ''], [3, 'Restrained', '']] },
  { c: 'FR', part: 'room', q: 'Edge of the pictures', s: 'How an app picture ends on its ground.', o: [[1, 'Hard shadow', 'Small and sharp, as in the store pictures'], [2, 'Thin line', ''], [3, 'Nothing', '']] },
  { c: 'SG', part: 'get', q: 'Signing', s: 'How openly the page says who signed a file. Windows is signed by Microsoft, the Mac copy is not signed yet.', o: [[1, 'Mark and steps', 'Shield on each file, and the Mac steps in view'], [2, 'Mark only', 'Shield on each file, steps under Questions'], [3, 'On request', 'Only under Questions']] },
  { c: 'NW', part: 'news', q: 'What’s new', s: 'Comes from the newest version by itself.', o: [[1, 'Columns', 'Nine points, three columns'], [2, 'Big three', 'Three large points'], [3, 'List', 'One line each']] },
  { c: 'MO', part: 'hero', q: 'Movement', s: 'Only in the opening, and never when somebody turned motion off.', o: [[1, 'Playhead runs', 'A playhead crosses the song, pads light up'], [2, 'Still', '']] }
];
const C = Object.fromEntries(CHOICES.map(c => [c.c, c]));

const fresh = () => ({ pick: {}, order: PARTS.map(p => p.id), off: {}, col: {}, text: {} });
// whatever comes in (database, file) leaves as a complete and safe state
function clean(s) {
  s = s && typeof s == 'object' ? s : {}; const f = fresh(), o = x => x && typeof x == 'object' && !Array.isArray(x) ? x : {};
  for (const c of CHOICES) { const v = Number(o(s.pick)[c.c]); f.pick[c.c] = c.o.some(x => x[0] === v) ? v : c.o[0][0]; }
  if (Array.isArray(s.order)) { const seen = [...new Set(s.order.filter(i => P[i]))]; f.order.forEach((i, n) => { if (!seen.includes(i)) seen.splice(n, 0, i); }); f.order = ['hero', ...seen.filter(i => i != 'hero')]; }
  for (const p of PARTS) { if (o(s.off)[p.id] && p.kind != 'hero' && p.kind != 'get') f.off[p.id] = 1; if (COL[o(s.col)[p.id]]) f.col[p.id] = s.col[p.id]; }
  for (const k in TEXT) { const t = o(s.text)[k]; if (typeof t == 'string' && t.trim() && t.trim() !== TEXT[k]) f.text[k] = t.trim().slice(0, 600); }
  return f;
}

function page(S0, D, only) {
  const S = clean(S0), v = S.pick, d = D || {}; D = { win: {}, mac: {}, linux: {}, os: {}, news: [], ...d };
  const T = (k, tag, cls) => `<${tag}${cls ? ` class="${cls}"` : ''} data-t="${k}">${esc(S.text[k] || TEXT[k])}</${tag}>`;
  const ver = x => x ? `<span class="ver">${esc(x)}</span>` : '';
  const img = (n, alt, w, h, lazy = 1) => `<img src="img/${n}.webp" alt="${esc(alt)}"${w ? ` width="${w}" height="${h}"` : ''}${lazy ? ' loading="lazy"' : ''} decoding="async">`;
  const mark = (ok, t) => v.SG == 3 ? '' : `<span class="mark ${ok ? 'ok' : 'no'}">${icon(ok ? 'shield' : 'ask')}${t}</span>`;
  const SYS = {
    win: { n: 'Windows', need: 'Windows 10 or 11, 64-bit', go: 'store', label: 'Download for Windows', v: D.win.store, m: mark(1, 'Signed by Microsoft'), rest: [['exe', 'Without the Store', D.win.exe, 0]] },
    mac: { n: 'Mac', need: 'macOS 12 or newer, Apple Silicon and Intel', go: 'mac', label: 'Download for Mac', v: D.mac.pkg, m: mark(0, 'Not signed yet: macOS asks once'), rest: [] },
    linux: { n: 'Linux', need: '64-bit PC, 2022 or newer', go: 'snap', label: 'Get it from the Snap Store', v: D.linux.snap, m: mark(1, 'Signed by the Snap Store'), rest: [['deb', 'Ubuntu, Debian, Mint (.deb)', D.linux.deb, 0], ['rpm', 'Fedora, openSUSE (.rpm)', D.linux.rpm, 0], ['appimage', 'Any other (AppImage)', D.linux.appimage, 0]] }
  };
  const macSteps = v.SG == 1 ? '<ol class="steps"><li>Open the download. macOS stops it: click <b>Done</b>.</li><li>Open <b>System Settings</b>, <b>Privacy &amp; Security</b>, scroll down and click <b>Open Anyway</b>.</li><li>Confirm with your password. It does not ask again.</li></ol>' : '';
  const btn = (k, cls = '') => `<a class="go ${cls}" href="${LINK[SYS[k].go]}" data-get="${SYS[k].go}">${icon(k)}<span>${SYS[k].label}</span></a>`;
  const rest = k => SYS[k].rest.length ? `<ul class="rest">${SYS[k].rest.map(r => `<li><a href="${LINK[r[0]]}" data-get="${r[0]}">${r[1]}</a>${ver(r[2])}</li>`).join('')}</ul>` : '';
  // the visitor's system is chosen by live.js; without scripts all three show
  const smart = '<p class="smart">' + ['win', 'mac', 'linux'].map(k => `<span data-sys="${k}">${btn(k)}</span>`).join('') + '<a class="alt" href="#get">Other systems</a></p>';
  const box = k => `<article class="sys" data-sys-box="${k}"><h3>${icon(k)}${SYS[k].n}${ver(SYS[k].v)}</h3><p class="need">${SYS[k].need}</p>${btn(k)}${SYS[k].m}${k == 'mac' ? macSteps : ''}${rest(k)}</article>`;
  // the notes belong to the newest version; say so when a system does not have it yet
  const late = [['Windows', D.win.exe || D.win.store], ['Mac', D.mac.pkg], ['Linux', D.linux.appimage || D.linux.snap]].filter(l => l[1] && D.newsver && l[1] !== D.newsver);
  const open = (p, cls = '') => `<section id="${p.id}" class="${p.kind} ${cls}" data-part="${p.id}" style="--g:${COL[S.col[p.id] || p.col][1]}"><div class="in">`, shut = '</div></section>';
  const K = {
    hero: p => {
      const art = { 1: `<div class="shot wide song">${img('arrange', 'A song in Fortuan: coloured tracks, notes, waves and automation', 1600, 802, 0)}<i class="ph"></i></div>`, 2: '', 3: `<div class="free pads">${img('push', P.push.alt, 1300, 984, 0)}</div>`, 4: `<div class="shot">${img('room', P.room.alt, 1600, 1077, 0)}</div>` }[v.HE];
      return open(p, 'h' + v.HE) + `<div class="tx">${T('hero.t', 'h1')}${T('hero.p', 'p', 'lead')}${smart}${T('hero.s', 'p', 'small')}</div>${art}` + shut;
    },
    get: p => {
      const head = `<div class="tx">${T('get.t', 'h2')}${T('get.p', 'p', 'lead')}</div>`;
      const row = (k, key, name, x, ok, who) => `<tr><td>${icon(k)}${SYS[k].n}</td><td><a href="${LINK[key]}" data-get="${key}">${name}</a></td><td>${esc(x || '')}</td>${v.SG == 3 ? '' : `<td class="${ok ? 'ok' : 'no'}">${icon(ok ? 'shield' : 'ask')}${who}</td>`}</tr>`;
      const body = v.DL == 3 ? `<div class="list"><table><thead><tr><th>System</th><th>File</th><th>Version</th>${v.SG == 3 ? '' : '<th>Signed</th>'}</tr></thead><tbody>${row('win', 'store', 'Microsoft Store', D.win.store, 1, 'By Microsoft') + row('win', 'exe', 'Setup.exe', D.win.exe, 0, 'Not yet') + row('mac', 'mac', 'Installer (.pkg)', D.mac.pkg, 0, 'Not yet') + row('linux', 'snap', 'Snap Store', D.linux.snap, 1, 'By Snap Store') + row('linux', 'deb', '.deb', D.linux.deb, 0, 'No') + row('linux', 'rpm', '.rpm', D.linux.rpm, 0, 'No') + row('linux', 'appimage', 'AppImage', D.linux.appimage, 0, 'No')}</tbody></table></div>${macSteps && '<div class="macnote"><h3>First start on a Mac</h3>' + macSteps + '</div>'}` : `<div class="boxes d${v.DL}">${['win', 'mac', 'linux'].map(box).join('')}</div>`;
      const os = S.off.os ? '' : `<a class="osrow" href="#os">${icon('mac')}<span><b>Fortuan OS</b> for the MacBook Pro 15-inch, 2017: the computer starts straight into Fortuan</span>${ver(D.os.img)}</a>`;
      const term = `<div class="term">${T('get.c', 'h3')}<p class="small">It fetches the newest Fortuan, checks it and installs it, with no “unknown developer” warning to click through. This does not make it signed. On Linux it needs curl and asks for your password.</p><div class="lines">${TERM.map(t => `<div class="line" data-line="${t[0]}"><div class="bar"><b>${t[1]}</b><span>${t[2]}</span><button type="button" data-copy>${icon('copy')}<span aria-live="polite">Copy</span></button></div><pre tabindex="0" data-ps="${t[3]}"><code>${t[4]}</code></pre><a href="https://fortuan421.com/${t[5]}">Read the script</a></div>`).join('')}</div></div>`;
      return open(p) + head + body + term + os + shut;
    },
    feat: p => open(p, p.free ? 'nofr' : '') + `<div class="tx">${T(p.id + '.t', 'h2')}${T(p.id + '.p', 'p', 'lead')}</div><div class="${p.free ? 'free' : 'shot'}">${img(p.img, p.alt, p.w, p.h)}</div>` + shut,
    many: p => open(p, 'n' + p.imgs.length) + `<div class="tx">${T(p.id + '.t', 'h2')}${T(p.id + '.p', 'p', 'lead')}</div><div class="grid">${p.imgs.map(i => `<div class="shot">${img(i[0], i[1])}</div>`).join('')}</div>` + shut,
    os: p => open(p) + `<div class="tx">${T('os.t', 'h2')}${T('os.p', 'p', 'lead')}</div>
<figure class="book"><div class="lid">${img('arrange', 'Fortuan over the whole screen of a MacBook', 1600, 802)}</div><div class="deck">${img('touchbar', 'The song on the Touch Bar, with its parts Intro, Build, Drop, Break and Outro', 2170, 61)}</div></figure>
<div class="tried">${icon('ask')}<div>${OSTRIED.map(x => `<p>${x}</p>`).join('')}<p><a href="${LINK.oshow}">How it works inside</a></p></div></div>
<div class="cols o3">${OSWHY.map(x => `<div><h3>${x[0]}</h3><p>${x[1]}</p></div>`).join('')}</div>
<div class="osget"><div><h3 class="big">Install it</h3><ol class="num">${OSPUT.map(x => `<li><b>${x[0]}</b><span>${x[1]}</span></li>`).join('')}</ol></div><div class="side"><div class="shot">${img('osplace', 'The installer asks where Fortuan OS should go: beside macOS, a USB stick or an outside disk', 600, 400)}</div><a class="go" href="${LINK.os}" data-get="os">${icon('down')}<span>Get Fortuan OS</span></a><p class="small">${D.os.img ? 'Version ' + esc(D.os.img) + '. ' : ''}No Mac at hand? <a href="${LINK.osimg}" data-get="osimg">Take the disk image</a> and write it to a stick with balenaEtcher.</p></div></div>
<h3 class="big">Use it</h3><dl class="use">${OSUSE.map(x => `<div><dt>${x[0]}</dt><dd>${x[1]}</dd></div>`).join('')}</dl>` + shut,
    more: p => open(p) + `<div class="tx">${T('more.t', 'h2')}</div><div class="cols">${MORE.map(m => `<div><h3>${m[0]}</h3><ul>${m[1].map(x => `<li>${x}</li>`).join('')}</ul></div>`).join('')}</div>` + shut,
    news: p => { const n = D.news.slice(0, { 1: 9, 2: 3, 3: 8 }[v.NW]); return n.length ? open(p, 'w' + v.NW) + `<div class="tx">${T('news.t', 'h2')}<p class="lead">${esc(D.newsver ? 'Version ' + D.newsver + (late.length ? '. ' + late.map(l => l[0] + ' still has ' + l[1]).join(', ') + '.' : '') : '')}</p></div><div class="items">${n.map(x => `<div><h3>${esc(x[0])}</h3><p>${esc(x[1])}</p></div>`).join('')}</div>` + shut : ''; },
    ask: p => open(p) + `<div class="tx">${T('ask.t', 'h2')}</div><div class="faq">${FAQ.map((f, i) => `<details${i ? '' : ' open'}><summary>${f[0]}</summary><p>${f[1]}</p></details>`).join('')}</div>` + shut
  };
  const parts = S.order.filter(i => !S.off[i]).map(i => P[i]);
  const on = i => !S.off[i];
  const nav = `<header class="top"><a class="brand" href="#hero" aria-label="Fortuan, top of page">${logo}<b>Fortuan</b></a>${v.HD == 1 ? `<nav>${['room', 'inst', 'fx', 'mixer', 'push'].filter(on).slice(0, 1).map(i => `<a href="#${i}">Features</a>`).join('')}${on('os') ? '<a href="#os">Fortuan OS</a>' : ''}${on('news') ? '<a href="#news">What’s new</a>' : ''}<a href="${LINK.manual}">Manual</a></nav>` : ''}<a class="go small" href="#get">${icon('down')}<span>Download</span></a></header>`;
  const foot = `<footer><div class="in"><a class="brand" href="#hero" aria-label="Fortuan, top of page">${logo}<b>Fortuan</b></a><nav><a href="${LINK.code}">Source code</a><a href="${LINK.manual}">Manual</a><a href="${LINK.wishes}">Wish list</a><a href="${LINK.all}">All versions</a><a href="${LINK.privacy}">Privacy</a><a href="${LINK.signing}">Code signing</a><a href="${LINK.licence}">Licence</a><a href="mailto:hello@fortuan421.com">hello@fortuan421.com</a></nav><p>© 2026–2027 Ilja V. Jakovliev. GNU GPL, version 3 or later. This page sets no cookies. Ableton, Push, Stream Deck, Loupedeck and other names belong to their owners.</p></div></footer>`;
  const cls = CHOICES.map(c => c.c + v[c.c]).join(' ');
  return { cls, html: only ? (only == 'page' ? nav + K.hero(P.hero) + K.feat(P.room) : (P[only].kind == 'hero' ? nav : '') + K[P[only].kind](P[only])) : nav + '<main>' + parts.map(p => K[p.kind](p)).join('') + '</main>' + foot };
}
const api = { page, clean, fresh, esc, PARTS, CHOICES, COL, TEXT, LINK, logo };
if (typeof module == 'object' && module.exports) module.exports = api; else root.Site = api;
})(typeof self == 'object' ? self : this);
