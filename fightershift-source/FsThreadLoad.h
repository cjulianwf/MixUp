#ifndef FS_THREAD_LOAD_H
#define FS_THREAD_LOAD_H

#include <QString>

/* How busy each thread of Mix-Up was since the last call, as a share of one
 * processor core, for the speed lines in mixup.log. It shows which thread
 * holds a slow game back: Dolphin's "CPU thread" (the emulated GameCube
 * processor) or Mix-Up's emulator loop (in dual core, Dolphin draws the
 * graphics there). Windows only; elsewhere it returns an empty string.
 * The first call after reset only takes the starting point. */
QString fs_thread_load_report(bool reset = false);

#endif
