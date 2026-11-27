#pragma once
// "Recently added": the newest songs of the whole catalogue (SD card, network share and USB drives), newest first.
//
// "Newest" is the time a scan first saw the song (tracks.first_seen in library.db). Songs that came in with the same scan
// (the very first scan of a library, or a folder copied over in one go) are put in order of the file's modified time, so the
// first scan of a big library does not simply show it in a random order.
//
// Setting (config.ini): recent_count = how many songs the page shows (default 20, see Settings).

#include <stdint.h>
#include <string>
#include <vector>

namespace recent {

struct Entry {
	std::string path;          // how to play it (a USB song as usb://<drive id>/..., see usbdrive.h)
	std::string title, artist, album;
	int64_t added = 0;         // seconds since 1970: when the song was first found
};

const int CHOICES[] = { 10, 20, 30, 40, 50, 75, 100 };   // what Settings cycles through
const int CHOICE_COUNT = (int)(sizeof(CHOICES) / sizeof(CHOICES[0]));
const int DEFAULT_COUNT = 20;

int count();                     // the setting, always one of CHOICES
void setCount(int n);            // saved at once
int nextCount();                 // the choice after the current one (wraps around)

// The newest songs, newest first, at most count() of them (the same song on two sources is listed once).
// Runs the query on the database thread and waits for it: call it from the main thread when a page is opened, not every frame.
std::vector<Entry> list();

} // namespace recent
