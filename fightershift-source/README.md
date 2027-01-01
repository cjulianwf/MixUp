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
   Dreamcast: .chd .cdi .gdi   PlayStation: .chd .cue/.bin .pbp .m3u
   PlayStation 2: .iso .chd .cso .zso). `roms/README.txt` lists games to try.
   PlayStation needs a PS1 BIOS (a 512 KB file such as `scph5501.bin`) and
   PlayStation 2 needs a PS2 BIOS (a 4 MB file). Drop them in the **bios**
   folder and Mix-Up puts them in the right place. Dump them from your own
   console.
3. Run **MixUp.exe**, set up a **New match** and pick your games.

### Playing a match
* **New match**: choose *First to* (5 to 100), how many games go in the pool
  (an even number, so each player picks half), and how you pick: *Take turns*
  (P1 picks, then P2; a taken game is off the board) or *Blind picks* (both
  pick at once, hidden until the reveal; a game both picked goes to one player
  on a coin flip and the other picks again).
* **Game picks**: box art for every game, search, console tabs, and *Ready to
  play only*, which hides games that still need their one-time setup.
  **Random Select**, the first tile (or X), adds a mystery game from the
  console tab you're on: pick it as often as you like, up to all your picks.
  Only games that are set up, never the same one twice, and nobody sees which
  until its turn comes.
* **Ready up**: each game waits, paused at character select, until both
  players press A (or starts after 5 seconds; see Settings). Each side shows
  that player's controller with the buttons the game uses lit up.
* The score shows for a few seconds as each game starts, then gets out of the
  way. When someone reaches the target: the match winner, match wins,
  every game of the match, and Rematch / New picks / Change target / Menu.
* The match is saved after every game (`match.json`): if Mix-Up closes
  mid-match, **New match** offers to pick it up where it left off.
* **Settings**: the look (Midnight or Arcade, same screens and options in
  both), controllers and a button test, Swap P1 and P2, the button guide
  (every time or never), how games start, button pictures, and defaults for a
  new match. Everything works with a controller, the keyboard or the mouse.

### Saves / unlocks (optional)
Drop save files in the **saves** folder and start Mix-Up: they're put in the
right place by themselves (GameCube .gci .gcs .sav, Wii unpacked save folders,
Dreamcast .dci .vmi+.vms .vmu, N64 .eep .sra .fla .mpk .srm named like the
game). The Log page lists what was added. `saves/README.txt` has the details.

### Box art (optional)
Put a picture of each game's box in the **boxart** folder, named like the game
(for example `Soulcalibur II.png` or `Soulcalibur II (USA).jpg`; .png .jpg .jpeg
.bmp .webp). The game picks screen shows it on that game's tile. Games with no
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
  Z - Budokai, Dragon Ball Z - Budokai 2, DreamWorks Shrek - SuperSlam,
  Godzilla - Destroy All Monsters Melee, Gotcha Force, Marvel Nemesis - Rise
  of the Imperfects, Mortal Kombat - Deadly Alliance, Mortal Kombat -
  Deception, Naruto - Clash of Ninja, Naruto - Clash of Ninja 2, Rave Master,
  Soulcalibur II, Super Smash Bros. Melee, TMNT - Mutant Melee, Ultimate
  Muscle - Legends vs. New Generation, Viewtiful Joe - Red Hot Rumble, X-Men -
  Next Dimension, Zatch Bell! Mamodo Battles, Zoids - Battle Legends.
* Wii: Castlevania Judgment, Dragon Ball Z - Budokai Tenkaichi 3, Guilty Gear
  XX Accent Core Plus, Mortal Kombat - Armageddon, Naruto - Clash of Ninja
  Revolution, Naruto - Clash of Ninja Revolution 2, Naruto Shippuden - Clash of
  Ninja Revolution 3, Super Smash Bros. Brawl, Tatsunoko vs. Capcom - Ultimate
  All-Stars.
* N64: Bio F.R.E.A.K.S., ClayFighter - Sculptor's Cut, ClayFighter 63 1-3, Dark
  Rift, Deadly Arts, Dual Heroes, Fighters Destiny, Flying Dragon, G.A.S.P!!
  Fighters' NEXTream, Killer Instinct Gold, Mace - The Dark Age, Mortal Kombat
  4, Mortal Kombat Trilogy, Rakugakids, Super Smash Bros., The Powerpuff Girls
  - Chemical X-Traction, Tom and Jerry in Fists of Furry, Transformers - Beast
  Wars Transmetals, Xena - Warrior Princess - The Talisman of Fate.
* Dreamcast: Capcom vs. SNK, Cyber Troopers - Virtual-On - Oratorio Tangram,
  Dead or Alive 2, Fatal Fury - Mark of the Wolves, Fighting Vipers 2, JoJo's
  Bizarre Adventure, Marvel vs. Capcom - Clash of Super Heroes, Marvel vs.
  Capcom 2 - New Age of Heroes, Mortal Kombat Gold, Plasma Sword - Nightmare of
  Bilstein, Power Stone, Power Stone 2, Project Justice, Psychic Force 2012,
  Soulcalibur, Street Fighter Alpha 3, Street Fighter III - 3rd Strike, Street
  Fighter III - Double Impact, Tech Romancer, Virtua Fighter 3tb.
* PlayStation (new, not tried yet): Battle Arena Toshinden, Bloody Roar, Bloody
  Roar II, BoomBots, Bushido Blade 2, Cardinal Syn, Darkstalkers - The Night
  Warriors, Darkstalkers 3, Dead or Alive, Destrega, Dragon Ball GT - Final
  Bout, Dragon Ball Z - Ultimate Battle 22, Dynasty Warriors, Ehrgeiz - God
  Bless the Ring, Evil Zone, Fatal Fury - Wild Ambition, Fighter Maker, Guilty
  Gear, Gundam Battle Assault, Inuyasha - A Feudal Fairy Tale, Kensei - Sacred
  Fist, Killing Zone, Marvel Super Heroes, Marvel Super Heroes vs. Street
  Fighter, Mortal Kombat 3, Pocket Fighter, Psychic Force, Rise 2 -
  Resurrection, Rival Schools - United by Fate, Robo Pit, Samurai Shodown -
  Warriors Rage, Samurai Shodown III - Blades of Blood, Shaolin, Soul Blade,
  Star Gladiator - Episode I - Final Crusade, Star Wars - Masters of Teras
  Kasi, Street Fighter - The Movie, Street Fighter Alpha - Warriors' Dreams,
  Street Fighter Alpha 2, Street Fighter Collection 2, Street Fighter EX Plus
  Alpha, Street Fighter EX2 Plus, Tekken, Tekken 2, Tekken 3, The King of
  Fighters '95, Tobal No. 1, Toshinden 4, Vs.,
  Wu-Tang - Shaolin Style, X-Men - Children of the Atom, X-Men - Mutant
  Academy, X-Men - Mutant Academy 2, Zero Divide, Zero Divide 2 - The Secret
  Wish.
  Added from public codes on 31 December 2026, not played yet: Digimon Rumble
  Arena, Galaxy Fight, Gundam Battle Assault 2, International Karate +, Iron &
  Blood - Warriors of Ravenloft, Primal Rage, Real Bout Fatal Fury, Street
  Fighter Collection, Warpath - Jurassic Park, X-Men vs. Street Fighter, Yusha
  - Heaven's Gate.
* PlayStation 2 (new, not tried yet): All-Star Fighters, Arcana Heart, Bloody
  Roar 4, Capcom Fighting Evolution, Dragon Ball Z - Budokai 3, Dragon Ball Z -
  Infinite World, Fight Club, Fighting Fury, Godzilla - Save the Earth, Hyper
  Street Fighter II - The Anniversary Edition, MTV Celebrity Deathmatch, Naruto
  - Ultimate Ninja 3, Naruto Shippuden - Ultimate Ninja 4, Naruto Shippuden -
  Ultimate Ninja 5, NeoGeo Battle Coliseum, Saint Seiya - The Sanctuary, SNK
  vs. Capcom - SVC Chaos, Soulcalibur III, Super Dragon Ball Z, Tekken 4,
  Tekken 5, Tekken Tag Tournament, The King of Fighters '98 - Ultimate Match,
  The King of Fighters 2002 - Challenge to Ultimate Battle, The King of
  Fighters XI,
  Virtua Fighter 4, Virtua Fighter 4 - Evolution, War of the Monsters, and the
  PS2 versions of Digimon Rumble Arena 2, One Piece - Grand
  Adventure, One Piece - Grand Battle and Tom and Jerry in War of the Whiskers.
  Added from public codes on 31 December 2026, not played yet: Dragon Ball Z -
  Budokai Tenkaichi 2, Guilty Gear Isuka, Guilty Gear X2, Inuyasha - Feudal
  Combat, Kengo - Master of Bushido, Mobile Suit Gundam - Federation vs. Zeon,
  Onimusha - Blade Warriors, Saint Seiya - The Hades, Street Fighter EX3, The
  Grim Adventures of Billy & Mandy.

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
| F8 | playing | This game starts in the wrong place (a menu): delete its quick start and set it again with F9 at character select |
| F5 / F6 | playing | Score the round by hand and switch. Also corrects the game's learned result: use it when a round end was missed, or right after it credited the wrong player |
| F11 | any | Fullscreen |
| F1 / F2 | any | Emulator options / controller setup (QRetro's own menus) |

## Controls
- **GameCube:** each face button does what its label says: Xbox A (PlayStation
  Cross) is the GameCube's A, B (Circle) is B, X (Square) is X and Y (Triangle)
  is Y. To go back to the emulator's own layout, put `gamecube_core_layout=true`
  under `[controls]` in `mixup.ini`. Mortal Kombat - Deadly Alliance only moves
  with the D-pad, so there the left stick also works as the D-pad.
- **Dreamcast:** the left stick also works as the D-pad, for the many games that
  only read the D-pad. Power Stone 1 and 2 and Soulcalibur keep the stick as
  a real analog stick. Virtual-On moves with the D-pad and turns with the analog
  stick, so there the left stick moves and the right stick turns.
- **PlayStation and PlayStation 2:** buttons go by position, like a real
  PlayStation pad: the bottom face button is Cross, right is Circle, left is
  Square and top is Triangle (Xbox A / B / X / Y), the shoulders are L1 / R1
  and the triggers L2 / R2. The left stick also works as the D-pad. On PS2 a
  face button press counts as a full press (the PS2's buttons are pressure
  sensitive). Godzilla - Save the Earth / Unleashed, DBZ Budokai 3, Budokai
  Tenkaichi 1 and 2, Infinite World, Super Dragon Ball Z, Billy & Mandy and the
  Saint Seiya games keep the stick as a real analog stick.
- **Where the left stick also works as the D-pad**, the stick and the D-pad
  press at the same moment, so a game that reads both counts one push once.

## If something is off
- **A game starts in a menu instead of character select:** press F8. It
  restarts from the beginning; get to character select and press F9.
- **Switched in the middle of a fight:** press F10 right away, then keep playing.
  It forgets what fooled it. If it keeps happening, delete that game's file in
  `profiles` and run the setup again.
- **Never switches:** the learned result didn't work. Use F5/F6 to move on and
  redo the setup for that game (delete its profile file).
- **Menu replay lands on the wrong screen:** redo the menu part of setup (delete
  the profile). Don't touch the controller while a game is booting.
- **Game window black / won't start:** check that `cores` has the emulator files
  (`flycast_libretro.dll` for Dreamcast, `swanstation_libretro.dll` for
  PlayStation, `pcsx2_libretro.dll` for PlayStation 2) and, for the two
  PlayStations, that the BIOS is in place: Mix-Up says which folder it
  looked in.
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

GameCube and Wii games keep two threads busy. Mix-Up gives each one a processor
core of its own, because Windows sometimes prefers the same core for both, which
slowed Def Jam to about 45 frames per second. PlayStation 2 games keep three
threads busy, and each gets its own core in the same way a few seconds after the
game starts. `mixup.log` has a `threads:` line
at each game start. To leave the choice to Windows, put `thread_placement=off`
under `[performance]` in `mixup.ini`.

## Tip for the setup by hand

If a game is set up by hand (F5 / F6), pick **different characters, sides and stages** each round. The more varied the rounds, the better it learns.

## Fast loading

The first time a GameCube, Dreamcast, PlayStation or PlayStation 2 game loads, the program has to boot it and press through the menus (about a minute and a half). When it reaches character select it saves a checkpoint next to the game's profile (`profiles/<game>.state`). Every later load restores that checkpoint in a few seconds, then runs a random half second to 3 seconds of idle frames so each start plays out differently.

If a checkpoint ever misbehaves, delete its `.state` file (it is made again), or create a file called `NO-QUICK-LOAD.txt` next to the program to switch the feature off.

Every load is timed in `mixup.log` (next to the program): whether it booted from a checkpoint, how long it took, and how many frames it ran.

## Icon

`mixup.ico` is the exe icon (set in `fightershift.pro`); `mixup_icon.png` is the same picture used for the window and this README.
