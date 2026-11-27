#pragma once
// The rules of the automatic USB scan (Settings: "Scan USB drives when connected"), kept apart from the threads so they can be tested:
//  - only drives that were scanned completely before are scanned automatically (the first scan of a drive is the user's choice)
//  - one automatic try per connection of a drive (unplugging it and plugging it in again counts as a new connection)
//  - drives are done one at a time

#include <stdint.h>
#include <string.h>

#include <set>
#include <string>
#include <vector>

namespace usbauto {

struct Connected { std::string id, mount; };          // a drive that is plugged in ("ums0:")
struct KnownDrive { std::string id; int64_t lastScan; }; // a drive in the database (lastScan 0 = never scanned completely)

struct Decision {
	int scanIndex = -1;                 // index into 'connected' of the drive to scan now, or -1
	std::vector<int> leftAlone;         // connected drives that were not scanned before: not touched (the caller can log it)
};

// 'handled' = the drives dealt with during their current connection. It is updated here: drives that are no longer connected are
// forgotten, the ones looked at now are added.
inline Decision pick(const std::vector<Connected>& connected, const std::vector<KnownDrive>& known, std::set<std::string>& handled) {
	Decision d;
	for (auto it = handled.begin(); it != handled.end();) {
		bool still = false;
		for (const Connected& c : connected) if (c.id == *it) { still = true; break; }
		it = still ? std::next(it) : handled.erase(it);
	}
	for (size_t i = 0; i < connected.size(); i++) {
		if (handled.count(connected[i].id)) continue;
		bool scannedBefore = false;
		for (const KnownDrive& k : known) if (k.id == connected[i].id && k.lastScan > 0) { scannedBefore = true; break; }
		handled.insert(connected[i].id); // one try per connection, whatever happens next
		if (!scannedBefore) { d.leftAlone.push_back((int)i); continue; }
		d.scanIndex = (int)i;
		break; // one drive at a time: the others are looked at after this scan has finished
	}
	return d;
}

// Is 'path' (what the player plays: "ums0:/Music/a.mp3", or a stable "usb://<id>/Music/a.mp3") on this drive?
inline bool pathOnDrive(const std::string& path, const std::string& mount, const std::string& driveId) {
	if (path.empty()) return false;
	if (!mount.empty() && path.size() > mount.size() && path.compare(0, mount.size(), mount) == 0 && path[mount.size()] == '/') return true; // "ums1:" is not "ums10:"
	const std::string stable = "usb://" + driveId + "/";
	return !driveId.empty() && path.compare(0, stable.size(), stable) == 0;
}

} // namespace usbauto
