#pragma once
// At which size a shader is drawn, from the folders it is in (see the README, "Resolution and low-res shaders"):
//   base size  = 1920x1080 docked (Settings: "Resolution when docked"), otherwise 1280x720 (or the screen, when that is smaller)
//   "lowres"   folder: half the width and height of the size below
//   "720p"     folder: 1280x720 whenever the base size is bigger (so it ignores the 1080p setting); never enlarged
// A shader in both gets half of 720p: 640x360.

#include <ctype.h>
#include <string.h>

#include <string>

namespace rendersize {

// true when one of the FOLDERS in the path (not the file name) starts with 'prefix' (given in lower case; capitals do not matter)
inline bool inFolderStartingWith(const std::string& path, const char* prefix) {
	const size_t n = strlen(prefix);
	const size_t fileStart = path.find_last_of('/');
	if (fileStart == std::string::npos) return false;
	size_t pos = 0;
	while (pos < fileStart) {
		size_t slash = path.find('/', pos);
		if (slash == std::string::npos || slash > fileStart) break;
		std::string part = path.substr(pos, slash - pos);
		for (char& c : part) c = (char)tolower((unsigned char)c);
		if (part.compare(0, n, prefix) == 0) return true;
		pos = slash + 1;
	}
	return false;
}

inline bool isLowRes(const std::string& path) { return inFolderStartingWith(path, "lowres"); }
inline bool is720p(const std::string& path) { return inFolderStartingWith(path, "720p"); }

inline void sizeFor(int baseW, int baseH, bool lowres, bool res720, int& w, int& h) {
	w = baseW;
	h = baseH;
	if (res720 && (w > 1280 || h > 720)) { w = 1280; h = 720; }
	if (lowres) { w = (w + 1) / 2; h = (h + 1) / 2; }
}

// Where a shader of size w x h is drawn first (before it is stretched over the screen): the image of the base size, the one of half
// that size, or one of the two "extra" images (made when needed; at most two different sizes ever occur).
enum Target { TARGET_BASE, TARGET_HALF, TARGET_EXTRA };
inline Target targetFor(int baseW, int baseH, int w, int h) {
	if (w == baseW && h == baseH) return TARGET_BASE;
	if (w == (baseW + 1) / 2 && h == (baseH + 1) / 2) return TARGET_HALF;
	return TARGET_EXTRA;
}

} // namespace rendersize
