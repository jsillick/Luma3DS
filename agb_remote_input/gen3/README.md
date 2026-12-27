# Link cable of the Pokemon games over the network

For Ruby, Sapphire, Emerald, FireRed and LeafGreen (English). Not part of the normal build yet: The ARM11 side only exists
as `../source/gen3_tunnel.c` and `../source/gen3_patch.c`, nothing calls them on the console so far.

- `source/`: Code that is added to the game. It replaces `LinkMain1()`, `LinkVSync()`,
  `GetMultiplayerId()` and `GetSioMultiSI()`.
- `../include/gen3_proto.h`: How it talks to the ARM11 and why it works this way.
- `pc/tunnel_test.c`: Two consoles with a bad network but without games.
- `pc/emulator_test.c`: Two games in mGBA. Uses the link test screen that is still in the games, or `pc/fake_game`.

```
make && make -C pc/fake_game
gcc -O1 -iquote ../include pc/tunnel_test.c ../source/gen3_tunnel.c -o tunnel_test && ./tunnel_test
gcc -O2 <C_DEFINES of libmgba> -iquote ../include pc/emulator_test.c ../source/gen3_tunnel.c ../source/gen3_patch.c <libmgba> -o emulator_test
./emulator_test game1.gba game2.gba [loss in %] [delay in ms] [screenshot prefix]
```
