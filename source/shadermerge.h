#pragma once
// Which shaders are listed: the built-in ones (romfs:/shaders) plus the ones you added (sdmc:/switch/shaderfun/shaders).
// A file of yours with the same path inside its folder as a built-in one (e.g. Fractals/x.frag) REPLACES the built-in one, so a
// shader you copied to the SD card to change is listed once, not twice.

#include <ctype.h>
#include <string.h>

#include <set>
#include <string>
#include <vector>

namespace shadermerge {

inline std::string lowerCopy(std::string s) {
	for (char& c : s) c = (char)tolower((unsigned char)c);
	return s;
}

// "root/Fractals/x.frag" -> "fractals/x.frag" (lower case: the SD card ignores case, romfs does not)
inline std::string relativeKey(const std::string& path, const std::string& root) {
	if (path.size() > root.size() + 1 && path.compare(0, root.size(), root) == 0 && path[root.size()] == '/') return lowerCopy(path.substr(root.size() + 1));
	return lowerCopy(path);
}

// built-in ones first (in their own order), then yours (minus nothing: yours always stay)
inline std::vector<std::string> merge(const std::vector<std::string>& builtin, const std::string& builtinRoot,
                                      const std::vector<std::string>& added, const std::string& addedRoot) {
	std::set<std::string> replaced;
	for (const std::string& p : added) replaced.insert(relativeKey(p, addedRoot));
	std::vector<std::string> list;
	list.reserve(builtin.size() + added.size());
	for (const std::string& p : builtin) {
		if (replaced.count(relativeKey(p, builtinRoot)) == 0) list.push_back(p);
	}
	list.insert(list.end(), added.begin(), added.end());
	return list;
}

} // namespace shadermerge
