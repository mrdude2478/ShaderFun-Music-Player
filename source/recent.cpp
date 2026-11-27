#include "recent.h"
#include "db.h"
#include "player.h"

#include <sqlite3.h>
#include <unordered_set>

namespace recent {
namespace {

std::string col(sqlite3_stmt* st, int i) {
	const unsigned char* t = sqlite3_column_text(st, i);
	return t ? std::string((const char*)t) : std::string();
}

std::string lowerAscii(std::string s) {
	for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
	return s;
}

// the file name without its folder and extension, for songs that have no title tag (yet)
std::string fileTitle(const std::string& path) {
	const size_t slash = path.rfind('/');
	std::string f = slash == std::string::npos ? path : path.substr(slash + 1);
	const size_t dot = f.rfind('.');
	if (dot != std::string::npos && dot > 0) f.resize(dot);
	return f;
}

} // namespace

int count() {
	const int n = player::configInt("recent_count", DEFAULT_COUNT);
	for (int i = 0; i < CHOICE_COUNT; i++) if (CHOICES[i] == n) return n;
	return DEFAULT_COUNT;   // a value typed into config.ini that is not one of the choices
}

void setCount(int n) { player::setConfigInt("recent_count", n); }

int nextCount() {
	const int cur = count();
	for (int i = 0; i < CHOICE_COUNT; i++) if (CHOICES[i] == cur) return CHOICES[(i + 1) % CHOICE_COUNT];
	return DEFAULT_COUNT;
}

std::vector<Entry> list() {
	const int want = count();
	std::vector<Entry> out;
	// More rows than needed are read: the same song on the SD card and on the share would otherwise use up two places.
	const int fetch = want * 4 + 20;
	db::call([&out, want, fetch](sqlite3* d) {
		sqlite3_stmt* st = nullptr;
		if (sqlite3_prepare_v2(d,
				"SELECT path,title,artist,album,first_seen FROM tracks WHERE first_seen IS NOT NULL "
				"ORDER BY first_seen DESC, mtime DESC, id DESC LIMIT ?1;", -1, &st, nullptr) != SQLITE_OK) return;
		sqlite3_bind_int(st, 1, fetch);
		std::unordered_set<std::string> seen;
		while ((int)out.size() < want && sqlite3_step(st) == SQLITE_ROW) {
			Entry e;
			e.path = col(st, 0);
			e.title = col(st, 1);
			e.artist = col(st, 2);
			e.album = col(st, 3);
			e.added = (int64_t)sqlite3_column_int64(st, 4);
			if (e.path.empty()) continue;
			if (!e.title.empty() && !e.album.empty()) {   // the same song on two sources (songs without tags cannot be compared)
				if (!seen.insert(lowerAscii(e.artist) + "|" + lowerAscii(e.album) + "|" + lowerAscii(e.title)).second) continue;
			}
			if (e.title.empty()) e.title = fileTitle(e.path);
			out.push_back(std::move(e));
		}
		sqlite3_finalize(st);
	});
	return out;
}

} // namespace recent
