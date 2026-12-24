#ifndef FS_THREAD_LOAD_H
#define FS_THREAD_LOAD_H

#include <QString>

/* How busy each thread of Mix-Up was since the last request, as a share of one
 * processor core, for the speed lines in mixup.log. It shows which thread
 * holds a slow game back: Dolphin's "CPU thread" (the emulated GameCube
 * processor) or Mix-Up's emulator loop (in dual core, Dolphin draws the
 * graphics there). It also has the processor's clock and how long the report
 * itself took. Call both from the emulator loop; neither ever waits.
 * ask: have a report made, on a thread of its own at low priority. With reset it
 * only takes the starting point.
 * take: the report asked for, once it is ready; an empty string until then.
 * Windows only; elsewhere there is never a report. */
void fs_thread_load_ask(bool reset = false);
QString fs_thread_load_take();

/* In dual core Dolphin keeps two threads busy: its "CPU thread" and the thread
 * that runs the emulator loop, where it draws the graphics. Windows can prefer
 * the same processor for both, and a fight in Def Jam then drops from 60 to
 * about 45 fps on a six core processor. This gives each of them a physical core
 * of its own. Call it from the emulator loop about once a second: it does the
 * work once per game start, then only checks that the thread is still there.
 * Returns a line for mixup.log when there is something to say. Windows only.
 * named: the other thread is Dolphin's, which has a name. LRPS2 (PlayStation 2)
 * has two and names neither, so with false the core's two busiest threads are
 * found by measuring them for a few seconds. */
QString fs_place_threads(bool named);

#endif
