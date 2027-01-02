# Fortuan Native: a phone as a controller

Code: `native/app/ctl/phone_net.*` (a very small web server with a WebSocket), `ctl/phone.*` (who gets in, what goes back and forth),
`res/phone/page.html` (the page the phone opens), `rest/phone_window.cpp` (View > Phone as Controller…, the picture of the device, the
mouse that walks over). Tests: `tests/phone_test.cpp` (the app and real sockets), `tests/phone_page.mjs` (the page in Chromium).

Ilja's pick (28 Dec 2026): PH3 MO2 PR1 AP3 FO1 HW3 WH3 WN3 CN2 IF2. Built: Knobs, Window, Keys (16 pads for a drum kit), Mixer; two pages
side by side once there is room (a foldable that is open, a tablet); the mouse. The phone makes no sound, and nothing is installed on it.

## Who gets in
- Off until the user switches it on (`phone.on`). Port 4210 (`phone.port`), only from this computer and from addresses of a home or
  studio network, only for the page Fortuan gave itself (Host and Origin are checked).
- A phone does nothing and sees nothing before it is allowed: This time, Always (`phone.allowed`), Block. Both screens show the same four
  digits. It is known by a secret of Fortuan's own making, never by one it brought.
- It uses the addresses of docs/native-ui/osc.md, and `/key` `/bend` `/wheel` `/window` `/seen` `/touch` `/mouse/back`. None opens, saves,
  deletes or closes anything, and none runs a command by its name. Keep it so.
- **What this does not protect against:** it is plain http, so somebody who can read along on the same network can read it. The window says so.

## What it costs
- Nothing while no allowed phone is connected. Then only what changed, at most 30 times a second.
- The device's picture is made on this computer only while a phone shows the Window page: at most 12 times a second, never more than
  a tenth of the time (a picture that takes long comes less often), four times a second while nothing moves.

## The mouse
`phone.mouse` = off, left, right. Pushed against that edge, with an allowed phone connected and no button held, it leaves this screen
(`Host::holdPointer`) and shows on the phone. Back: over the phone's same edge, Escape, or the phone goes away. Browsers do not let a page
move the phone's own pointer, so the page draws one and presses what is under it.

## A cable
Android with USB debugging: `adb reverse tcp:4210 tcp:4210`, then http://localhost:4210 on the phone. The window has a button for it where
Google's adb is installed. iPhone: no such way; it uses Wi-Fi.

## Not built
The plug-in's own window as a picture (the page shows Fortuan's panel of the plug-in). The helper computer is in helper.md; a twin (TW1) comes later.
Not tried on a real phone yet: the tests use Chromium in phone sizes.
