# 3D look

Ilja, 2 January 2027: everything looks 3D, nothing of the design or of how it works changes, subtle, and almost free.
Settings > General > 3D look (`look.depth`). It starts off until it has been seen in the installed app.

## How it works
- `core/ui/relief.h`: one thin canvas (`ReliefCanvas`) between the views and the window's kept picture. It knows a button, a
  dial, a sunk box and a fader hand by the flat look's own language: the theme's control grey, accent and well, with their
  sizes and corners. It adds a soft shadow under it and a light and a dark line at its edge. No control has code for it, so a
  new screen gets its depth by using the normal controls and theme colours.
- It is part of the window's kept picture: nothing at rest, and the sliding song carries it along.
- All it adds lies on whole pixels of the screen at every interface size.
- Shadows are blurred once for each corner size and kept (at most 128, well under 1 MB).

## Rules
- Who draws views into a picture of its own wraps its canvas in `Depth`. Who needs the picture under a canvas asks
  `surfaceOf(canvas)`, not `getSurface()`: that one is empty while the look is on.
- Heights, in points: button 0.8, field -0.8, fader hand 2.6, dial 3.2. Ilja liked these amounts; change them only with them.
- No glow: only dark shadows and lines on an edge.

## Checks
- `fortuan_native_relief_test`: whole pixels at 8 interface sizes, every built-in theme, off = nothing between.
- `fortuan_native_slide_test --depth 1`: the song slides with depth and is the same pixel for pixel as drawn whole.
