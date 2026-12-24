#ifndef FS_LOG_H
#define FS_LOG_H

#include <QString>

/* Adds a finished line (with its time) to mixup.log, next to the program. The
 * line is only queued here: a thread of its own opens the file and writes, so
 * a busy disk or an antivirus check never holds up the window or a game. Lines
 * keep the order they were queued in, and what is still queued is written
 * before Mix-Up ends. Safe to call from any thread. */
void fs_log_write(const QString &line);

#endif
