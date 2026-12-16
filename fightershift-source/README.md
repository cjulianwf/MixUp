# Mix-Up

![Mix-Up](mixup_icon.png)

*New round, new game.*

Each round of a fight is played in a different game. Naruto: Clash of Ninja
for round 1, Soulcalibur II for round 2, and so on. When a round ends the
program notices who won, adds it to the score, and switches games by itself.

## Using it

1. Extract this folder anywhere.
2. Copy your fighting games into the **roms** folder
   (GameCube: .rvz .iso .gcm .gcz .ciso .wbfs   N64: .z64 .n64 .v64   GBA: .gba).
3. Run **MixUp.exe** and press Start.

### First time with each game (one-time setup, a few minutes per game)
The program can't know where each game keeps its menus or round results, so it
learns them from you once, then never asks again:

1. **Menus.** Play the game by hand through its menus to the character select
   screen of a 2-player Versus match, then press **F9**. The program records
   those button presses and replays them automatically from now on, so every
   later round starts at character select.
2. **Who won.** Fight a few rounds. The moment each round ends and the result
   shows, press **F5** if Player 1 won or **F6** if Player 2 won. After about
   3 wins for each player the program has figured out where the result lives.

After setup there is nothing to press: pick characters, fight, and when the
round ends it scores it and switches to the next game.

Setup is saved in the **profiles** folder (one small file per game). Delete a
game's file there to redo its setup.

### Keys
| Key | When | What |
|-----|------|------|
| F9 | setup | I'm at character select |
| F5 / F6 | setup | Player 1 / Player 2 won the round |
| F7 | setup | Undo my last F5 / F6 (pressed the wrong one) |
| F10 | playing | It switched too early (teaches it not to) |
| F5 / F6 | playing | Emergency: score the round by hand and switch |
| F11 | any | Fullscreen |
| F1 / F2 | any | Emulator options / controller setup (QRetro's own menus) |

## If something is off
- **Switched in the middle of a fight:** press F10 right away, then keep playing.
  It forgets what fooled it. If it keeps happening, delete that game's file in
  `profiles` and run setup again with more careful F5/F6 timing.
- **Never switches:** the learned result didn't work. Use F5/F6 to move on and
  redo the setup for that game (delete its profile file).
- **Menu replay lands on the wrong screen:** redo the menu part of setup (delete
  the profile). Don't touch the controller while a game is booting.
- **Game window black / won't start:** check that `cores` has the emulator files
  and `system` has the `dolphin-emu` folder.


## Tip for the "who won" setup

While the program learns who wins a game, pick **different characters, sides and stages** each round. The more varied the rounds, the better it learns, and the more reliably it works for any matchup later.

## Fast loading

The first time a GameCube game loads, the program has to boot it and press through the menus (about a minute and a half). When it reaches character select it saves a checkpoint next to the game's profile (`profiles/<game>.state`). Every later load restores that checkpoint in a few seconds, then runs a random half second to 3 seconds of idle frames so each start plays out differently.

If a checkpoint ever misbehaves, delete its `.state` file (it is made again), or create a file called `NO-QUICK-LOAD.txt` next to the program to switch the feature off.

Every load is timed in `mixup.log` (next to the program): whether it booted from a checkpoint, how long it took, and how many frames it ran.

## Icon

`mixup.ico` is the exe icon (set in `fightershift.pro`); `mixup_icon.png` is the same picture used for the window and this README.
