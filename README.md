# Mario Bros.

The 1983 Mario Bros. arcade game on your ColecoVision, from your own MAME ROM set. One or two players, at the same time.

## Controls

- Stick left and right: run
- Either fire button: jump
- Keypad \* or #: insert a coin
- Keypad 1: one-player start
- Keypad 2: two-player start
- Keypad 3 on either controller: the settings page (lives, bonus life, difficulty and coinage, the arcade's DIP switches)
- Controller 2 plays Luigi
- RESET, or both fire buttons and \* held for 2 seconds: back to the cart's menu

A USB game pad works too. Pad 1 is Mario and pad 2 is Luigi. The d-pad or left stick runs, any face button jumps, minus is a coin, and plus starts (pad 1 for one player, pad 2 for two). Home opens the settings page. Select and Start held for 2 seconds go back to the menu. Pads need a powered USB hub between them and the cart.

## What it needs

- MAME's Mario Bros. ROM set, `mario.zip` (the US rev F set, `mariof` in MAME 0.288). It can go anywhere on the card, as `mario.zip` or as its loose files. The cart looks for `/ARCADE/mario.zip` first. If it isn't there, the cart asks you to pick it the first time and remembers where it is. For loose files, pick any one of them. The plugin finds each file by its size and CRC-32, so the names don't matter. Cart firmware older than 1.11 looks only in `/ARCADE` and `/MARIO`.
- The plugin goes in `/PLUGINS/ARCADE`.
- Settings are kept in `mario.dip` next to the set, with cart firmware 1.14 or later. Changing one restarts the game.

The high score table starts fresh each time, as it does on the arcade board.

## Credits

- MAME 0.288, BSD-3-Clause: the Mario Bros. driver by Mirko Buffoni and Couriersud, its sound netlist by Couriersud, the Z80 by Juergen Buchmueller and Andrei I. Holub, the MCS-48 by Dan Boris, Mirko Buffoni, Aaron Giles and Couriersud, the Z80 DMA by Couriersud, and the scheduler by Aaron Giles. <https://github.com/mamedev/mame>
- Parrot Cart plugin template and SDK, by the Parrot Cart contributors, MIT. <https://github.com/plasticbugs/parrot-plugin-template>
- TinyUSB, by Ha Thach and contributors, MIT. <https://github.com/hathach/tinyusb>
- OGX-Mini's Xbox pad drivers, by wiredOpposite, OpenStickCommunity, Jason Skuby and Ryan Wendland, MIT. <https://github.com/wiredopposite/OGX-Mini>
- Raspberry Pi Pico SDK, BSD-3-Clause. <https://github.com/raspberrypi/pico-sdk>

Mario Bros. is a trademark of its owner. This plugin isn't made or approved by them. It has none of the game's code or pictures in it. They come from your own ROM set.

## License

BSD-3-Clause. See LICENSE. THIRD-PARTY.md lists the parts that came from other projects.

Source: <https://github.com/plasticbugs/parrot-plugin-mario>

## How it works

The board runs as MAME runs it, frame for frame: the Z80 and its DMA, the sound CPU, and the latches between them. Its 224 lines are squeezed to the TV's 192, with the score line kept at full size. The sound board's DAC, walk and skid sounds are worked out from MAME's netlist and played through the console's sound chip as samples.

## Building

```sh
cmake -B build -G Ninja \
  -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build
```

That makes `build/MARIO.CVP`.

- `test/mario/compare.sh mario.zip /tmp/mb` checks the board against MAME, frame by frame.
- `MARIO_ZIP=mario.zip test/run.sh mario-noroms mario` runs the plugin on a model of the console, then in MAME.
- `MARIO_ZIP=mario.zip test/run.sh mario-need mario-wrong` reads the set where the menu found it, in a folder of its own, and from a zip that isn't Mario Bros. `mario-wrong` needs no ROMs.
- `MARIO_ZIP=mario.zip test/run.sh mario-dips` opens the settings page, sets 5 lives and checks `mario.dip` on the card and the Marios in reserve in a game. Then it runs the same card again, a card whose page is never opened, and a card with no `mario.dip` (older firmware), where the change works but isn't saved.
- `test/mario/dips.sh mario.zip /tmp/mbd d2` plays the board with DIP switches d2 (hardest, bonus life at 30K, 5 lives) beside MAME given the same through a cfg file (`test/dipcfg.py`), frame by frame.
- docs/testing.md has the rest.
