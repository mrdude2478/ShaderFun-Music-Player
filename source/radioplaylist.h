#pragma once
// Many station addresses are not the stream itself but a small playlist (.pls / .m3u) that names it. This finds the stream in such a
// playlist. HLS playlists (#EXT-X-...) list pieces of a stream that is cut into files: not supported, and said so.

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include <string>

namespace radioplaylist {

inline std::string lowerCase(std::string s) {
	for (char& c : s) c = (char)tolower((unsigned char)c);
	return s;
}
inline std::string trimmed(const std::string& s) {
	size_t a = 0, b = s.size();
	while (a < b && (unsigned char)s[a] <= ' ') a++;
	while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
	return s.substr(a, b - a);
}
inline bool isHttpUrl(const std::string& u) {
	const std::string l = lowerCase(u.substr(0, 8));
	return l.compare(0, 7, "http://") == 0 || l.compare(0, 8, "https://") == 0;
}

// the path of an address without ?query and #fragment ("http://h:80/live.pls?x=1" -> "/live.pls")
inline std::string pathOf(const std::string& url) {
	size_t s = url.find("://");
	s = (s == std::string::npos) ? 0 : s + 3;
	const size_t slash = url.find('/', s);
	if (slash == std::string::npos) return std::string();
	size_t e = url.find_first_of("?#", slash);
	return url.substr(slash, e == std::string::npos ? std::string::npos : e - slash);
}

inline bool looksLikePlaylistUrl(const std::string& url) {
	const std::string p = lowerCase(pathOf(url));
	auto ends = [&](const char* x) { const size_t n = strlen(x); return p.size() >= n && p.compare(p.size() - n, n, x) == 0; };
	return ends(".pls") || ends(".m3u") || ends(".m3u8");
}

inline bool isPlaylistContentType(const std::string& contentType) {
	const std::string c = lowerCase(trimmed(contentType.substr(0, contentType.find(';'))));
	return c == "audio/x-scpls" || c == "audio/scpls" || c == "application/pls+xml" || c == "audio/x-mpegurl" || c == "audio/mpegurl" ||
		c == "application/x-mpegurl" || c == "application/vnd.apple.mpegurl" || c == "audio/m3u" || c == "audio/x-m3u";
}

// "ref" as found in a playlist, made absolute against the address the playlist came from
inline std::string resolveUrl(const std::string& base, const std::string& ref) {
	if (isHttpUrl(ref)) return ref;
	const size_t scheme = base.find("://");
	if (scheme == std::string::npos) return ref;
	const std::string proto = base.substr(0, scheme + 1); // "http:"
	if (ref.compare(0, 2, "//") == 0) return proto + ref;
	const size_t hostEnd = base.find('/', scheme + 3);
	const std::string origin = hostEnd == std::string::npos ? base : base.substr(0, hostEnd);
	if (!ref.empty() && ref[0] == '/') return origin + ref;
	std::string dir = base.substr(0, base.find_first_of("?#"));
	const size_t lastSlash = dir.find_last_of('/');
	dir = (lastSlash == std::string::npos || lastSlash < scheme + 3) ? origin + "/" : dir.substr(0, lastSlash + 1);
	return dir + ref;
}

enum ParseResult { PL_OK, PL_HLS, PL_NONE, PL_BAD_SCHEME };

// The first usable stream address in a playlist (PLS: File1=..., M3U: the first line that is not a comment).
inline ParseResult parse(const std::string& body, const std::string& baseUrl, std::string& streamUrl) {
	streamUrl.clear();
	bool sawOther = false;
	size_t pos = 0;
	while (pos <= body.size()) {
		size_t e = body.find('\n', pos);
		if (e == std::string::npos) e = body.size();
		std::string line = trimmed(body.substr(pos, e - pos));
		pos = e + 1;
		if (line.empty()) continue;
		if (line.compare(0, 7, "#EXT-X-") == 0) return PL_HLS; // HLS: the stream is cut into little files
		if (line[0] == '#' || line[0] == '[') continue;
		std::string candidate;
		const std::string low = lowerCase(line.substr(0, 6));
		if (low.compare(0, 4, "file") == 0) { // PLS: File1=http://...
			size_t i = 4;
			while (i < line.size() && isdigit((unsigned char)line[i])) i++;
			const size_t eq = line.find('=', i);
			if (i == 4 || eq == std::string::npos || eq != i) continue;
			candidate = trimmed(line.substr(eq + 1));
		}
		else if (line.find('=') != std::string::npos && line.find("://") == std::string::npos) {
			continue; // some other PLS key (Title1=, Length1=, NumberOfEntries=, Version=)
		}
		else candidate = line; // M3U
		if (candidate.empty()) continue;
		if (candidate.find("://") != std::string::npos && !isHttpUrl(candidate)) { sawOther = true; continue; } // rtsp://, mms://...
		const std::string url = resolveUrl(baseUrl, candidate);
		if (isHttpUrl(url)) { streamUrl = url; return PL_OK; }
	}
	return sawOther ? PL_BAD_SCHEME : PL_NONE;
}

// what to tell the user
inline const char* explain(ParseResult r) {
	switch (r) {
	case PL_HLS: return "This station uses HLS (a stream cut into files), which is not supported";
	case PL_BAD_SCHEME: return "The playlist only has addresses that are not http or https";
	case PL_NONE: return "The playlist has no stream address in it";
	default: return "";
	}
}

} // namespace radioplaylist
