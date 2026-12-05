#include "radio.h"
#include "radiolist.h"
#include "exitguard.h"
#include "remote.h"
#include "remote_page.h"

#include "alllib.h"
#include "history.h"
#include "lastfm.h"
#include "lfmutil.h"
#include "library.h"
#include "lyrics.h"
#include "netstatus.h"
#include "player.h"
#include "recent.h"
#include "tags.h"
#include "trackindex.h"
#include "usbdrive.h"

#include <SDL2/SDL.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace remote {
namespace {

const int DEFAULT_PORT = 8080;
const size_t MAX_HEADER = 16 * 1024;
const size_t MAX_BODY = 1024 * 1024;       // a list of up to ~2000 song paths
const size_t MAX_PATHS = 2000;
const size_t MAX_ROWS = 1000;              // the most songs one answer lists
const uint32_t MAIN_WAIT_MS = 4000;        // how long a request waits for the main thread
const size_t MAX_ART = 6 * 1024 * 1024;    // a cover bigger than this is not sent

// work for the main thread (everything that touches the player)
struct Job {
	std::function<std::string()> fn;
	std::string result;
	bool done = false;
	bool abandoned = false;                 // the request gave up waiting
};

SDL_Thread* g_thread = nullptr;
SDL_mutex* g_mu = nullptr;
SDL_cond* g_cv = nullptr;
std::atomic<bool> g_stop(false);
std::deque<std::shared_ptr<Job>> g_jobs;
std::string g_stateJson = "{}";            // what is playing, refreshed by poll()
std::string g_address;                     // set by the server thread once it listens
std::string g_problem;                     // why it does not listen (shown in Settings)
std::atomic<int> g_active(0);              // connections being answered right now
// What was read from the file of the song that is playing: its cover and its tags (kept, so each song is read once)
struct TrackInfo {
	std::string path;                      // the song it belongs to (as the player uses it)
	std::string shownPath;                 // the path the song was queued with (smb://... for a network song)
	double duration = 0;
	std::vector<uint8_t> cover;            // empty = no cover
	std::string coverMime;
	tags::TrackTags t;                     // (without the cover: it is in cover)
	bool lyricsChecked = false;            // the .lrc file is only looked for when the details are asked for
	std::string lyricsFile;                // its name ("" = none)
};
SDL_mutex* g_artMu = nullptr;
TrackInfo g_track;
std::atomic<uint32_t> g_queueChanges(0);   // see queueChanges()
std::atomic<uint32_t> g_playlistChanges(0); // see playlistChanges()

uint32_t g_lastPublish = 0;

// ------------------------------------------------------------------ text helpers
std::string jstr(const std::string& s) {
	const std::string c = lfmutil::cleanUtf8(s);
	std::string o = "\"";
	for (char ch : c) {
		switch (ch) {
		case '"': o += "\\\""; break;
		case '\\': o += "\\\\"; break;
		case '\t': o += "\\t"; break;
		default: o += ch;
		}
	}
	return o + "\"";
}

bool validPath(const std::string& p) { return !p.empty() && lfmutil::cleanUtf8(p) == p; }   // (a path has to survive the trip through JSON unchanged)

std::string lowerAscii(std::string s) {
	for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
	return s;
}

std::string baseTitle(const std::string& path) {
	const size_t slash = path.find_last_of('/');
	std::string f = slash == std::string::npos ? path : path.substr(slash + 1);
	const size_t dot = f.rfind('.');
	if (dot != std::string::npos && dot > 0) f.resize(dot);
	return f;
}

std::string trackJson(const std::string& path, const std::string& title, const std::string& artist, const std::string& album) {
	return "{\"p\":" + jstr(path) + ",\"t\":" + jstr(title) + ",\"a\":" + jstr(artist) + ",\"l\":" + jstr(album) + "}";
}

std::string trackJson(const library::Track& t) { return trackJson(t.path, library::displayTitle(t), t.artist, library::albumDisplayName(t)); }

int hexVal(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

std::string urlDecode(const std::string& s) {
	std::string o;
	for (size_t i = 0; i < s.size(); i++) {
		if (s[i] == '%' && i + 2 < s.size() + 0 && hexVal(s[i + 1]) >= 0 && hexVal(s[i + 2]) >= 0) { o += (char)(hexVal(s[i + 1]) * 16 + hexVal(s[i + 2])); i += 2; }
		else if (s[i] == '+') o += ' ';
		else o += s[i];
	}
	return o;
}

std::map<std::string, std::string> parseForm(const std::string& s) {
	std::map<std::string, std::string> m;
	size_t i = 0;
	while (i <= s.size()) {
		size_t amp = s.find('&', i);
		if (amp == std::string::npos) amp = s.size();
		const std::string part = s.substr(i, amp - i);
		if (!part.empty()) {
			const size_t eq = part.find('=');
			if (eq == std::string::npos) m[urlDecode(part)] = "";
			else m[urlDecode(part.substr(0, eq))] = urlDecode(part.substr(eq + 1));
		}
		i = amp + 1;
	}
	return m;
}

std::string get(const std::map<std::string, std::string>& m, const char* k) {
	const auto it = m.find(k);
	return it == m.end() ? std::string() : it->second;
}

std::vector<std::string> splitLines(const std::string& s) {
	std::vector<std::string> out;
	size_t i = 0;
	while (i < s.size() && out.size() < MAX_PATHS) {
		size_t nl = s.find('\n', i);
		if (nl == std::string::npos) nl = s.size();
		if (nl > i) out.push_back(s.substr(i, nl - i));
		i = nl + 1;
	}
	return out;
}

// ------------------------------------------------------------------ main thread work
// Runs fn on the main thread (see poll()) and waits for its answer; false = the main thread did not get to it in time.
bool runOnMain(std::function<std::string()> fn, std::string& out) {
	std::shared_ptr<Job> job = std::make_shared<Job>();
	job->fn = std::move(fn);
	SDL_LockMutex(g_mu);
	g_jobs.push_back(job);
	const uint32_t start = SDL_GetTicks();
	while (!job->done && !g_stop && SDL_GetTicks() - start < MAIN_WAIT_MS) SDL_CondWaitTimeout(g_cv, g_mu, 100);
	const bool done = job->done;
	if (!done) job->abandoned = true;
	if (done) out = job->result;
	SDL_UnlockMutex(g_mu);
	return done;
}

std::string okJson(bool ok, const std::string& extra = "") {
	return std::string("{\"ok\":") + (ok ? "true" : "false") + (extra.empty() ? "" : "," + extra) + "}";
}

// A short fingerprint of a song's path (FNV-1a, 8 hex digits). The queue page sends it back when it moves a song, so a move is only
// done when the song at that place is still the one the page is showing (the queue may have changed since the page asked for it).
std::string pathTag(const std::string& path) {
	uint32_t h = 2166136261u;
	for (unsigned char c : path) { h ^= c; h *= 16777619u; }
	char buf[16];
	snprintf(buf, sizeof(buf), "%08x", (unsigned)h);
	return buf;
}

std::string buildState() {
	std::string s = "{";
	s += std::string("\"has\":") + (player::hasTracks() ? "true" : "false");
	s += std::string(",\"playing\":") + (player::isPlaying() ? "true" : "false");
	s += std::string(",\"paused\":") + (player::isPaused() ? "true" : "false");
	s += std::string(",\"loading\":") + (player::isLoading() ? "true" : "false");
	s += std::string(",\"canSeek\":") + (player::canSeek() ? "true" : "false");
	s += std::string(",\"radio\":") + (player::isRadio() ? "true" : "false"); // an internet station is playing: no length, no heart
	s += ",\"title\":" + jstr(player::hasTracks() ? player::title() : std::string());
	s += ",\"sub\":" + jstr(player::hasTracks() ? player::subtitle() : std::string());
	char buf[96];
	snprintf(buf, sizeof(buf), ",\"pos\":%.1f,\"dur\":%.1f,\"vol\":%d", player::position(), player::duration(), player::volume());
	s += buf;
	s += ",\"mode\":" + jstr(player::modeName(player::mode()));
	snprintf(buf, sizeof(buf), ",\"qi\":%d,\"qn\":%d,\"tc\":%u", player::queueIndex(), player::queueSize(), (unsigned)player::trackChangeCounter());
	s += buf;
	s += std::string(",\"lfm\":") + (lastfm::signedIn() ? "true" : "false");   // Last.fm is set up: the page can show the heart
	snprintf(buf, sizeof(buf), ",\"lc\":%u", (unsigned)lastfm::loveCount());
	s += buf;
	s += ",\"lm\":" + jstr(lastfm::loveMessage());
	return s + "}";
}

// the play-order queue, with what is known about each song
std::string buildQueue() {
	const std::vector<std::string> order = player::playOrderPaths();
	std::string s = "{\"now\":" + std::to_string(player::queueIndex()) + ",\"n\":" + std::to_string(order.size()) + ",\"items\":[";
	const size_t n = std::min(order.size(), MAX_ROWS);
	for (size_t i = 0; i < n; i++) {
		const trackindex::Hit h = trackindex::find(order[i]);
		std::string t, a, l;
		if (h.snap && h.track >= 0 && h.track < (int)h.snap->tracks.size()) {
			const library::Track& tr = h.snap->tracks[(size_t)h.track];
			t = library::displayTitle(tr); a = tr.artist; l = library::albumDisplayName(tr);
		}
		else if (radio::isRadioPath(order[i])) { t = radiolist::nameFor(radio::urlOf(order[i])); a = "Internet radio"; }
		else t = baseTitle(order[i]);
		if (i) s += ",";
		s += "{\"i\":" + std::to_string(i) + ",\"h\":\"" + pathTag(order[i]) + "\",\"t\":" + jstr(t) + ",\"a\":" + jstr(a) + ",\"l\":" + jstr(l) + "}";
	}
	return s + "]}";
}

// the stations (radio.txt), and which one is playing
std::string buildRadio() {
	const std::vector<radiostations::Station>& list = radiolist::stations();
	const std::string playing = player::isRadio() ? player::currentSourcePath() : std::string();
	std::string s = "{\"v\":" + std::to_string((unsigned)radiolist::version()) + ",\"items\":[";
	for (size_t i = 0; i < list.size(); i++) {
		if (i) s += ",";
		s += "{\"i\":" + std::to_string(i) + ",\"n\":" + jstr(list[i].name) + ",\"u\":" + jstr(list[i].url) + ",\"p\":" + (radio::pathFor(list[i].url) == playing ? "true" : "false") + "}";
	}
	return s + "]}";
}

std::string describePaths(const std::vector<std::string>& paths) {
	std::string s = "{\"items\":[";
	bool first = true;
	for (const std::string& p : paths) {
		if (!validPath(p)) continue;
		const trackindex::Hit h = trackindex::find(p);
		if (!first) s += ",";
		first = false;
		if (h.snap && h.track >= 0 && h.track < (int)h.snap->tracks.size()) {
			const library::Track& tr = h.snap->tracks[(size_t)h.track];
			s += trackJson(p, library::displayTitle(tr), tr.artist, library::albumDisplayName(tr));
		}
		else s += trackJson(p, baseTitle(p), "", "");
		if (s.size() > 900 * 1024) break;
	}
	return s + "]}";
}

// The name of a playlist is a file name: the same rules as on the Switch (no / \\ : * ? " < > | and no control characters, not more
// than 48 characters, no spaces or dots at the start or the end).
std::string cleanPlaylistName(const std::string& in) {
	static const char* const BAD = "/\\:*?\"<>|";
	const std::string text = lfmutil::cleanUtf8(in);
	std::string out;
	size_t chars = 0;
	for (size_t i = 0; i < text.size() && chars < 48;) {
		const unsigned char c = (unsigned char)text[i];
		size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
		if (i + len > text.size()) len = text.size() - i;
		if (!(len == 1 && (strchr(BAD, (char)c) || c < 0x20))) { out.append(text, i, len); chars++; }
		i += len;
	}
	while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
	size_t a = 0;
	while (a < out.size() && (out[a] == ' ' || out[a] == '.')) a++;   // (no leading spaces or dots: nothing hidden, nothing like "..")
	return out.substr(a);
}

// The whole queue as a playlist in the playlists folder (like "Save the queue as a playlist" on the Switch).
std::string saveQueueAsPlaylist(const std::string& wanted) {
	std::vector<std::string> q;
	int stationsLeftOut = 0;
	for (const std::string& p : player::playOrderPaths()) { // the order the queue page shows (and the one you arranged with the arrows)
		if (radio::isRadioPath(p)) { stationsLeftOut++; continue; } // (a playlist cannot hold an internet station)
		if (usbdrive::isUsbPath(p)) { const std::string st = usbdrive::stablePath(p); if (!st.empty()) q.push_back(st); }   // (a USB song is saved by its drive id)
		else q.push_back(p);
	}
	if (q.empty()) return okJson(false, stationsLeftOut > 0 ? "\"problem\":\"Internet radio stations cannot be saved in a playlist\"" : "\"problem\":\"The queue is empty\"");
	std::string name = cleanPlaylistName(wanted);
	if (name.empty()) {
		char stamp[48];
		const time_t now = time(nullptr);
		struct tm tmv;
		const struct tm* lt = localtime(&now);
		if (lt) { tmv = *lt; strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M", &tmv); } else snprintf(stamp, sizeof(stamp), "saved");
		name = std::string("Queue ") + stamp;
	}
	mkdir("sdmc:/switch/shaderfun", 0777);
	mkdir(library::playlistsDir().c_str(), 0777);
	std::string finalName, path;
	for (int i = 1; i < 10000; i++) {   // a name that is not used yet: "Name", "Name 2", "Name 3" ...
		finalName = (i == 1) ? name : name + " " + std::to_string(i);
		path = library::playlistsDir() + "/" + finalName + ".m3u";
		struct stat st;
		if (stat(path.c_str(), &st) != 0) break;
	}
	if (!library::savePlaylist(path, q)) return okJson(false, "\"problem\":\"Could not save the playlist\"");
	g_playlistChanges++;
	return okJson(true, "\"name\":" + jstr(finalName) + ",\"n\":" + std::to_string(q.size()));
}

std::string runCommand(const std::map<std::string, std::string>& f) {
	const std::string c = get(f, "c");
	const std::string v = get(f, "v");
	const double num = atof(v.c_str());
	if (c == "toggle") { if (player::hasTracks()) { if (player::isPlaying() && !player::isPaused()) player::pause(); else player::play(); } return okJson(true); }
	if (c == "play") { player::play(); return okJson(true); }
	if (c == "pause") { player::pause(); return okJson(true); }
	if (c == "next") { player::next(); return okJson(true); }
	if (c == "prev") { player::prev(); return okJson(true); }
	if (c == "stop") { player::stop(); return okJson(true); }
	if (c == "seek") { if (player::canSeek() && num >= 0) player::seekTo(num); return okJson(true); }
	if (c == "volume") { int vol = (int)num; if (vol < 0) vol = 0; if (vol > 128) vol = 128; player::setVolume(vol); return okJson(true); }
	if (c == "mode") { player::cycleMode(); return okJson(true); }
	if (c == "qsave") return saveQueueAsPlaylist(get(f, "name"));
	if (c == "love") { // a heart on Last.fm for the song that is playing
		if (player::isRadio()) return okJson(false, "\"problem\":\"An internet radio station cannot be loved on Last.fm\"");
		const std::string forSong = get(f, "tc"); // the song the tags panel was opened for: not another one that plays now
		if (!forSong.empty() && (unsigned)strtoul(forSong.c_str(), nullptr, 10) != (unsigned)player::trackChangeCounter()) return okJson(false, "\"problem\":\"The song has changed: open its details again\"");
		std::string t, a, al;
		history::songDetails(player::currentSourcePath(), t, a, al);
		if (a.empty() || t.empty()) return okJson(false, "\"problem\":\"This song has no artist or title tag\"");
		if (!lastfm::love(a, t)) return okJson(false, "\"problem\":\"Could not send it: is Last.fm set up (Settings) and the Wi-Fi on?\"");
		return okJson(true, "\"problem\":\"\"");
	}
	if (c == "qjump") { g_queueChanges++; return okJson(player::playOrderIndex((int)num)); }
	if (c == "qremove") { g_queueChanges++; return okJson(player::queueRemove((int)num)); }
	if (c == "qnext") { g_queueChanges++; return okJson(player::queuePlayNext((int)num)); }
	if (c == "radioplay") { // v = the station's number: it plays, with all the stations in the queue (next / previous move between them)
		const std::vector<radiostations::Station>& list = radiolist::stations();
		const int i = atoi(v.c_str());
		if (i < 0 || i >= (int)list.size() || list[(size_t)i].url != get(f, "u")) return okJson(false, "\"problem\":\"The list has changed: it was refreshed\"");
		std::vector<std::string> paths;
		for (const radiostations::Station& st : list) paths.push_back(radio::pathFor(st.url));
		g_queueChanges++;
		return okJson(player::playTracks(paths, i));
	}
	if (c == "radioadd") { // name, url (what was typed on the phone)
		std::string err;
		if (!radiolist::add(get(f, "name"), get(f, "url"), err)) return okJson(false, "\"problem\":" + jstr(err));
		return okJson(true);
	}
	if (c == "radioremove" || c == "radiorename") { // v = its number, u = its address (the list may have changed since the page asked)
		const std::vector<radiostations::Station>& list = radiolist::stations();
		const int i = atoi(v.c_str());
		if (i < 0 || i >= (int)list.size() || list[(size_t)i].url != get(f, "u")) return okJson(false, "\"problem\":\"The list has changed: it was refreshed\"");
		std::string err;
		if (c == "radiorename") { if (!radiolist::rename(i, get(f, "name"), err)) return okJson(false, "\"problem\":" + jstr(err)); return okJson(true); }
		return okJson(radiolist::remove(i), "\"problem\":\"\"");
	}
	if (c == "qmove") { // the arrows on the queue page: v = where the song is now, to = where it should go, h = its fingerprint
		const int from = atoi(v.c_str()), to = atoi(get(f, "to").c_str());
		const std::vector<std::string> order = player::playOrderPaths();
		if (from < 0 || from >= (int)order.size() || pathTag(order[(size_t)from]) != get(f, "h")) return okJson(false, "\"problem\":\"The queue has changed: it was refreshed\"");
		if (from == player::queueIndex()) return okJson(false, "\"problem\":\"The song that is playing stays where it is\"");
		g_queueChanges++;
		return okJson(player::queueMove(from, to));
	}
	if (c == "qclear") { g_queueChanges++; player::queueClear(); return okJson(true); }
	if (c == "playtracks" || c == "enqueue") {
		std::vector<std::string> paths;
		for (const std::string& p : splitLines(get(f, "paths"))) if (validPath(p)) paths.push_back(p);
		if (paths.empty()) return okJson(false, "\"problem\":\"No songs\"");
		if (c == "playtracks") {
			int start = atoi(get(f, "start").c_str());
			if (start < 0 || start >= (int)paths.size()) start = 0;
			g_queueChanges++;
			const bool ok = player::playTracks(paths, start);
			return okJson(ok, "\"problem\":" + jstr(player::playProblem()));
		}
		g_queueChanges++;
		const int added = player::enqueue(paths, get(f, "next") == "1");
		return okJson(added > 0, "\"added\":" + std::to_string(added) + ",\"problem\":" + jstr(player::playProblem()));
	}
	return okJson(false, "\"problem\":\"Unknown command\"");
}

// ------------------------------------------------------------------ answers that only read the library (any thread)
std::string searchJson(const std::string& query) {
	std::vector<std::string> tokens;
	{
		const std::string q = lowerAscii(query);
		size_t i = 0;
		while (i < q.size()) {
			while (i < q.size() && q[i] == ' ') i++;
			size_t j = i;
			while (j < q.size() && q[j] != ' ') j++;
			if (j > i) tokens.push_back(q.substr(i, j - i));
			i = j;
		}
	}
	std::string songs, albums, artists;
	if (!tokens.empty()) {
		const std::shared_ptr<const library::Snapshot> s = alllib::snapshot();
		auto matches = [&](const std::string& hay) { for (const std::string& t : tokens) if (hay.find(t) == std::string::npos) return false; return true; };
		int nSongs = 0;
		for (const library::Track& t : s->tracks) {
			if (nSongs >= 80) break;
			if (!validPath(t.path)) continue;
			if (!matches(lowerAscii(library::displayTitle(t) + " " + t.artist + " " + library::albumDisplayName(t) + " " + t.albumArtist))) continue;
			if (nSongs++) songs += ",";
			songs += trackJson(t);
		}
		int nAlbums = 0;
		for (const library::Group& g : s->albums) {
			if (nAlbums >= 40) break;
			if (!matches(lowerAscii(g.name + " " + g.sub))) continue;
			if (nAlbums++) albums += ",";
			albums += "{\"n\":" + jstr(g.name) + ",\"s\":" + jstr(g.sub) + ",\"c\":" + std::to_string(g.tracks.size()) + "}";
		}
		int nArtists = 0;
		for (const library::Group& g : s->artists) {
			if (nArtists >= 40) break;
			if (!matches(lowerAscii(g.name))) continue;
			if (nArtists++) artists += ",";
			artists += "{\"n\":" + jstr(g.name) + ",\"s\":\"\",\"c\":" + std::to_string(g.tracks.size()) + "}";
		}
	}
	return "{\"songs\":[" + songs + "],\"albums\":[" + albums + "],\"artists\":[" + artists + "]}";
}

const std::vector<library::Group>* groupsOf(const library::Snapshot& s, const std::string& kind) {
	if (kind == "albums") return &s.albums;
	if (kind == "artists") return &s.artists;
	if (kind == "genres") return &s.genres;
	return nullptr;
}

std::string listJson(const std::string& kind) {
	const std::shared_ptr<const library::Snapshot> s = alllib::snapshot();
	const std::vector<library::Group>* gs = groupsOf(*s, kind);
	std::string o = "{\"groups\":[";
	if (gs) {
		bool first = true;
		for (const library::Group& g : *gs) {
			if (!first) o += ",";
			first = false;
			o += "{\"n\":" + jstr(g.name) + ",\"s\":" + jstr(g.sub) + ",\"c\":" + std::to_string(g.tracks.size()) + "}";
		}
	}
	return o + "]}";
}

std::string groupJson(const std::string& kind, const std::string& name, const std::string& sub) {
	const std::shared_ptr<const library::Snapshot> s = alllib::snapshot();
	const std::vector<library::Group>* gs = groupsOf(*s, kind);
	std::string o = "{\"items\":[";
	if (gs) {
		for (const library::Group& g : *gs) {
			if (g.name != name || (kind == "albums" && g.sub != sub)) continue;
			bool first = true;
			size_t n = 0;
			for (int idx : g.tracks) {
				if (idx < 0 || idx >= (int)s->tracks.size() || n >= MAX_ROWS) continue;
				const library::Track& t = s->tracks[(size_t)idx];
				if (!validPath(t.path)) continue;
				if (!first) o += ",";
				first = false;
				o += trackJson(t);
				n++;
			}
			break;
		}
	}
	return o + "]}";
}

std::string recentJson() {
	const std::vector<recent::Entry> es = recent::list();
	std::string o = "{\"items\":[";
	bool first = true;
	for (const recent::Entry& e : es) {
		if (!validPath(e.path)) continue;
		if (!first) o += ",";
		first = false;
		std::string t = trackJson(e.path, e.title, e.artist, e.album);
		t.pop_back();
		o += t + ",\"w\":" + std::to_string((long long)e.added) + "}";
	}
	return o + "]}";
}

// ------------------------------------------------------------------ cover art of the current song
std::string imageMime(const std::vector<uint8_t>& d, const std::string& declared) {
	if (d.size() > 12) {
		if (d[0] == 0xFF && d[1] == 0xD8) return "image/jpeg";
		if (d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') return "image/png";
		if (d[0] == 'G' && d[1] == 'I' && d[2] == 'F') return "image/gif";
		if (d[0] == 'R' && d[1] == 'I' && d[2] == 'F' && d[3] == 'F' && d[8] == 'W' && d[9] == 'E' && d[10] == 'B' && d[11] == 'P') return "image/webp";
		if (d[0] == 'B' && d[1] == 'M') return "image/bmp";
	}
	return declared.compare(0, 6, "image/") == 0 ? declared : std::string();   // not a picture we know
}

bool readWholeFile(const std::string& path, std::vector<uint8_t>& out, size_t maxBytes = MAX_ART) {
	FILE* f = fopen(path.c_str(), "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	if (size <= 0 || (size_t)size > maxBytes) { fclose(f); return false; }
	fseek(f, 0, SEEK_SET);
	out.resize((size_t)size);
	const bool ok = fread(out.data(), 1, out.size(), f) == out.size();
	fclose(f);
	return ok;
}

// ------------------------------------------------------------------ SD / ROMFS page override
// Lets you iterate on the remote page's layout without recompiling: if these files exist under
// sdmc:/switch/shaderfun/remote/ or romfs:/remote/, they are served instead of the embedded page.
// Priority: SD Card > ROMFS > Embedded Fallback.
struct SdPage {
	const char* url;
	const char* file;
	const char* mime;
};
const SdPage SD_PAGE[] = {
	{ "/",           "index.html", "text/html; charset=utf-8" },
	{ "/index.html", "index.html", "text/html; charset=utf-8" },
	{ "/app.css",    "app.css",    "text/css; charset=utf-8" },
	{ "/app.js",     "app.js",     "text/javascript; charset=utf-8" },
	{ "/favicon.ico","favicon.ico","image/x-icon" },
};
const char* SD_PAGE_DIR = "sdmc:/switch/shaderfun/remote/";
const char* ROMFS_PAGE_DIR = "romfs:/remote/";
const size_t SD_PAGE_MAX = 2 * 1024 * 1024;

struct SdCached { long mtime; long size; std::string body; std::string mime; };
SDL_mutex* g_sdMu = nullptr;
std::map<std::string, SdCached> g_sdCache;   // url -> file

// Reads a page file from the SD card or ROMFS, cached until its mtime or size changes.
// false = not present / not usable.
bool readSdPage(const std::string& url, std::string& body, std::string& mime) {
	for (const SdPage& p : SD_PAGE) {
		if (url != p.url) continue;
		
		// Check SD card first, then ROMFS
		const std::string sdFull = std::string(SD_PAGE_DIR) + p.file;
		const std::string romfsFull = std::string(ROMFS_PAGE_DIR) + p.file;
		std::string full;
		struct stat st;

		if (stat(sdFull.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && (size_t)st.st_size <= SD_PAGE_MAX) {
			full = sdFull;
		} else if (stat(romfsFull.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && (size_t)st.st_size <= SD_PAGE_MAX) {
			full = romfsFull;
		} else {
			return false;
		}

		SDL_LockMutex(g_sdMu);
		SdCached& c = g_sdCache[url];
		if (c.body.empty() || c.mtime != (long)st.st_mtime || c.size != (long)st.st_size) {
			std::vector<uint8_t> raw;
			if (!readWholeFile(full, raw, SD_PAGE_MAX)) { SDL_UnlockMutex(g_sdMu); return false; }
			c.body.assign((const char*)raw.data(), raw.size());
			c.mime = p.mime;
			c.mtime = (long)st.st_mtime;
			c.size = (long)st.st_size;
		}
		body = c.body;
		mime = c.mime;
		SDL_UnlockMutex(g_sdMu);
		return true;
	}
	return false;
}

// The picture a song's tags hold (taken out of t, so it is not kept twice); false = none, or not a picture we can use.
bool embeddedCover(tags::TrackTags& t, std::vector<uint8_t>& data, std::string& mime) {
	std::vector<uint8_t> d = std::move(t.cover);
	const std::string declared = t.coverMime;
	t.cover.clear();
	t.cover.shrink_to_fit();
	if (d.empty() || d.size() > MAX_ART) return false;
	const std::string m = imageMime(d, declared);
	if (m.empty()) return false;
	data = std::move(d);
	mime = m;
	return true;
}

// A cover.jpg / folder.jpg ... in the folder of the song (data stays empty when there is none)
void folderCover(const std::string& songPath, std::vector<uint8_t>& data, std::string& mime, size_t maxBytes = MAX_ART) {
	const size_t slash = songPath.find_last_of('/');
	if (slash == std::string::npos) return;
	const std::string dir = songPath.substr(0, slash + 1);
	static const char* const NAMES[] = { "cover", "folder", "front", "albumart", "album", "Cover", "Folder", "Front", "AlbumArt", "Album" };
	static const char* const EXTS[] = { ".jpg", ".jpeg", ".png", ".webp" };
	for (const char* n : NAMES)
		for (const char* e : EXTS) {
			std::vector<uint8_t> d;
			if (!readWholeFile(dir + n + e, d, maxBytes)) continue;
			const std::string m = imageMime(d, "");
			if (m.empty()) continue;
			data = std::move(d);
			mime = m;
			return;
		}
}

// Reads the song's file once: its tags (the same ones the Switch shows with R3) and its cover. The cover is the picture inside
// the file; if there is none, a cover.jpg / folder.jpg ... next to it.
void loadTrack(TrackInfo& ti) {
	ti.cover.clear();
	ti.coverMime.clear();
	ti.t = tags::TrackTags();
	tags::read(ti.path, ti.t, ti.duration);
	if (!embeddedCover(ti.t, ti.cover, ti.coverMime)) folderCover(ti.path, ti.cover, ti.coverMime);
}

std::string fmtTime(double t) {
	if (t < 0) t = 0;
	const int s = (int)t, h = s / 3600, m = (s / 60) % 60, sec = s % 60;
	char buf[32];
	if (h > 0) snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, sec);
	else snprintf(buf, sizeof(buf), "%d:%02d", m, sec);
	return buf;
}

std::string fmtSize(uint64_t b) {
	char buf[32];
	if (b >= 1024ull * 1024 * 1024) snprintf(buf, sizeof(buf), "%.2f GB", b / 1073741824.0);
	else if (b >= 1024ull * 1024) snprintf(buf, sizeof(buf), "%.1f MB", b / 1048576.0);
	else snprintf(buf, sizeof(buf), "%.0f KB", b / 1024.0);
	return buf;
}

// Makes sure g_track belongs to the song that is playing (asks the main thread which one that is). Locks g_artMu: the caller unlocks it.
// false = nothing is playing, or the main thread did not answer.
bool lockCurrentTrack(bool& busy) {
	busy = false;
	std::string out;
	if (!runOnMain([] {
			if (!player::hasTracks()) return std::string();
			char d[32];
			snprintf(d, sizeof(d), "%.2f", player::duration());
			return std::string(d) + "\n" + player::currentPath() + "\n" + player::currentSourcePath();
		}, out)) { busy = true; return false; }
	const size_t a = out.find('\n'), b = a == std::string::npos ? a : out.find('\n', a + 1);
	if (b == std::string::npos || b == a + 1) return false;   // nothing playing (or no path)
	const std::string path = out.substr(a + 1, b - a - 1);
	SDL_LockMutex(g_artMu);
	if (g_track.path != path) {
		g_track = TrackInfo();
		g_track.path = path;
		g_track.shownPath = out.substr(b + 1).empty() ? path : out.substr(b + 1);
		g_track.duration = atof(out.c_str());
		loadTrack(g_track);   // (also remembers "no cover")
	}
	return true;
}

// the same details as the R3 panel on the Switch
std::string infoJson(const TrackInfo& ti) {
	const tags::TrackTags& t = ti.t;
	auto pair = [](std::string& list, const char* k, const std::string& v) {
		if (v.empty()) return;
		if (!list.empty()) list += ",";
		list += "[" + jstr(k) + "," + jstr(v) + "]";
	};
	std::string left, right;
	pair(left, "Album artist", t.albumArtist);
	pair(left, "Composer", t.composer);
	pair(left, "Track", t.track);
	pair(left, "Disc", t.disc);
	pair(left, "Year", t.year);
	pair(left, "Genre", t.genre);
	pair(left, "Lyrics file", ti.lyricsFile);
	pair(left, "Comment", t.comment);
	char buf[64];
	pair(right, "Format", t.format);
	pair(right, "Tags", t.tagType.empty() ? std::string("none") : t.tagType);
	if (t.bitrateKbps > 0) { snprintf(buf, sizeof(buf), t.vbr ? "VBR avg %d kbps" : "%d kbps", t.bitrateKbps); pair(right, "Bitrate", buf); }
	if (t.sampleRate > 0) { snprintf(buf, sizeof(buf), "%g kHz", t.sampleRate / 1000.0); pair(right, "Sample rate", buf); }
	if (t.channels == 1) pair(right, "Channels", "Mono");
	else if (t.channels == 2) pair(right, "Channels", "Stereo");
	else if (t.channels > 2) { snprintf(buf, sizeof(buf), "%d channels", t.channels); pair(right, "Channels", buf); }
	if (t.bitsPerSample > 0) { snprintf(buf, sizeof(buf), "%d-bit", t.bitsPerSample); pair(right, "Bit depth", buf); }
	pair(right, "Length", ti.duration > 0 ? fmtTime(ti.duration) : std::string("--:--"));
	if (t.fileSize > 0) pair(right, "Size", fmtSize(t.fileSize));
	return "{\"title\":" + jstr(t.title) + ",\"artist\":" + jstr(t.artist) + ",\"album\":" + jstr(t.album)
		+ ",\"tags\":[" + left + "],\"file\":[" + right + "],\"path\":" + jstr(ti.shownPath)
		+ ",\"cover\":" + (ti.cover.empty() ? "false" : "true") + "}";
}

// ------------------------------------------------------------------ HTTP
void sendAll(int fd, const std::string& data) {
	size_t off = 0;
	while (off < data.size() && !g_stop) {
		fd_set w;
		FD_ZERO(&w);
		FD_SET(fd, &w);
		struct timeval tv = { 5, 0 };
		if (select(fd + 1, nullptr, &w, nullptr, &tv) <= 0) return;   // the client stopped listening
		const ssize_t n = send(fd, data.data() + off, data.size() - off, 0);
		if (n <= 0) return;
		off += (size_t)n;
	}
}

void respond(int fd, int code, const char* type, const std::string& body, const char* cache = "no-store") {
	const char* msg = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 404 ? "Not Found" : code == 413 ? "Payload Too Large" : code == 405 ? "Method Not Allowed" : "Service Unavailable";
	char head[320];
	snprintf(head, sizeof(head), "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: %s\r\nConnection: close\r\n\r\n", code, msg, type, body.size(), cache);
	sendAll(fd, std::string(head) + body);
}

void respondJson(int fd, const std::string& body) { respond(fd, 200, "application/json; charset=utf-8", body); }

bool waitReadable(int fd, int ms) {
	fd_set r;
	FD_ZERO(&r);
	FD_SET(fd, &r);
	struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
	return select(fd + 1, &r, nullptr, nullptr, &tv) > 0;
}

void handleClient(int fd) {
	std::string buf;
	size_t headEnd = std::string::npos;
	const uint32_t start = SDL_GetTicks();
	while (headEnd == std::string::npos && buf.size() < MAX_HEADER && SDL_GetTicks() - start < 6000 && !g_stop) {
		if (!waitReadable(fd, 500)) continue;
		char tmp[2048];
		const ssize_t n = recv(fd, tmp, sizeof(tmp), 0);
		if (n <= 0) return;
		buf.append(tmp, (size_t)n);
		headEnd = buf.find("\r\n\r\n");
	}
	if (headEnd == std::string::npos) { respond(fd, 400, "text/plain", "Bad request"); return; }

	const std::string head = buf.substr(0, headEnd);
	std::string body = buf.substr(headEnd + 4);
	const size_t lineEnd = head.find("\r\n");
	const std::string reqLine = head.substr(0, lineEnd);
	const size_t sp1 = reqLine.find(' ');
	const size_t sp2 = reqLine.find(' ', sp1 == std::string::npos ? 0 : sp1 + 1);
	if (sp1 == std::string::npos || sp2 == std::string::npos) { respond(fd, 400, "text/plain", "Bad request"); return; }
	const std::string method = reqLine.substr(0, sp1);
	std::string target = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);

	size_t contentLength = 0;
	{
		const std::string lower = lowerAscii(head);
		const size_t p = lower.find("\r\ncontent-length:");
		if (p != std::string::npos) contentLength = (size_t)strtoul(lower.c_str() + p + 17, nullptr, 10);
	}
	if (contentLength > MAX_BODY) { respond(fd, 413, "text/plain", "Too large"); return; }
	while (body.size() < contentLength && SDL_GetTicks() - start < 15000 && !g_stop) {
		if (!waitReadable(fd, 500)) continue;
		char tmp[4096];
		const ssize_t n = recv(fd, tmp, sizeof(tmp), 0);
		if (n <= 0) break;
		body.append(tmp, (size_t)n);
	}
	if (body.size() > contentLength) body.resize(contentLength);

	std::string path = target, query;
	const size_t qm = target.find('?');
	if (qm != std::string::npos) { path = target.substr(0, qm); query = target.substr(qm + 1); }
	const std::map<std::string, std::string> q = parseForm(query);

	if (method != "GET" && method != "POST") { respond(fd, 405, "text/plain", "Method not allowed"); return; }

	// The page itself: SD override first (for experimenting with the layout), embedded page otherwise.
	{
		std::string sdBody, sdMime;
			if (readSdPage(path, sdBody, sdMime)) { respond(fd, 200, sdMime.c_str(), sdBody, "no-cache"); return; }
	}
	if (path == "/" || path == "/index.html") { respond(fd, 200, "text/html; charset=utf-8", remote_page::html()); return; }	
	
	if (path == "/api/state") {
		SDL_LockMutex(g_mu);
		const std::string s = g_stateJson;
		SDL_UnlockMutex(g_mu);
		respondJson(fd, s);
		return;
	}
	std::string out;
	if (path == "/api/art") { // the cover of the song that is playing (nothing else can be asked for: no file names are taken from the request)
		bool busy = false;
		if (!lockCurrentTrack(busy)) { respond(fd, busy ? 503 : 404, "text/plain", busy ? "Busy" : "Nothing playing"); return; }
		const std::vector<uint8_t> data = g_track.cover;
		const std::string mime = g_track.coverMime;
		SDL_UnlockMutex(g_artMu);
		if (data.empty()) respond(fd, 404, "text/plain", "No cover");
		else respond(fd, 200, mime.c_str(), std::string((const char*)data.data(), data.size()));
		return;
	}
	if (path == "/api/info") { // the tags and file details of the song that is playing (what R3 shows on the Switch)
		bool busy = false;
		if (!lockCurrentTrack(busy)) { respond(fd, busy ? 503 : 404, "text/plain", busy ? "Busy" : "Nothing playing"); return; }
		if (!g_track.lyricsChecked) { // which .lrc file the lyrics come from (the Switch shows it too): looked for once per song
			g_track.lyricsChecked = true;
			lyrics::Lyrics ly;
			if (lyrics::load(g_track.path, ly) && !ly.file.empty()) {
				const size_t sl = ly.file.find_last_of('/');
				g_track.lyricsFile = sl == std::string::npos ? ly.file : ly.file.substr(sl + 1);
			}
		}
		const std::string json = infoJson(g_track);
		SDL_UnlockMutex(g_artMu);
		respondJson(fd, json);
		return;
	}
	if (path == "/api/search") { respondJson(fd, searchJson(get(q, "q"))); return; }
	if (path == "/api/list") { respondJson(fd, listJson(get(q, "kind"))); return; }
	if (path == "/api/group") { respondJson(fd, groupJson(get(q, "kind"), get(q, "name"), get(q, "sub"))); return; }
	if (path == "/api/recent") { respondJson(fd, recentJson()); return; }
	if (path == "/api/queue") {
		if (runOnMain([] { return buildQueue(); }, out)) respondJson(fd, out); else respond(fd, 503, "text/plain", "Busy");
		return;
	}
	if (path == "/api/radio") {
		if (runOnMain([] { return buildRadio(); }, out)) respondJson(fd, out); else respond(fd, 503, "text/plain", "Busy");
		return;
	}
	if (path == "/api/history") {
		const bool most = get(q, "most") == "1";
		if (runOnMain([most] {
				const std::vector<history::Entry> es = most ? history::mostPlayed() : history::recent();
				std::string o = "{\"items\":[";
				bool first = true;
				size_t n = 0;
				for (const history::Entry& e : es) {
					if (!validPath(e.path) || n++ >= MAX_ROWS) continue;
					if (!first) o += ",";
					first = false;
					std::string t = trackJson(e.path, e.title.empty() ? baseTitle(e.path) : e.title, e.artist, e.album);
					t.pop_back();
					o += t + ",\"n\":" + std::to_string(e.plays) + ",\"w\":" + std::to_string((long long)e.lastPlayed) + "}";
				}
				return o + "]}";
			}, out)) respondJson(fd, out); else respond(fd, 503, "text/plain", "Busy");
		return;
	}
	if (path == "/api/playlists") {
		if (runOnMain([] {
				std::string o = "{\"groups\":[";
				bool first = true;
				for (const library::Playlist& p : library::listPlaylists(player::musicFolder())) {
					if (!validPath(p.path)) continue;
					if (!first) o += ",";
					first = false;
					o += "{\"n\":" + jstr(p.name) + ",\"s\":" + jstr(p.path) + ",\"c\":0}";
				}
				return o + "]}";
			}, out)) respondJson(fd, out); else respond(fd, 503, "text/plain", "Busy");
		return;
	}
	if (path == "/api/playlist") {
		const std::string file = get(q, "path");
		if (runOnMain([file] { return describePaths(library::loadPlaylist(file)); }, out)) respondJson(fd, out); else respond(fd, 503, "text/plain", "Busy");
		return;
	}
	if (path == "/api/cmd" && method == "POST") {
		const std::map<std::string, std::string> f = parseForm(body);
		if (runOnMain([f] { return runCommand(f); }, out)) respondJson(fd, out); else respond(fd, 503, "text/plain", "Busy");
		return;
	}
	respond(fd, 404, "text/plain", "Not found");
}

// ------------------------------------------------------------------ server thread
// The address of this console on the network (a UDP "connection" to the broadcast address sends nothing, but tells which address would be used)
std::string localIp() {
	std::string ip;
	const int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) return ip;
	int on = 1;
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
	struct sockaddr_in to = {};
	to.sin_family = AF_INET;
	to.sin_port = htons(9);
	to.sin_addr.s_addr = inet_addr("255.255.255.255");
	if (connect(s, (struct sockaddr*)&to, sizeof(to)) == 0) {
		struct sockaddr_in local = {};
		socklen_t len = sizeof(local);
		if (getsockname(s, (struct sockaddr*)&local, &len) == 0 && local.sin_addr.s_addr != 0) ip = inet_ntoa(local.sin_addr);
	}
	close(s);
	return ip;
}

int openListener(int portNo, std::string& err) {
	const int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0) { err = "no socket"; return -1; }
	int on = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	struct sockaddr_in a = {};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	a.sin_port = htons((uint16_t)portNo);
	if (bind(s, (struct sockaddr*)&a, sizeof(a)) != 0) { err = "port " + std::to_string(portNo) + " is in use"; close(s); return -1; }
	if (listen(s, 8) != 0) { err = "cannot listen"; close(s); return -1; }
	return s;
}

void setAddress(const std::string& a, const std::string& problem) {
	SDL_LockMutex(g_mu);
	g_address = a;
	g_problem = problem;
	SDL_UnlockMutex(g_mu);
}

int clientMain(void* arg) {
	const int cs = (int)(intptr_t)arg;
	handleClient(cs);
	close(cs);
	g_active--;
	return 0;
}

int threadMain(void* arg) {
	const int portNo = (int)(intptr_t)arg;
#ifdef __SWITCH__
	socketInitializeDefault(); // (the network service, already running if the FTP server started it)
#endif
	int ls = -1;
	uint32_t lastTry = 0, lastIp = 0;
	std::string ip;
	while (!g_stop) {
		const uint32_t now = SDL_GetTicks();
		if (ls < 0) {
			if (lastTry != 0 && now - lastTry < 3000) { SDL_Delay(100); continue; }
			lastTry = now;
			if (!wifiConnected()) { setAddress("", "waiting for Wi-Fi"); continue; }
			std::string err;
			ls = openListener(portNo, err);
			if (ls < 0) { setAddress("", err); continue; }
			ip = localIp();
			lastIp = now;
			setAddress(ip.empty() ? "" : "http://" + ip + ":" + std::to_string(portNo), ip.empty() ? "no network address" : "");
			if (ip.empty()) { close(ls); ls = -1; }
			continue;
		}
		if (now - lastIp > 5000) { // the address can change (another network, Wi-Fi back on): look again now and then
			lastIp = now;
			const std::string nip = localIp();
			if (nip.empty() || !wifiConnected()) { close(ls); ls = -1; lastTry = 0; setAddress("", "waiting for Wi-Fi"); continue; }
			if (nip != ip) { ip = nip; setAddress("http://" + ip + ":" + std::to_string(portNo), ""); }
		}
		if (!waitReadable(ls, 300)) continue;
		const int cs = accept(ls, nullptr, nullptr);
		if (cs < 0) continue;
		// A browser opens several connections at once (and some stay silent): each is answered on its own thread, so one
		// slow connection does not hold up the others. Only a few at a time; beyond that the server thread answers itself.
		if (g_active < 5) {
			g_active++;
			SDL_Thread* t = SDL_CreateThreadWithStackSize(clientMain, "remote client", 512 * 1024, (void*)(intptr_t)cs);
			if (t) { SDL_DetachThread(t); continue; }
			g_active--;
		}
		handleClient(cs);
		close(cs);
	}
	if (ls >= 0) close(ls);
	for (int i = 0; i < 40 && g_active > 0; i++) SDL_Delay(100);   // let the answers in progress finish
	if (g_active > 0) exitguard::leftBehind();                      // (a connection that does not finish keeps its thread)
	setAddress("", "");
	return 0;
}

void startServer() {
	if (g_thread) return;
	if (!g_mu) { g_mu = SDL_CreateMutex(); g_cv = SDL_CreateCond(); }
	if (!g_artMu) g_artMu = SDL_CreateMutex();
	if (!g_sdMu) g_sdMu = SDL_CreateMutex();
	
#ifdef __SWITCH__
	romfsInit(); // Mount the read-only romfs
#endif

	//mkdir("sdmc:/switch/shaderfun/remote", 0777);   // harmless if it already exists
	g_stop = false;
	setAddress("", "starting");
	g_thread = SDL_CreateThread(threadMain, "remote", (void*)(intptr_t)port());
}

void stopServer() {
	if (!g_thread) return;
	g_stop = true;
	SDL_LockMutex(g_mu);
	SDL_CondBroadcast(g_cv);
	SDL_UnlockMutex(g_mu);
	SDL_WaitThread(g_thread, nullptr);   // (it notices within a third of a second)
	g_thread = nullptr;
	SDL_LockMutex(g_mu);
	g_jobs.clear();
	SDL_UnlockMutex(g_mu);
	
#ifdef __SWITCH__
	romfsExit();
#endif

	setAddress("", "");
}

} // namespace

bool enabled() { return player::configInt("remote_on", 0) != 0; }

int port() {
	const int p = player::configInt("remote_port", DEFAULT_PORT);
	return (p >= 1 && p <= 65535) ? p : DEFAULT_PORT;
}

void init() {
	if (!g_mu) { g_mu = SDL_CreateMutex(); g_cv = SDL_CreateCond(); }
	if (!g_artMu) g_artMu = SDL_CreateMutex();
	if (!g_sdMu) g_sdMu = SDL_CreateMutex();
	
#ifdef __SWITCH__
	romfsInit();
#endif

	//mkdir("sdmc:/switch/shaderfun/remote", 0777);   // harmless if it already exists
	if (enabled()) startServer();
}

void setEnabled(bool on) {
	player::setConfigInt("remote_on", on ? 1 : 0);
	if (on) startServer(); else stopServer();
}

bool setPort(int p) {
	if (p < 1 || p > 65535) return false;
	player::setConfigInt("remote_port", p);
	if (g_thread) { stopServer(); startServer(); }
	return true;
}

std::string address() {
	if (!g_mu) return "";
	SDL_LockMutex(g_mu);
	const std::string a = g_address;
	SDL_UnlockMutex(g_mu);
	return a;
}

std::string status() {
	if (!enabled()) return "off";
	if (!g_mu) return "starting";
	SDL_LockMutex(g_mu);
	const std::string a = g_address, p = g_problem;
	SDL_UnlockMutex(g_mu);
	if (!a.empty()) return a;   // just the address: it is what the row is for, and it has to fit
	return p.empty() ? "starting" : p;
}

void poll() {
	if (!g_thread || !g_mu) return;
	// the commands that came in (run outside the lock: they can take a moment)
	std::deque<std::shared_ptr<Job>> todo;
	SDL_LockMutex(g_mu);
	todo.swap(g_jobs);
	SDL_UnlockMutex(g_mu);
	for (std::shared_ptr<Job>& j : todo) {
		bool skip;
		SDL_LockMutex(g_mu); skip = j->abandoned; SDL_UnlockMutex(g_mu);
		if (skip) continue;
		const std::string r = j->fn();
		SDL_LockMutex(g_mu);
		j->result = r;
		j->done = true;
		SDL_UnlockMutex(g_mu);
	}
	if (!todo.empty()) {
		SDL_LockMutex(g_mu);
		SDL_CondBroadcast(g_cv);
		SDL_UnlockMutex(g_mu);
	}
	// what is playing, for the page (about 4 times a second)
	const uint32_t now = SDL_GetTicks();
	if (now - g_lastPublish >= 250 || !todo.empty()) {
		g_lastPublish = now;
		const std::string s = buildState();
		SDL_LockMutex(g_mu);
		g_stateJson = s;
		SDL_UnlockMutex(g_mu);
	}
}

uint32_t queueChanges() { return g_queueChanges; }

uint32_t playlistChanges() { return g_playlistChanges; }

void shutdown() { 
	stopServer(); 
#ifdef __SWITCH__
	romfsExit(); // Ensure it's unmounted on full app exit
#endif
}

} // namespace remote
