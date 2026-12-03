#include "radio.h"
#include "library.h"
#include "db.h"

#include "player.h"
#include "tags.h"

#include <SDL2/SDL.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <unordered_map>

#include <sqlite3.h>
#include <time.h>
#include <memory>
#include <unordered_set>

namespace library {

namespace {

const size_t MAX_FILES = 30000;
const int MAX_DEPTH = 16;
const char* CACHE_MAGIC = "SFLIB1";

SDL_mutex* g_mu = nullptr;
std::shared_ptr<const Snapshot> g_snap = std::make_shared<Snapshot>();
SDL_atomic_t g_version, g_scanning, g_done, g_total, g_cancel;
SDL_Thread* g_thread = nullptr;
std::string g_cachePath;
std::string g_jobRoot;

// ------------------------------------------------------------------ small helpers
std::string lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
	return s;
}

std::string stripExt(const std::string& name) {
	size_t dot = name.find_last_of('.');
	return (dot == std::string::npos || dot == 0) ? name : name.substr(0, dot);
}

std::string yearOnly(const std::string& y) {
	return y.size() >= 4 ? y.substr(0, 4) : y;
}

bool pathIsDir(const std::string& path, const struct dirent* ent) {
	if (ent && ent->d_type == DT_DIR) return true;
	if (ent && ent->d_type != DT_UNKNOWN) return false;
	struct stat st;
	return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string fileNameNoExt(const std::string& path) { return stripExt(player::baseName(path)); }

// ------------------------------------------------------------------ building a snapshot
struct SortKey {
	std::string artist, album, path;
	int disc = 0, track = 0;
};

SortKey keyOf(const Track& t) {
	SortKey k;
	const std::string a = t.albumArtist.empty() ? t.artist : t.albumArtist;
	k.artist = a.empty() ? std::string("\x7f") : lower(a); // unknown artists last
	k.album = lower(albumDisplayName(t)) + "\x1f" + (t.albumArtist.empty() ? lower(player::parentPath(t.path)) : lower(t.albumArtist));
	k.path = lower(t.path);
	k.disc = t.discNo;
	k.track = t.trackNo;
	return k;
}

bool trackLess(const SortKey& a, const SortKey& b) {
	if (a.artist != b.artist) return a.artist < b.artist;
	if (a.album != b.album) return a.album < b.album;
	if (a.disc != b.disc) return a.disc < b.disc;
	if (a.track != b.track) return a.track < b.track;
	return a.path < b.path;
}

// within one album: disc, track number, then file name
bool inAlbumLess(const SortKey& a, const SortKey& b) {
	if (a.disc != b.disc) return a.disc < b.disc;
	if (a.track != b.track) return a.track < b.track;
	return a.path < b.path;
}

// within an artist or genre: album first, then disc, track
bool inCollectionLess(const SortKey& a, const SortKey& b) {
	if (a.artist != b.artist) return a.artist < b.artist;
	if (a.album != b.album) return a.album < b.album;
	return inAlbumLess(a, b);
}

std::string albumArtistOf(const Snapshot& s, const std::vector<int>& idx) {
	for (int i : idx) if (!s.tracks[i].albumArtist.empty()) return s.tracks[i].albumArtist;
	std::string first;
	for (int i : idx) {
		const std::string& a = s.tracks[i].artist;
		if (a.empty()) continue;
		if (first.empty()) first = a;
		else if (lower(a) != lower(first)) return "Various artists";
	}
	return first;
}

std::vector<Group> buildAlbums(const Snapshot& s, const std::vector<int>& subset) {
	std::vector<SortKey> keys(s.tracks.size());
	std::unordered_map<std::string, std::vector<int>> byKey;
	std::vector<std::string> order;
	for (int i : subset) {
		keys[i] = keyOf(s.tracks[i]);
		auto it = byKey.find(keys[i].album);
		if (it == byKey.end()) { order.push_back(keys[i].album); it = byKey.emplace(keys[i].album, std::vector<int>()).first; }
		it->second.push_back(i);
	}
	std::vector<Group> out;
	for (const std::string& k : order) {
		std::vector<int>& idx = byKey[k];
		std::sort(idx.begin(), idx.end(), [&](int a, int b) { return inAlbumLess(keys[a], keys[b]); });
		Group g;
		g.name = albumDisplayName(s.tracks[idx[0]]);
		g.sub = albumArtistOf(s, idx);
		g.tracks = idx;
		out.push_back(std::move(g));
	}
	std::sort(out.begin(), out.end(), [](const Group& a, const Group& b) {
		const std::string la = lower(a.name), lb = lower(b.name);
		return la != lb ? la < lb : lower(a.sub) < lower(b.sub);
	});
	return out;
}

std::shared_ptr<const Snapshot> buildSnapshot(std::vector<Track> tracks) {
	auto snap = std::make_shared<Snapshot>();

	// sort the tracks, remembering their keys
	std::vector<SortKey> keys(tracks.size());
	for (size_t i = 0; i < tracks.size(); i++) keys[i] = keyOf(tracks[i]);
	std::vector<int> order(tracks.size());
	for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
	std::sort(order.begin(), order.end(), [&](int a, int b) { return trackLess(keys[a], keys[b]); });
	snap->tracks.reserve(tracks.size());
	for (int i : order) snap->tracks.push_back(std::move(tracks[i]));

	std::vector<int> all(snap->tracks.size());
	for (size_t i = 0; i < all.size(); i++) all[i] = (int)i;
	snap->albums = buildAlbums(*snap, all);

	// artists and genres
	std::vector<SortKey> k2(snap->tracks.size());
	for (size_t i = 0; i < k2.size(); i++) k2[i] = keyOf(snap->tracks[i]);
	auto collect = [&](bool artists) {
		std::unordered_map<std::string, Group> map;
		for (size_t i = 0; i < snap->tracks.size(); i++) {
			const Track& t = snap->tracks[i];
			std::string name = artists ? (t.artist.empty() ? t.albumArtist : t.artist) : t.genre;
			std::string key = lower(name);
			Group& g = map[key];
			if (g.name.empty()) g.name = name.empty() ? (artists ? "Unknown artist" : "Unknown genre") : name;
			g.tracks.push_back((int)i);
		}
		std::vector<Group> v;
		for (auto& kv : map) {
			Group g = std::move(kv.second);
			std::sort(g.tracks.begin(), g.tracks.end(), [&](int a, int b) { return inCollectionLess(k2[a], k2[b]); });
			v.push_back(std::move(g));
		}
		std::sort(v.begin(), v.end(), [](const Group& a, const Group& b) {
			const bool ua = a.name.compare(0, 7, "Unknown") == 0, ub = b.name.compare(0, 7, "Unknown") == 0;
			if (ua != ub) return ub; // "Unknown ..." last
			return lower(a.name) < lower(b.name);
		});
		return v;
	};
	snap->artists = collect(true);
	snap->genres = collect(false);
	return snap;
}

void publish(std::vector<Track> tracks) {
	std::shared_ptr<const Snapshot> snap = buildSnapshot(std::move(tracks));
	SDL_LockMutex(g_mu);
	g_snap = snap;
	SDL_UnlockMutex(g_mu);
	SDL_AtomicAdd(&g_version, 1);
}

// ------------------------------------------------------------------ cache file (tab separated)
std::string clean(const std::string& s) {
	std::string o = s;
	for (char& c : o) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
	return o;
}

void saveCacheFile(const std::string& root, const std::vector<Track>& tracks) {
	if (g_cachePath.empty()) return;
	std::ofstream f(g_cachePath);
	if (!f.is_open()) return;
	f << CACHE_MAGIC << "\n" << clean(root) << "\n";
	for (const Track& t : tracks) {
		if (t.path.find_first_of("\t\n\r") != std::string::npos) continue; // can't be stored; it is simply re-read next time
		f << t.path << '\t' << t.size << '\t' << t.mtime << '\t' << clean(t.title) << '\t' << clean(t.artist) << '\t'
			<< clean(t.album) << '\t' << clean(t.albumArtist) << '\t' << clean(t.genre) << '\t' << clean(t.year) << '\t'
			<< t.trackNo << '\t' << t.discNo << '\n';
	}
}

bool loadCacheFile(const std::string& root, std::unordered_map<std::string, Track>& out) {
	std::ifstream f(g_cachePath);
	if (!f.is_open()) return false;
	std::string line;
	if (!std::getline(f, line) || line != CACHE_MAGIC) return false;
	if (!std::getline(f, line) || line != clean(root)) return false; // another music folder
	while (std::getline(f, line)) {
		std::vector<std::string> p;
		size_t start = 0;
		while (true) {
			size_t tab = line.find('\t', start);
			if (tab == std::string::npos) { p.push_back(line.substr(start)); break; }
			p.push_back(line.substr(start, tab - start));
			start = tab + 1;
		}
		if (p.size() != 11) continue; // truncated / damaged row
		Track t;
		t.path = p[0];
		t.size = strtoull(p[1].c_str(), nullptr, 10);
		t.mtime = strtoll(p[2].c_str(), nullptr, 10);
		t.title = p[3]; t.artist = p[4]; t.album = p[5]; t.albumArtist = p[6]; t.genre = p[7]; t.year = p[8];
		t.trackNo = atoi(p[9].c_str());
		t.discNo = atoi(p[10].c_str());
		out[t.path] = std::move(t);
	}
	return true;
}

// ------------------------------------------------------------------ the database (db.h): where the SD card library is kept
// Rows with source = 'sd'. The file cache above is only used when the database is not available, and once to take over an old index.
std::string rootPrefix(const std::string& root) { // "sdmc:/music" -> "sdmc:/music/": every file of this music folder starts with it
	std::string p = root;
	while (!p.empty() && p.back() == '/') p.pop_back();
	return p + "/";
}

std::string colText(sqlite3_stmt* st, int i) {
	const unsigned char* t = sqlite3_column_text(st, i);
	return t ? std::string((const char*)t) : std::string();
}

bool loadCacheDb(const std::string& root, std::unordered_map<std::string, Track>& out) {
	const std::string prefix = rootPrefix(root);
	return db::call([&out, &prefix](sqlite3* d) {
		sqlite3_stmt* st = nullptr;
		if (sqlite3_prepare_v2(d, "SELECT path,size,mtime,title,artist,album,albumartist,genre,year,trackno,discno FROM tracks "
			"WHERE source='sd' AND substr(path,1,length(?1))=?1;", -1, &st, nullptr) != SQLITE_OK) return;
		sqlite3_bind_text(st, 1, prefix.c_str(), -1, SQLITE_STATIC);
		while (sqlite3_step(st) == SQLITE_ROW) {
			Track t;
			t.path = colText(st, 0);
			t.size = (uint64_t)sqlite3_column_int64(st, 1);
			t.mtime = (int64_t)sqlite3_column_int64(st, 2);
			t.title = colText(st, 3); t.artist = colText(st, 4); t.album = colText(st, 5);
			t.albumArtist = colText(st, 6); t.genre = colText(st, 7); t.year = colText(st, 8);
			t.trackNo = sqlite3_column_int(st, 9);
			t.discNo = sqlite3_column_int(st, 10);
			out[t.path] = std::move(t);
		}
		sqlite3_finalize(st);
	});
}

void bindOptText(sqlite3_stmt* st, int i, const std::string& v) {
	if (v.empty()) sqlite3_bind_null(st, i); else sqlite3_bind_text(st, i, v.c_str(), -1, SQLITE_TRANSIENT);
}
void bindOptInt(sqlite3_stmt* st, int i, int v) {
	if (v <= 0) sqlite3_bind_null(st, i); else sqlite3_bind_int(st, i, v);
}

// Writes what changed: new / changed songs are inserted or updated, songs that are gone are deleted, and rows of any other
// music folder are removed. (The database thread does this later; the scan does not wait for it.)
void saveToDb(const std::string& root, std::vector<Track> changed, std::vector<std::string> gone) {
	const std::string prefix = rootPrefix(root);
	std::shared_ptr<std::vector<Track>> tracks = std::make_shared<std::vector<Track>>(std::move(changed));
	std::shared_ptr<std::vector<std::string>> removed = std::make_shared<std::vector<std::string>>(std::move(gone));
	db::post([prefix, tracks, removed](sqlite3* d) {
		const sqlite3_int64 now = (sqlite3_int64)time(NULL);
		sqlite3_stmt* up = nullptr;
		sqlite3_stmt* del = nullptr;
		const char* upSql =
			"INSERT INTO tracks(source,path,folder,filename,ext,size,mtime,tags_state,title,artist,album,albumartist,genre,year,trackno,discno,first_seen,last_seen) "
			"VALUES('sd',?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?16) "
			"ON CONFLICT(source,path) DO UPDATE SET folder=excluded.folder, filename=excluded.filename, ext=excluded.ext, size=excluded.size,"
			" mtime=excluded.mtime, tags_state=excluded.tags_state, title=excluded.title, artist=excluded.artist, album=excluded.album,"
			" albumartist=excluded.albumartist, genre=excluded.genre, year=excluded.year, trackno=excluded.trackno, discno=excluded.discno,"
			" last_seen=excluded.last_seen;";
		if (sqlite3_prepare_v2(d, upSql, -1, &up, nullptr) != SQLITE_OK) { printf("Library: database prepare failed: %s\n", sqlite3_errmsg(d)); return; }
		sqlite3_prepare_v2(d, "DELETE FROM tracks WHERE source='sd' AND path=?1;", -1, &del, nullptr);
		db::exec(d, "BEGIN;");
		for (const Track& t : *tracks) {
			const size_t slash = t.path.rfind('/');
			const std::string folder = slash == std::string::npos ? std::string() : t.path.substr(0, slash);
			const std::string file = slash == std::string::npos ? t.path : t.path.substr(slash + 1);
			const size_t dot = file.rfind('.');
			std::string ext = dot == std::string::npos ? std::string() : file.substr(dot);
			for (char& ch : ext) if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
			sqlite3_bind_text(up, 1, t.path.c_str(), -1, SQLITE_STATIC);
			sqlite3_bind_text(up, 2, folder.c_str(), -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(up, 3, file.c_str(), -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(up, 4, ext.c_str(), -1, SQLITE_TRANSIENT);
			sqlite3_bind_int64(up, 5, (sqlite3_int64)t.size);
			sqlite3_bind_int64(up, 6, (sqlite3_int64)t.mtime);
			sqlite3_bind_int(up, 7, (!t.title.empty() || !t.artist.empty() || !t.album.empty()) ? 1 : 2);
			bindOptText(up, 8, t.title);
			bindOptText(up, 9, t.artist);
			bindOptText(up, 10, t.album);
			bindOptText(up, 11, t.albumArtist);
			bindOptText(up, 12, t.genre);
			bindOptText(up, 13, t.year);
			bindOptInt(up, 14, t.trackNo);
			bindOptInt(up, 15, t.discNo);
			sqlite3_bind_int64(up, 16, now);
			if (sqlite3_step(up) != SQLITE_DONE) printf("Library: database insert failed: %s\n", sqlite3_errmsg(d));
			sqlite3_reset(up);
		}
		if (del) {
			for (const std::string& p : *removed) {
				sqlite3_bind_text(del, 1, p.c_str(), -1, SQLITE_STATIC);
				sqlite3_step(del);
				sqlite3_reset(del);
			}
		}
		sqlite3_stmt* other = nullptr;
		if (sqlite3_prepare_v2(d, "DELETE FROM tracks WHERE source='sd' AND substr(path,1,length(?1))<>?1;", -1, &other, nullptr) == SQLITE_OK) {
			sqlite3_bind_text(other, 1, prefix.c_str(), -1, SQLITE_STATIC);
			sqlite3_step(other);
			sqlite3_finalize(other);
		}
		db::exec(d, "COMMIT;");
		sqlite3_finalize(up);
		if (del) sqlite3_finalize(del);
	});
}

// ------------------------------------------------------------------ scanning
struct FileInfo {
	std::string path;
	uint64_t size;
	int64_t mtime;
};

void walk(const std::string& dir, std::vector<FileInfo>& out, int depth) {
	if (depth > MAX_DEPTH || out.size() >= MAX_FILES || SDL_AtomicGet(&g_cancel)) return;
	DIR* d = opendir(dir.c_str());
	if (!d) return;
	std::vector<std::string> subdirs;
	struct dirent* ent;
	while ((ent = readdir(d)) != NULL) {
		std::string name = ent->d_name;
		if (name.empty() || name[0] == '.') continue;
		std::string full = player::joinPath(dir, name);
		if (pathIsDir(full, ent)) { subdirs.push_back(full); continue; }
		if (!player::isMusicFile(name)) continue;
		struct stat st;
		FileInfo fi;
		fi.path = full;
		fi.size = 0;
		fi.mtime = 0;
		if (stat(full.c_str(), &st) == 0) { fi.size = (uint64_t)st.st_size; fi.mtime = (int64_t)st.st_mtime; }
		out.push_back(fi);
		if (out.size() >= MAX_FILES) break;
	}
	closedir(d);
	for (const std::string& s : subdirs) walk(s, out, depth + 1);
}

Track trackFromTags(const FileInfo& fi) {
	Track t;
	t.path = fi.path;
	t.size = fi.size;
	t.mtime = fi.mtime;
	tags::TrackTags tg;
	if (tags::read(fi.path, tg, 0.0, true)) {
		t.title = tg.title;
		t.artist = tg.artist;
		t.album = tg.album;
		t.albumArtist = tg.albumArtist;
		t.genre = tg.genre;
		t.year = yearOnly(tg.year);
		t.trackNo = atoi(tg.track.c_str());
		t.discNo = atoi(tg.disc.c_str());
	}
	return t;
}

int scanThread(void*) {
	SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW); // this affects the calling thread, so it has to be done in here
	const std::string root = g_jobRoot;
	SDL_AtomicSet(&g_done, 0);
	SDL_AtomicSet(&g_total, 0);

	std::unordered_map<std::string, Track> cache;
	const bool useDb = db::ready(); // the SD card library lives in the database (library.idx is the fallback when there is none)
	bool haveCache = false;
	bool importOld = false;         // first run with the database: the old index file is taken over
	if (useDb) {
		loadCacheDb(root, cache);
		haveCache = !cache.empty();
		if (!haveCache && loadCacheFile(root, cache) && !cache.empty()) { haveCache = true; importOld = true; }
	}
	else haveCache = loadCacheFile(root, cache) && !cache.empty();
	if (haveCache) { // show the cached library straight away
		std::vector<Track> early;
		early.reserve(cache.size());
		for (auto& kv : cache) early.push_back(kv.second);
		publish(std::move(early));
	}

	std::vector<FileInfo> files;
	walk(root, files, 0);
	SDL_AtomicSet(&g_total, (int)files.size());

	std::vector<Track> out;
	std::vector<Track> changedTracks; // new or changed: these are written to the database
	out.reserve(files.size());
	size_t changed = 0;
	Uint32 lastPublish = SDL_GetTicks();
	for (size_t i = 0; i < files.size(); i++) {
		if (SDL_AtomicGet(&g_cancel)) { SDL_AtomicSet(&g_scanning, 0); return 0; }
		const FileInfo& fi = files[i];
		auto it = cache.find(fi.path);
		if (it != cache.end() && it->second.size == fi.size && it->second.mtime == fi.mtime) {
			out.push_back(it->second);
		}
		else {
			Track nt = trackFromTags(fi);
			if (useDb) changedTracks.push_back(nt);
			out.push_back(std::move(nt));
			changed++;
			SDL_Delay(1); // give the SD card to the audio decoder now and then
		}
		SDL_AtomicSet(&g_done, (int)i + 1);
		// first scan (nothing cached): grow the library on screen while we go
		if (!haveCache && SDL_GetTicks() - lastPublish > 1500) {
			publish(out);
			lastPublish = SDL_GetTicks();
		}
	}
	publish(out);
	if (useDb) {
		std::vector<std::string> gone; // in the database, but no longer in the folder
		std::unordered_set<std::string> present;
		present.reserve(out.size());
		for (const Track& t : out) present.insert(t.path);
		for (const auto& kv : cache) if (!present.count(kv.first)) gone.push_back(kv.first);
		if (importOld) saveToDb(root, out, std::move(gone));                    // everything from the old index file
		else if (!changedTracks.empty() || !gone.empty() || !haveCache) saveToDb(root, std::move(changedTracks), std::move(gone));
	}
	else if (changed > 0 || cache.size() != out.size() || !haveCache) saveCacheFile(root, out);
	printf("Library: %zu tracks (%zu read, %zu from cache)\n", out.size(), changed, out.size() - changed);
	SDL_AtomicSet(&g_scanning, 0);
	return 0;
}

void stopScan() {
	if (g_thread) {
		SDL_AtomicSet(&g_cancel, 1);
		SDL_WaitThread(g_thread, nullptr);
		g_thread = nullptr;
		SDL_AtomicSet(&g_cancel, 0);
		SDL_AtomicSet(&g_scanning, 0);
	}
}

} // namespace

// ================================================================== public
std::string albumDisplayName(const Track& t) {
	if (!t.album.empty()) return t.album;
	const std::string folder = player::baseName(player::parentPath(t.path));
	return folder.empty() ? std::string("Unknown album") : folder;
}

std::string displayTitle(const Track& t) {
	return t.title.empty() ? fileNameNoExt(t.path) : t.title;
}

std::vector<Group> groupAlbums(const Snapshot& s, const std::vector<int>& trackIdx) {
	return buildAlbums(s, trackIdx);
}

void init(const char* cachePath) {
	g_cachePath = cachePath ? cachePath : "";
	if (!g_mu) g_mu = SDL_CreateMutex();
	SDL_AtomicSet(&g_version, 0);
	SDL_AtomicSet(&g_scanning, 0);
	SDL_AtomicSet(&g_done, 0);
	SDL_AtomicSet(&g_total, 0);
	SDL_AtomicSet(&g_cancel, 0);
}

void shutdown() {
	stopScan();
	if (g_mu) { SDL_DestroyMutex(g_mu); g_mu = nullptr; }
}

void startScan(const std::string& musicRoot) {
	if (!g_mu) return;
	stopScan();
	g_jobRoot = musicRoot;
	SDL_AtomicSet(&g_scanning, 1);
	g_thread = SDL_CreateThread(scanThread, "library-scan", nullptr);
	if (!g_thread) {
		printf("Library: could not start the scan thread: %s\n", SDL_GetError());
		SDL_AtomicSet(&g_scanning, 0);
		return;
	}
}

bool scanning() { return SDL_AtomicGet(&g_scanning) != 0; }
int scanDone() { return SDL_AtomicGet(&g_done); }
int scanTotal() { return SDL_AtomicGet(&g_total); }
uint32_t version() { return (uint32_t)SDL_AtomicGet(&g_version); }

std::shared_ptr<const Snapshot> makeSnapshot(std::vector<Track> tracks) { return buildSnapshot(std::move(tracks)); }

std::shared_ptr<const Snapshot> snapshot() {
	if (!g_mu) return std::make_shared<Snapshot>();
	SDL_LockMutex(g_mu);
	std::shared_ptr<const Snapshot> s = g_snap;
	SDL_UnlockMutex(g_mu);
	return s;
}

// ================================================================== playlists
std::string playlistsDir() { return "sdmc:/switch/shaderfun/playlists"; }

namespace {

bool hasPlaylistExt(const std::string& name) {
	const std::string l = lower(name);
	auto ends = [&](const char* e) { size_t n = strlen(e); return l.size() > n && l.compare(l.size() - n, n, e) == 0; };
	return ends(".m3u") || ends(".m3u8");
}

// resolves "./" and "../" in a path, keeping a leading "sdmc:" style prefix
std::string normalizePath(const std::string& p) {
	std::vector<std::string> parts;
	size_t start = 0;
	while (start <= p.size()) {
		size_t slash = p.find('/', start);
		std::string comp = p.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
		if (comp == "..") { if (parts.size() > 1) parts.pop_back(); }
		else if (!comp.empty() && comp != ".") parts.push_back(comp);
		if (slash == std::string::npos) break;
		start = slash + 1;
	}
	std::string out;
	for (size_t i = 0; i < parts.size(); i++) {
		if (i == 0) out = parts[0];
		else out += "/" + parts[i];
		if (i == 0 && parts[0].back() == ':') out += "/";
	}
	if (!p.empty() && p[0] == '/' ) out = "/" + out;
	return out;
}

std::string resolveEntry(const std::string& playlistDir, std::string e) {
	if (e.compare(0, 6, "smb://") == 0 || e.compare(0, 6, "usb://") == 0) return e; // a song on the network share / a USB drive: kept exactly as written
	for (char& c : e) if (c == '\\') c = '/';
	if (e.compare(0, 4, "http") == 0 || e.compare(0, 7, "file://") == 0) return "";
	const size_t colon = e.find(':');
	const size_t slash = e.find('/');
	std::string full;
	if (colon != std::string::npos && (slash == std::string::npos || colon < slash)) {
		if (e.compare(0, 5, "sdmc:") == 0 || e.compare(0, 6, "romfs:") == 0) full = e;
		else return "";                               // a Windows drive path (C:\...) can't be mapped
	}
	else if (!e.empty() && e[0] == '/') {
		struct stat st;
		full = (stat(e.c_str(), &st) == 0) ? e : "sdmc:" + e; // a POSIX path as is, else a PC-made "/Music/x.mp3" on the SD card
	}
	else full = player::joinPath(playlistDir, e);
	return normalizePath(full);
}

void listIn(const std::string& dir, std::vector<Playlist>& out) {
	DIR* d = opendir(dir.c_str());
	if (!d) return;
	struct dirent* ent;
	while ((ent = readdir(d)) != NULL) {
		std::string name = ent->d_name;
		if (name.empty() || name[0] == '.' || !hasPlaylistExt(name)) continue;
		const std::string full = player::joinPath(dir, name);
		if (pathIsDir(full, ent)) continue;
		bool dup = false;
		for (const Playlist& p : out) if (p.path == full) dup = true;
		if (!dup) out.push_back({ stripExt(name), full });
	}
	closedir(d);
}

} // namespace

std::vector<Playlist> listPlaylists(const std::string& musicRoot) {
	std::vector<Playlist> out;
	listIn(playlistsDir(), out);
	if (!musicRoot.empty()) listIn(musicRoot, out);
	std::sort(out.begin(), out.end(), [](const Playlist& a, const Playlist& b) { return lower(a.name) < lower(b.name); });
	return out;
}

std::vector<std::string> loadPlaylist(const std::string& path) {
	std::vector<std::string> out;
	std::ifstream f(path);
	if (!f.is_open()) return out;
	const std::string dir = player::parentPath(path);
	std::string line;
	bool first = true;
	while (std::getline(f, line)) {
		if (first && line.size() >= 3 && (uint8_t)line[0] == 0xEF && (uint8_t)line[1] == 0xBB && (uint8_t)line[2] == 0xBF) line = line.substr(3); // BOM
		first = false;
		while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
		size_t a = 0;
		while (a < line.size() && (line[a] == ' ' || line[a] == '\t')) a++;
		line = line.substr(a);
		if (line.empty() || line[0] == '#') continue;
		const std::string full = resolveEntry(dir, line);
		if (full.empty() || !player::isMusicFile(player::baseName(full))) continue;
		if (full.compare(0, 6, "smb://") != 0 && full.compare(0, 6, "usb://") != 0) { // network / USB songs are not checked here (the share or drive may be away)
			struct stat st;
			if (stat(full.c_str(), &st) != 0 || S_ISDIR(st.st_mode)) continue; // missing files are skipped
		}
		out.push_back(full);
	}
	return out;
}

namespace {
// creates every missing folder of a path ("sdmc:/switch/shaderfun/playlists")
void ensureDir(const std::string& dir) {
	for (size_t i = 0; i <= dir.size(); i++) {
		if (i == dir.size() || dir[i] == '/') {
			if (i == 0) continue;
			mkdir(dir.substr(0, i).c_str(), 0777); // fails harmlessly if it exists
		}
	}
}
} // namespace

bool playlistHasPrefix(const std::string& path, const std::string& prefix) {
	std::ifstream f(path);
	std::string line;
	while (std::getline(f, line)) {
		size_t a = 0;
		while (a < line.size() && (line[a] == ' ' || line[a] == '\t' || (uint8_t)line[a] >= 0x80)) a++; // (also skips a UTF-8 byte order mark)
		if (line.compare(a, prefix.size(), prefix) == 0) return true;
	}
	return false;
}

bool playlistHasNetwork(const std::string& path) { return playlistHasPrefix(path, "smb://"); }

bool savePlaylist(const std::string& path, const std::vector<std::string>& tracks) {
	ensureDir(player::parentPath(path));
	std::ofstream f(path);
	if (!f.is_open()) return false;
	f << "#EXTM3U\n";
	for (const std::string& t : tracks) {
		if (radio::isRadioPath(t)) continue; // an internet station is not a song of a playlist (the reader would drop it)
		f << t << "\n";
	}
	return f.good();
}

int appendToPlaylist(const std::string& path, const std::vector<std::string>& tracks) {
	std::set<std::string> have;
	for (const std::string& p : loadPlaylist(path)) have.insert(p);
	std::vector<std::string> add;
	for (const std::string& t : tracks) if (!radio::isRadioPath(t) && have.insert(t).second) add.push_back(t);
	if (add.empty()) return 0;
	bool needNewline = false; // a hand-made file might not end with a line break
	{
		std::ifstream in(path, std::ios::binary | std::ios::ate);
		if (in.is_open() && in.tellg() > 0) {
			in.seekg(-1, std::ios::end);
			char c = '\n';
			in.get(c);
			needNewline = (c != '\n');
		}
	}
	std::ofstream f(path, std::ios::app);
	if (!f.is_open()) return -1;
	if (needNewline) f << "\n";
	for (const std::string& t : add) f << t << "\n";
	return f.good() ? (int)add.size() : -1;
}

bool renamePlaylist(const std::string& oldPath, const std::string& newPath) {
	return rename(oldPath.c_str(), newPath.c_str()) == 0;
}

bool deletePlaylist(const std::string& path) {
	return remove(path.c_str()) == 0;
}

} // namespace library
