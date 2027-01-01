# Running a PS2 game in the container (made for All-Star Fighters)
1. Core, same commit as Juju's pcsx2_libretro.dll (v2.0.0-e101b841):
   git clone --depth 1 https://github.com/libretro/ps2; cd ps2
   git fetch --shallow-since=2026-12-08 origin; git checkout e101b841; git submodule update --init --depth 1
   apt-get update; apt-get install -y ninja-build libgl-dev libegl-dev libgl1-mesa-dri libegl-mesa0
   cmake -B b -GNinja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DLIBRETRO=ON -DDISABLE_ADVANCE_SIMD=ON -DUSE_VULKAN=ON -DUSE_OPENGL=ON; ninja -C b   (about 80 s)
2. BIOS and memory cards: device_stage_files from MixUp-windows\system\pcsx2\{bios,memcards}; copy to sys/pcsx2/{bios,memcards}, writable.
   Keep the BIOS and the disc out of /mnt/project-files.
3. fe.c: gcc -g -O1 -w -D_GNU_SOURCE -I ps2/libretro/libretro-common/include fe.c -o fe -ldl -lrt -lEGL -lGL
   NOGL=1 pcsx2_bios=ps2-0230a-20080220.bin pcsx2_sw_renderer_threads=1 ./fe core.so game.iso sys < commands   (the "drv.sh" wrapper sets the BIOS)
   Options are read from environment variables named like the core option.
   Commands: run N | load F | save F | tap PORT MASK [frames] | pad PORT MASK | stick PORT X Y | shot F.ppm | ram F (32 MB EE RAM) |
   r32 ADDR [n] | w8/w32 ADDR VALUE | watch ADDR LEN (prints every changed byte) | nowatch | thr x | prof 1/0 | dump F | gl0 x | gl FRAMES
   Mask bits are libretro joypad ids (Cross 1, Square 2, Select 4, Start 8, Up 16, Down 32, Left 64, Right 128, Circle 256, Triangle 512).
   ALWAYS "run 130" first, then "load" Juju's quick start (profiles\<game>.state loads as is: character select).
4. Method: RAM dumps before/after hits give health; write health near 0, land a hit, watch around the match object for the result.
   Check P1 win, P2 win, time up, double KO, draw, next round.
5. tmain.cpp + bt.sh: runs Mix-Up's real FsGame on Xvfb with the game file, pokes health, and prints the winner it calls.
   Build Mix-Up first with qmake6/make and SDL3_PATH set.
MODE2/2352 .bin discs: ext.py makes a plain .iso.
