// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The guards' files (app_guards.hpp): one line per counted event, the app's loads or its automatic starts. Only the
// recent ones count, and a file is replaced whole, never left half written. Pure file logic: tests/test_guard_file.cpp.
//
// A line is "<date> <boot> <lived>": the date of the event, the id of the unit's start it happened in
// (/proc/sys/kernel/random/boot_id), and 1 once that run went on for a while after it (markGuardLived), else 0.
// The car wakes the unit several times a night while it is parked (an X2 F39, #261): each wake-up loads the app and
// lasts about a minute, short of the 2 minutes that clear the guards, and the unit's date stands still at the same
// value early in each start. Counted on their dates alone, three wake-ups turned the app off until someone removed the
// file over SSH. So an event counts when its run ended early (not lived: an iDrive that went down right after loading
// the app, the unit restarted since or not), or when it happened earlier in this same start (iDrive itself restarted
// without the unit). A line of an older version, a date alone, counts as before.
//
// On a data partition full or read-only the lines go to a spare file in /tmp: enough to stop an iDrive that goes down
// again and again within one start of the unit, not a unit that restarts (guardTurn's kept).
#ifndef ENTRY_AAD_HMIAPP_GUARD_FILE_HPP
#define ENTRY_AAD_HMIAPP_GUARD_FILE_HPP

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../platform/atomic_file.hpp"

namespace evo {
namespace app {

const int kGuardDatesMax = 8;  // lines kept in a guard file: more than any guard counts
const size_t kBootIdMax = 40;  // a boot id: 36 characters

struct GuardEntry {
    long date;
    char boot[kBootIdMax];  // "" when unknown (a line of an older version, or no boot id on this unit)
    bool lived;             // its run went on for a while after the event
};

// A date within window seconds of now, on either side. The car's date can step back a little between two starts (a
// line just ahead still counts), but a line hours ahead (a date set back since, or never set) would count for ever.
// Differences in 64 bits: long is 32 bits on the car.
inline bool guardDateRecent(long date, long now, long window) {
    const long long d = static_cast<long long>(now) - static_cast<long long>(date);
    return d < window && -d < window;
}

// A boot id as the kernel gives it: hexadecimal digits and dashes, 36 characters; "" is accepted (unknown).
inline bool validBootId(const char* id) {
    const size_t n = strlen(id);
    if (n >= kBootIdMax) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        const char c = id[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-')) {
            return false;
        }
    }
    return true;
}

// Whether an event counts against the guard, the unit being in its start `boot` ("" when unknown).
inline bool guardEntryCounts(const GuardEntry& e, const char* boot) {
    return !e.lived || (boot[0] && !strcmp(e.boot, boot));
}

// One line into e; false when it is not one (a line cut by a power loss, text).
inline bool parseGuardLine(const char* line, GuardEntry& e) {
    char* end = nullptr;
    errno = 0;
    const long date = strtol(line, &end, 10);
    if (end == line || errno != 0) {
        return false;
    }
    e.date = date;
    e.boot[0] = '\0';
    e.lived = false;
    if (*end == '\n' || *end == '\0') {
        return true;  // a date alone: a line of an older version
    }
    char boot[kBootIdMax + 1];
    int lived = -1;
    char rest = 0;
    if (*end != ' ' || sscanf(end, " %40s %d%c", boot, &lived, &rest) < 2 || (rest != 0 && rest != '\n') ||
        (lived != 0 && lived != 1) || !validBootId(boot)) {
        return false;
    }
    if (strcmp(boot, "-") != 0) {  // "-": written for an unknown start
        memcpy(e.boot, boot, strlen(boot) + 1);
    }
    e.lived = lived == 1;
    return true;
}

// The lines of path whose date is recent, at most kGuardDatesMax, into entries; how many. A missing file counts
// nothing, and neither does a line that is not one, nor a link or a file of another user (/tmp is open to all).
inline int readGuardEntries(const char* path, long now, long window, GuardEntry* entries) {
    char text[4096];  // far more than kGuardDatesMax lines
    const ssize_t size = readRegularTextFile(path, text, sizeof(text), true);
    int n = 0;
    for (char* line = text; size > 0 && line < text + size && n < kGuardDatesMax;) {
        char* const end = static_cast<char*>(memchr(line, '\n', static_cast<size_t>(text + size - line)));
        if (end) {
            *end = '\0';
        }
        GuardEntry e;
        if (parseGuardLine(line, e) && guardDateRecent(e.date, now, window)) {
            entries[n++] = e;
        }
        line = end ? end + 1 : text + size;
    }
    return n;
}

// Replaces path with entries, one per line: written beside it, synced, then renamed over it, so a power loss leaves
// either the old file or the new one. False when it could not be written (the old one then stays as it was).
inline bool writeGuardEntries(const char* path, const GuardEntry* entries, int n) {
    char tmp[256];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= static_cast<int>(sizeof(tmp))) {
        return false;
    }
    char text[kGuardDatesMax * (24 + kBootIdMax + 4)];
    int len = 0;
    for (int i = 0; i < n && i < kGuardDatesMax; ++i) {
        const GuardEntry& e = entries[i];
        len +=
            snprintf(text + len, sizeof(text) - len, "%ld %s %d\n", e.date, e.boot[0] ? e.boot : "-", e.lived ? 1 : 0);
    }
    unlink(tmp);  // left by a power loss, or put there by another program
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        return false;
    }
    bool ok = true;
    for (int done = 0; ok && done < len;) {
        const ssize_t w = write(fd, text + done, static_cast<size_t>(len - done));
        if (w > 0) {
            done += static_cast<int>(w);
        } else if (w < 0 && errno == EINTR) {
            continue;
        } else {
            ok = false;
        }
    }
    ok = fsync(fd) == 0 && ok;
    ok = close(fd) == 0 && ok;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    // The rename itself on the flash, before the app this line counts can bring the unit down.
    char* const slash = strrchr(tmp, '/');
    if (slash && slash != tmp) {
        *slash = '\0';
        const int dir = open(tmp, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dir >= 0) {
            fsync(dir);
            close(dir);
        }
    }
    return true;
}

// One turn of a guard (max: kGuardDatesMax at most), the unit being in its start `boot` ("" when unknown): true while
// fewer than max recent lines count (guardEntryCounts), this event then added to them and the others dropped; false at
// max, the file left as it is. *counted: how many counted. When path cannot be written, every line goes to spare
// instead (nullptr: none), which then stands for path until path can be written again. *kept: path holds this event, so
// that it still counts if the unit restarts; when it does not, the caller says what may go on.
inline bool guardTurn(const char* path, long now, long window, int max, const char* boot, int* counted,
                      const char* spare = nullptr, bool* kept = nullptr) {
    GuardEntry entries[kGuardDatesMax];
    int n = spare ? readGuardEntries(spare, now, window, entries) : 0;
    if (n == 0) {
        n = readGuardEntries(path, now, window, entries);
    }
    int counting = 0;
    for (int i = 0; i < n; ++i) {
        if (guardEntryCounts(entries[i], boot)) {
            entries[counting++] = entries[i];
        }
    }
    *counted = counting;
    if (counting >= max || counting >= kGuardDatesMax) {
        return false;
    }
    GuardEntry& e = entries[counting++];
    e.date = now;
    e.boot[0] = '\0';
    if (validBootId(boot)) {
        memcpy(e.boot, boot, strlen(boot) + 1);
    }
    e.lived = false;
    const bool written = writeGuardEntries(path, entries, counting);
    if (spare && written) {
        unlink(spare);
    } else if (spare) {
        writeGuardEntries(spare, entries, counting);
    }
    if (kept) {
        *kept = written;
    }
    return true;
}

// The events of this start `boot` lived: their run went on long enough after them. Nothing when the start is unknown
// (its lines could not be told from the others) or the file has none of them. False only when it could not be written.
inline bool markGuardLived(const char* path, const char* boot) {
    if (!boot[0] || !validBootId(boot)) {
        return true;
    }
    GuardEntry entries[kGuardDatesMax];
    const long kAnyDate = 0x7fffffffL;  // every line, whatever its date: only rewritten, never counted here
    const int n = readGuardEntries(path, 0, kAnyDate, entries);
    bool changed = false;
    for (int i = 0; i < n; ++i) {
        if (!entries[i].lived && !strcmp(entries[i].boot, boot)) {
            entries[i].lived = true;
            changed = true;
        }
    }
    return !changed || writeGuardEntries(path, entries, n);
}

}  // namespace app
}  // namespace evo

#endif
