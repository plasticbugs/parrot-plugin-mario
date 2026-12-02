0.1.5 (not released yet):

- Keypad 3, or a USB pad's Home button, opens the game's settings: lives, bonus life, difficulty and coinage, the arcade's DIP switches. They're kept in `mario.dip` next to the set, and a change restarts the game. The cart makes that file with firmware 1.14 or later. With older firmware a change lasts until the cart is switched off.

Changes since 0.1.1:

- Your MAME set can go anywhere on the card now. With cart firmware 1.11 or later, the cart looks for `/ARCADE/mario.zip`, and if it isn't there it asks you to pick the set once and remembers where it is. With older firmware it looks only in `/ARCADE` and `/MARIO`.
- More USB pads work: Xbox 360, Xbox One and Series pads, and the Logitech F310 in either mode. Pads that showed up but never sent their buttons work now too. The Xbox pad support is ported from OGX-Mini (MIT).
- Fixes the full-screen flashes and most of the stray lines on consoles without the Super Game Module.

Source: https://github.com/plasticbugs/parrot-plugin-mario/tree/v0.1.4
