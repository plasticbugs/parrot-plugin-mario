The first release.

- Mario Bros. runs as MAME 0.288 runs it, from MAME's `mario.zip` on the card. Put it in `/MARIO` and the plugin in `/PLUGINS/ARCADE`.
- Two players can play at once, with the console's controllers or USB pads on a powered hub. Controller 2 is Luigi.
- The picture is squeezed from 224 lines to 192, with the score line at full size. The sound board's sounds play through the console as samples.

It's made with MAME 0.288's Mario Bros. driver and chips (BSD 3-Clause), the Parrot Cart plugin template and SDK (MIT), TinyUSB (MIT) and the Raspberry Pi Pico SDK (BSD 3-Clause). The README and THIRD-PARTY.md have the full credits. The plugin has no ROMs in it.

Source: https://github.com/plasticbugs/parrot-plugin-mario/tree/v0.1.0
