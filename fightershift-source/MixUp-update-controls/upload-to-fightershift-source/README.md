# Mix-Up

![Mix-Up](mixup_icon.png)

*New round, new game.*

Each round of a fight is played in a different game. Naruto: Clash of Ninja
for round 1, Soulcalibur II for round 2, and so on. When a round ends the
program notices who won, adds it to the score, and switches games by itself.

## Using it

1. Extract this folder anywhere.
2. Copy your fighting games into the **roms** folder
   (GameCube/Wii: .rvz .iso .gcm .gcz .ciso .wbfs   N64: .z64 .n64 .v64
   Dreamcast: .chd .cdi .gdi). `roms/README.txt` lists games to try.
3. Run **MixUp.exe** and press Start.

### Saves / unlocks (optional)
Drop save files in the **saves** folder and start Mix-Up: they're put in the
right place by themselves (GameCube .gci .gcs .sav, Wii unpacked save folders,
Dreamcast .dci .vmi+.vms .vmu, N64 .eep .sra .fla .mpk .srm named like the
game). The Log page lists what was added. `saves/README.txt` has the details.

### Box art (optional)
Put a picture of each game's box in the **boxart** folder, named like the game
(for example `Soulcalibur II.png` or `Soulcalibur II (USA).jpg`; .png .jpg .jpeg
.bmp .webp). The Start Game page shows it on that game's button. Games with no
picture show a card with their name. `boxart/README.txt` explains the naming.

### First time with each game (one-time setup)

Some games come with a built-in game file (in Mix-Up's `games` folder, built
into MixUp.exe): who won is read straight from the game's memory at fixed
addresses, the way derailleur does it, taken from public sources
(RetroAchievements memory notes and published GameShark, Action Replay,
CodeBreaker and Gecko codes). Those games only need their menu steps recorded (get to
character select, press F9); there is no who-wins setup. mixup.log shows
"who-wins rules: built into Mix-Up for this game (fixed addresses ...)" and a
"fixed:" line whenever a player is knocked out or back in. Now built in:

* GameCube: Beyblade VForce - Super Tournament Battle, Bloody Roar - Primal
  Fury, Capcom vs. SNK 2 EO, Custom Robo, Def Jam - Fight for NY, Dragon Ball
  Z - Budokai, Dragon Ball Z - Budokai 2, Godzilla - Destroy All Monsters
  Melee, Marvel Nemesis - Rise of the Imperfects, Mortal Kombat - Deadly
  Alliance, Mortal Kombat - Deception, Naruto - Clash of Ninja, Naruto - Clash
  of Ninja 2, Soulcalibur II, Super Smash Bros. Melee, Ultimate Muscle -
  Legends vs. New Generation, X-Men - Next Dimension, Zatch Bell! Mamodo
  Battles, Zatch Bell! Mamodo Fury, Zoids - Battle Legends.
* Wii: Castlevania Judgment, Dragon Ball Z - Budokai Tenkaichi 3, Guilty Gear
  XX Accent Core Plus, Mortal Kombat - Armageddon, Naruto - Clash of Ninja
  Revolution, Naruto - Clash of Ninja Revolution 2, Naruto Shippuden - Clash
  of Ninja Revolution 3, Super Smash Bros. Brawl, Tatsunoko vs. Capcom -
  Ultimate All-Stars, Teenage Mutant Ninja Turtles - Smash-Up.
* N64: Bio F.R.E.A.K.S., ClayFighter - Sculptor's Cut, ClayFighter 63 1-3,
  Dark Rift, Deadly Arts, Dual Heroes, Fighters Destiny, Flying Dragon, Killer
  Instinct Gold, Mace - The Dark Age, Mortal Kombat 4, Mortal Kombat Trilogy,
  Super Smash Bros., Tom and Jerry in Fists of Furry, Transformers - Beast
  Wars Transmetals, Xena - Warrior Princess - The Talisman of Fate.
* Dreamcast: Capcom vs. SNK, Cyber Troopers - Virtual-On - Oratorio Tangram,
  Dead or Alive 2, Fatal Fury - Mark of the Wolves, JoJo's
  Bizarre Adventure, Marvel vs. Capcom - Clash of Super Heroes, Marvel vs.
  Capcom 2 - New Age of Heroes, Mortal Kombat Gold, Plasma Sword - Nightmare
  of Bilstein, Power Stone, Power Stone 2, Project Justice, Psychic Force
  2012, Soulcalibur, Street Fighter Alpha 3,
  Street Fighter III - 3rd Strike, Street Fighter III - Double Impact, Tech Romancer, Virtua Fighter 3tb.

Games without a built-in game file keep memory snapshots while you set them
up: each time F5 or F6 is pressed after a fight of at least 15 seconds, Mix-Up
saves the memory from the start of that fight, from a few seconds before the
press, and at the press, in the `snapshots` folder (up to 8 results per game,
up to about 20 MB each for Wii games). Send that folder in, and the game's who-wins addresses are
found from it once, for everyone. The Log page says "snapshot: saved ..."
each time.

Games that come with built-in rules only need step 1. For the others:

1. **Menus.** Play the game by hand through its menus to the character select
   screen of a 2-player Versus match, then press **F9**. The program records
   those button presses and replays them automatically from now on, so every
   later round starts at character select.
2. **Start one fight.** Pick any two characters and a stage. Use exactly 2
   players and no computer players, and turn the round timer off if the game
   has that option. Start the fight and press **F9** the moment it begins.
3. **Follow the yellow bar.** Mix-Up asks for single hits, for example
   "Player 1: hit Player 2 once, then stop". It sees each hit in the game's
   memory (no key to press) and goes back to the start of the fight for the
   next one. Walking forward with the player being hit is fine (it gets past
   auto-block); only the player named should attack. From those hits Mix-Up
   finds each player's health (or damage percent, in Smash-style games). It
   then makes sure: it sets the health almost empty and asks for a knockout.
   Only a number that runs out at the knockout and comes back for the next
   round or life counts as health. After that come a few quick knockouts
   (the loser's health is set almost empty each time, and in stock games the
   stock count is set to 1) and 4 check fights. "Set up" shows when it's done.
   `roms/README.txt` lists which games use stocks, damage percent or points.

`mixup.ini` with `[setup]` `bot_plays=true` lets Mix-Up play the fights itself
instead of asking you for hits (it often can't land hits on its own).

If the automatic setup can't finish a game (for example nobody ever gets
knocked out), it says why and falls back to the setup by hand: the F9 health
steps, then **F5** / **F6** after each round. `mixup.ini` with
`[setup]` `bot=false` always uses the setup by hand.

After setup there is nothing to press: pick characters, fight, and when the
round ends it scores it and switches to the next game.

Setup is saved in the **profiles** folder (one small file per game). Delete a
game's file there to redo its setup. Send those files in to have a game's rules
built into Mix-Up for everyone.

### Keys
| Key | When | What |
|-----|------|------|
| F9 | setup | I'm at character select / the fight has started / done with this health step |
| F5 / F6 | setup | Player 1 / Player 2 won the round |
| F7 | setup | Undo my last F5 / F6 (pressed the wrong one) |
| F10 | playing | It switched too early (teaches it not to) |
| F5 / F6 | playing | Score the round by hand and switch. Also corrects the game's learned result: use it when a round end was missed, or right after it credited the wrong player |
| F11 | any | Fullscreen |
| F1 / F2 | any | Emulator options / controller setup (QRetro's own menus) |

## Controls
- **GameCube:** each face button does what its label says: Xbox A (PlayStation
  Cross) is the GameCube's A, B (Circle) is B, X (Square) is X and Y (Triangle)
  is Y. To go back to the emulator's own layout, put `gamecube_core_layout=true`
  under `[controls]` in `mixup.ini`.
- **Dreamcast:** the left stick also works as the D-pad, for the many games that
  only read the D-pad. Power Stone 1 and 2, Soulcalibur and Virtual-On keep the
  stick as a real analog stick.

## If something is off
- **Switched in the middle of a fight:** press F10 right away, then keep playing.
  It forgets what fooled it. If it keeps happening, delete that game's file in
  `profiles` and run the setup again.
- **Never switches:** the learned result didn't work. Use F5/F6 to move on and
  redo the setup for that game (delete its profile file).
- **Menu replay lands on the wrong screen:** redo the menu part of setup (delete
  the profile). Don't touch the controller while a game is booting.
- **Game window black / won't start:** check that `cores` has the emulator files
  (`flycast_libretro.dll` for Dreamcast).
- **GameCube menu text shows only the first letter of each line:** the console
  font files were missing from `system/dolphin-emu/Sys/GC`. Mix-Up now puts
  Dolphin's free copies there by itself at each GameCube boot, and `mixup.log`
  says when it does.


## Fixing a game's round detection while you play

If a game misses a round end, or gives the round to the wrong player, press
**F5** (Player 1 won) or **F6** (Player 2 won) **while the KO / result is still on
screen**. It scores the round, switches games, and uses that moment to sharpen what
it learned for that game, so it gets more exact each time you correct it. A
detection now only fires when one player's result clearly reads stronger than the
other's, and `mixup.log` records every detection and correction.

## Speed

GameCube games use derailleur's speed settings (Skip EFB copy to RAM on, normal
texture cache accuracy). Every 10 seconds `mixup.log` records the real speed:
about 60 frames per second is full speed.

## Tip for the setup by hand

If a game is set up by hand (F5 / F6), pick **different characters, sides and stages** each round. The more varied the rounds, the better it learns.

## Fast loading

The first time a GameCube game loads, the program has to boot it and press through the menus (about a minute and a half). When it reaches character select it saves a checkpoint next to the game's profile (`profiles/<game>.state`). Every later load restores that checkpoint in a few seconds, then runs a random half second to 3 seconds of idle frames so each start plays out differently.

If a checkpoint ever misbehaves, delete its `.state` file (it is made again), or create a file called `NO-QUICK-LOAD.txt` next to the program to switch the feature off.

Every load is timed in `mixup.log` (next to the program): whether it booted from a checkpoint, how long it took, and how many frames it ran.

## Icon

`mixup.ico` is the exe icon (set in `fightershift.pro`); `mixup_icon.png` is the same picture used for the window and this README.
