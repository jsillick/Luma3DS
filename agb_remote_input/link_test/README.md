# Link test

Finds out if a GBA game can exchange data with the Arm11 while it runs, which is needed for link cable games over Wi-Fi. The GBA hardware of the 3DS has no link port, so this uses the button registers: the game writes KEYCNT, whose mirror the Arm11 can read, and the Arm11 answers with button overrides, which the game reads from KEYINPUT. See `../include/link_test_proto.h`.

- `make -C agb_remote_input/link_test` builds `link_test.gba`. It must be installed as a GBA title that starts from the HOME Menu.
- `make LINK_TEST=1` builds a Luma3DS that answers it, from its own thread in AgbBg. **Don't start other GBA games with this build**, because it presses buttons all the time. Run `make clean` before and after it.

The test takes about 40 seconds and shows the result on the top screen. If InputRedirection's Wi-Fi connects, it runs at the same time.

`pc/emulator_test.c` runs the GBA program in mGBA together with the Arm11's part of the protocol, also with simulated hardware that doesn't work. It needs mGBA's static library.
