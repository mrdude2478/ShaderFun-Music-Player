#pragma once
// Scans a connected USB drive into the database (db.h): every music file gets a row with its tags, marked with the
// drive's id (see usbdrive.h). The drive is read like any local folder, so tags are read right away, in the same pass.
// Files that did not change since the last scan are not read again; files that are gone are removed when a scan has
// visited every folder. Every scan is noted in usbscan.log.

#include <string>

namespace usbscan {

bool start(const std::string& mount);   // mount like "ums0:". false when it cannot start

// Automatic scan (Settings: "Scan USB drives when connected", off unless switched on): poll() starts a scan of a drive when it is
// connected (or already is when the app starts), but only a drive that was scanned completely before: the first scan of a drive is
// the user's choice. An automatic scan waits while a song plays from the drive it is scanning, so it never competes with playback.
// It is quiet when it finds nothing new. The rules are in usbautoscan.h.
bool autoEnabled();
void setAutoEnabled(bool on);
void cancel();
bool running();
std::string status();                   // "1234 songs in 87 folders so far" (and says so when an automatic scan is waiting for a song to end)
void poll();                            // call once per frame: starts automatic scans, and shows a message when a scan has finished
void shutdown();                        // call before the drive interface and the database are shut down

} // namespace usbscan
