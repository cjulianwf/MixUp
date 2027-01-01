# Mix-Up's PS2 core

`pcsx2_libretro.dll.zip` is libretro's LRPS2 (PCSX2) at commit `e101b841`, the
version Mix-Up has used since build 91, plus `shino-palette.patch`. Licence:
GPL-3.0-or-later, source https://github.com/libretro/ps2. It is built by the
workflow on the `ps2-core` branch, with the compiler and settings libretro uses.

`shino-palette.patch`: in Naruto Shippuden - Ultimate Ninja 5, Shino's insects
were a solid brown blob with the OpenGL renderer. The game puts a 16 colour
palette where a small blurred copy of the screen was. LRPS2 marked the wrong
place in that copy as overwritten, so it took the palette's colours from the
old picture. Tests: LRPS2's own `tests/gstctranslate`, extended in the patch.

To change the core: build a new one, replace the zip, and add its MD5 to the PS2
group in `FsGame::compatibleCoreStamps()` only after checking that it loads the
quick starts of the builds already there.
