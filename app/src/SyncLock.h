// SPDX-License-Identifier: MIT
// Keeps the app and its background program from syncing at the same time.
#ifndef SYNCLOCK_H
#define SYNCLOCK_H

// path: a file in a folder both programs can write.
// False if another live process holds the lock. A lock left behind by a process
// that was killed, or older than ten minutes, is taken over.
bool syncLockAcquire(const char *path);
// Removes the lock only if this process holds it.
// Call now and then while holding the lock, because after ten minutes others may take
// it, e.g. if the system froze this process. False if that has happened.
bool syncLockRefresh(const char *path);
void syncLockRelease(const char *path);

#endif
