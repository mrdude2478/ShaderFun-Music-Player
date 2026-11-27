#include "exitguard.h"
#include "scrobble.h"
#include "db.h"
#include "netstatus.h"
#include "player.h"

#include <SDL2/SDL.h>
#include <curl/curl.h>
#include <sqlite3.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <atomic>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace scrobble {
namespace {

const char* const USER_AGENT = "ShaderFun-Switch/1.0";
const char* const DEFAULT_URL = "https://api.listenbrainz.org";
const size_t MAX_BODY = 64 * 1024;
const int BATCH = 50;                       // plays per request (the server accepts many more)
const uint32_t FETCH_EVERY_MS = 20000;      // how often the history is looked at for plays to send

// plays.lb_sent: 0 = to be sent, 1 = sent, 2 = could not be sent (no artist or title, or the server refused it), 3 = made while scrobbling was off
struct Item { int64_t id = 0; int64_t listenedAt = 0; std::string artist, title, album; int duration = 0; };
struct Now { std::string artist, title, album; int duration = 0; };

SDL_Thread* g_thread = nullptr;
SDL_mutex* g_mu = nullptr;
SDL_cond* g_cv = nullptr;
bool g_quit = false;
volatile int g_abort = 0;    // set when the app closes: a request in progress stops at once (see onProgress)
volatile int g_exited = 0;   // the worker thread has finished: shutdown() may join it instead of leaving it running
std::vector<Item> g_batch;                  // handed from the database thread to the sender
bool g_batchReady = false;
Now g_now;
bool g_nowPending = false;

// shared state (guarded by g_mu)
std::string g_tokenCopy, g_urlCopy;         // what the sender uses
int g_state = 0;                            // 0 nothing sent yet, 1 fine, 2 token rejected, 3 server problem
std::string g_error;
int64_t g_lastOk = 0;
std::string g_badToken;                     // a token the server rejected: not used again until it changes
int g_waiting = 0, g_earlier = 0;
uint32_t g_backoffMs = 0;

std::atomic<bool> g_fetching(false);
std::atomic<uint32_t> g_nextFetch(0);
uint32_t g_lastPoll = 0;                    // main thread

// ------------------------------------------------------------------ small helpers
std::string trim(const std::string& s) {
	size_t a = 0, b = s.size();
	while (a < b && (unsigned char)s[a] <= ' ') a++;
	while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
	return s.substr(a, b - a);
}

std::string baseUrl() {
	std::string u = trim(player::configString("lb_url", ""));
	if (u.empty()) u = DEFAULT_URL;
	while (!u.empty() && u.back() == '/') u.pop_back();
	return u;
}

bool fileExists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }

// the certificate bundle used to check the server (in the app, or on the SD card); "" = none
std::string caPath() {
	static std::string cached;
	static bool done = false;
	if (!done) {
		done = true;
		if (fileExists("romfs:/cacert.pem")) cached = "romfs:/cacert.pem";
		else if (fileExists("sdmc:/switch/shaderfun/cacert.pem")) cached = "sdmc:/switch/shaderfun/cacert.pem";
	}
	return cached;
}

bool needsCa(const std::string& url) { return url.compare(0, 8, "https://") == 0; }

// text that is safe inside a JSON string, and valid UTF-8 (tags with broken characters would make the server refuse the whole request)
std::string jsonString(const std::string& s) {
	std::string out = "\"";
	for (size_t i = 0; i < s.size();) {
		const unsigned char c = (unsigned char)s[i];
		if (c < 0x80) {
			if (c == '"') out += "\\\"";
			else if (c == '\\') out += "\\\\";
			else if (c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
			else out += (char)c;
			i++;
			continue;
		}
		int len = (c >= 0xF0 && c < 0xF8) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC2) ? 2 : 0;
		if (c >= 0xF8) len = 0;
		bool ok = len > 0 && i + (size_t)len <= s.size();
		for (int k = 1; ok && k < len; k++) if (((unsigned char)s[i + (size_t)k] & 0xC0) != 0x80) ok = false;
		if (ok) { out.append(s, i, (size_t)len); i += (size_t)len; }
		else { out += '?'; i++; }
	}
	out += '"';
	return out;
}

std::string trackMetadata(const std::string& artist, const std::string& title, const std::string& album, int durationSeconds) {
	std::string j = "{\"artist_name\":" + jsonString(artist) + ",\"track_name\":" + jsonString(title);
	if (!album.empty()) j += ",\"release_name\":" + jsonString(album);
	j += ",\"additional_info\":{\"media_player\":\"ShaderFun Switch\",\"submission_client\":\"ShaderFun Switch\",\"submission_client_version\":\"1.0\"";
	if (durationSeconds > 0) j += ",\"duration_ms\":" + std::to_string((long long)durationSeconds * 1000);
	j += "}}";
	return j;
}

std::string listensJson(const std::vector<Item>& items) {
	std::string j = "{\"listen_type\":\"import\",\"payload\":[";
	for (size_t i = 0; i < items.size(); i++) {
		if (i) j += ",";
		j += "{\"listened_at\":" + std::to_string((long long)items[i].listenedAt) + ",\"track_metadata\":" +
			trackMetadata(items[i].artist, items[i].title, items[i].album, items[i].duration) + "}";
	}
	j += "]}";
	return j;
}

// ------------------------------------------------------------------ HTTP
size_t onData(char* ptr, size_t size, size_t nmemb, void* user) {
	std::string* body = (std::string*)user;
	const size_t n = size * nmemb;
	if (body->size() + n > MAX_BODY) return 0;
	body->append(ptr, n);
	return n;
}

// curl asks this while a request runs: returning non-zero stops it, so closing the app never waits for the network
int onProgress(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
	return g_abort ? 1 : 0;
}

// 0 = a response arrived (status = the HTTP status); otherwise a curl error code
int httpPost(const std::string& url, const std::string& token, const std::string& json, long& status, std::string& body, std::string& err) {
	body.clear();
	status = 0;
	CURL* c = curl_easy_init();
	if (!c) { err = "curl could not start"; return -1; }
	struct curl_slist* headers = nullptr;
	headers = curl_slist_append(headers, ("Authorization: Token " + token).c_str());
	headers = curl_slist_append(headers, "Content-Type: application/json");
	curl_easy_setopt(c, CURLOPT_URL, url.c_str());
	curl_easy_setopt(c, CURLOPT_POST, 1L);
	curl_easy_setopt(c, CURLOPT_POSTFIELDS, json.c_str());
	curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)json.size());
	curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onData);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
	curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);   // (the token is never sent anywhere else)
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
	if (needsCa(url)) { // always checked: the token must not go to an unverified server
		curl_easy_setopt(c, CURLOPT_CAINFO, caPath().c_str());
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
	}
	const CURLcode rc = curl_easy_perform(c);
	if (rc != CURLE_OK) err = curl_easy_strerror(rc);
	else curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
	curl_slist_free_all(headers);
	curl_easy_cleanup(c);
	return rc == CURLE_OK ? 0 : (int)rc;
}

// ------------------------------------------------------------------ sender thread
void setState(int state, const std::string& error) {
	SDL_LockMutex(g_mu);
	g_state = state;
	g_error = error;
	if (state == 1) { g_lastOk = (int64_t)time(NULL); g_backoffMs = 0; }
	SDL_UnlockMutex(g_mu);
}

void markPlays(const std::vector<int64_t>& sent, const std::vector<int64_t>& rejected) {
	if (sent.empty() && rejected.empty()) return;
	db::postHistory([sent, rejected](sqlite3* h) {
		sqlite3_stmt* st = nullptr;
		if (sqlite3_prepare_v2(h, "UPDATE plays SET lb_sent=?1 WHERE id=?2;", -1, &st, nullptr) != SQLITE_OK) return;
		db::exec(h, "BEGIN;");
		for (int64_t id : sent) { sqlite3_bind_int(st, 1, 1); sqlite3_bind_int64(st, 2, (sqlite3_int64)id); sqlite3_step(st); sqlite3_reset(st); }
		for (int64_t id : rejected) { sqlite3_bind_int(st, 1, 2); sqlite3_bind_int64(st, 2, (sqlite3_int64)id); sqlite3_step(st); sqlite3_reset(st); }
		db::exec(h, "COMMIT;");
		sqlite3_finalize(st);
	});
}

void backoff() {
	SDL_LockMutex(g_mu);
	g_backoffMs = g_backoffMs == 0 ? 30000 : (g_backoffMs * 2 > 300000 ? 300000 : g_backoffMs * 2); // 30 s, 1 min, 2 min ... at most 5 min
	g_nextFetch = SDL_GetTicks() + g_backoffMs;
	SDL_UnlockMutex(g_mu);
}

void sendBatch(std::vector<Item>& items, const std::string& token, const std::string& base) {
	std::vector<int64_t> sent, rejected;
	std::vector<Item> ok;
	for (const Item& it : items) { // a listen needs an artist and a title
		if (it.artist.empty() || it.title.empty()) rejected.push_back(it.id); else ok.push_back(it);
	}
	bool retry = false;
	const std::string url = base + "/1/submit-listens";
	if (!ok.empty()) {
		long status = 0;
		std::string body, err;
		int rc = httpPost(url, token, listensJson(ok), status, body, err);
		if (rc != 0) { retry = true; setState(3, "cannot reach the server (" + err + ")"); }
		else if (status == 200) { for (const Item& it : ok) sent.push_back(it.id); setState(1, ""); }
		else if (status == 401) {
			retry = true;
			SDL_LockMutex(g_mu); g_badToken = token; SDL_UnlockMutex(g_mu);
			setState(2, "the token was rejected");
		}
		else if (status == 429 || status >= 500) { retry = true; setState(3, "the server is busy (" + std::to_string(status) + ")"); }
		else if (ok.size() > 1) { // one bad listen refuses the whole request: send them one by one to find it
			for (const Item& it : ok) {
				std::vector<Item> one(1, it);
				rc = httpPost(url, token, listensJson(one), status, body, err);
				if (rc != 0) { retry = true; setState(3, "cannot reach the server (" + err + ")"); break; }
				if (status == 200) { sent.push_back(it.id); setState(1, ""); }
				else if (status == 401 || status == 429 || status >= 500) { retry = true; setState(status == 401 ? 2 : 3, status == 401 ? "the token was rejected" : "the server is busy"); break; }
				else rejected.push_back(it.id); // this one is refused for good
			}
		}
		else { rejected.push_back(ok[0].id); setState(1, ""); } // refused for good (for example a time in the future)
	}
	markPlays(sent, rejected);
	if (retry) backoff();
	else g_nextFetch = (items.size() >= (size_t)BATCH) ? SDL_GetTicks() : SDL_GetTicks() + FETCH_EVERY_MS; // more waiting: straight away
}

void sendNow(const Now& n, const std::string& token, const std::string& base) {
	const std::string json = "{\"listen_type\":\"playing_now\",\"payload\":[{\"track_metadata\":" + trackMetadata(n.artist, n.title, n.album, n.duration) + "}]}";
	long status = 0;
	std::string body, err;
	httpPost(base + "/1/submit-listens", token, json, status, body, err); // (not retried: it is only about this moment)
	if (status == 401) { SDL_LockMutex(g_mu); g_badToken = token; SDL_UnlockMutex(g_mu); setState(2, "the token was rejected"); }
}

int threadMain(void*) {
#ifdef __SWITCH__
	socketInitializeDefault();
#endif
	curl_global_init(CURL_GLOBAL_DEFAULT);
	SDL_LockMutex(g_mu);
	while (!g_quit) {
		while (!g_quit && !g_batchReady && !g_nowPending) SDL_CondWait(g_cv, g_mu);
		if (g_quit) break;
		const std::string token = g_tokenCopy, base = g_urlCopy;
		if (g_nowPending) {
			const Now n = g_now;
			g_nowPending = false;
			SDL_UnlockMutex(g_mu);
			sendNow(n, token, base);
			SDL_LockMutex(g_mu);
			continue;
		}
		std::vector<Item> items;
		items.swap(g_batch);
		g_batchReady = false;
		SDL_UnlockMutex(g_mu);
		sendBatch(items, token, base);
		g_fetching = false;
		SDL_LockMutex(g_mu);
	}
	SDL_UnlockMutex(g_mu);
	curl_global_cleanup();
	g_exited = 1;
	return 0;
}

void ensureThread() {
	if (!g_mu) { g_mu = SDL_CreateMutex(); g_cv = SDL_CreateCond(); }
	if (!g_thread) { g_exited = 0; g_thread = SDL_CreateThread(threadMain, "scrobble", nullptr); }
}

// runs on the database thread: the plays that wait to be sent go to the sender
void fetchJob(sqlite3* h) {
	std::vector<Item> items;
	int waiting = 0, earlier = 0;
	sqlite3_stmt* st = nullptr;
	if (sqlite3_prepare_v2(h, "SELECT id,played_at,seconds,title,artist,album,duration FROM plays WHERE lb_sent=0 ORDER BY id LIMIT 50;", -1, &st, nullptr) == SQLITE_OK) {
		auto col = [&](int i) { const unsigned char* t = sqlite3_column_text(st, i); return t ? std::string((const char*)t) : std::string(); };
		while (sqlite3_step(st) == SQLITE_ROW) {
			Item it;
			it.id = (int64_t)sqlite3_column_int64(st, 0);
			const int64_t playedAt = (int64_t)sqlite3_column_int64(st, 1);
			const int64_t listened = (int64_t)sqlite3_column_int64(st, 2);
			it.listenedAt = playedAt - listened; // the time the song started: it was logged after half of it
			it.title = col(3); it.artist = col(4); it.album = col(5);
			it.duration = sqlite3_column_int(st, 6);
			items.push_back(std::move(it));
		}
		sqlite3_finalize(st);
	}
	if (sqlite3_prepare_v2(h, "SELECT SUM(lb_sent=0), SUM(lb_sent=3) FROM plays;", -1, &st, nullptr) == SQLITE_OK) {
		if (sqlite3_step(st) == SQLITE_ROW) { waiting = sqlite3_column_int(st, 0); earlier = sqlite3_column_int(st, 1); }
		sqlite3_finalize(st);
	}
	SDL_LockMutex(g_mu);
	g_waiting = waiting;
	g_earlier = earlier;
	if (items.empty()) {
		g_fetching = false;
	}
	else {
		g_batch.swap(items);
		g_batchReady = true;
		SDL_CondSignal(g_cv);
	}
	SDL_UnlockMutex(g_mu);
}

std::string clockText(int64_t t) {
	char buf[16] = "";
	time_t tt = (time_t)t;
	struct tm* p = localtime(&tt);
	if (p) { struct tm tmv = *p; strftime(buf, sizeof(buf), "%H:%M", &tmv); }
	return buf;
}

} // namespace

void init() {
	if (!g_mu) { g_mu = SDL_CreateMutex(); g_cv = SDL_CreateCond(); }
	g_nextFetch = SDL_GetTicks() + 5000;
}

bool serviceOn() { return player::configInt("lb_enabled", 0) != 0; }

std::string token() { return trim(player::configString("lb_token", "")); }

void setToken(const std::string& t) {
	player::setConfigString("lb_token", trim(t));
	if (g_mu) { SDL_LockMutex(g_mu); g_badToken.clear(); g_state = 0; g_error.clear(); SDL_UnlockMutex(g_mu); }
	g_nextFetch = 0; // try at once
}

bool readyForNewPlays() { return serviceOn() && !token().empty(); }

int waiting() { return g_waiting; }
int earlierPlays() { return g_earlier; }

void kick() { g_nextFetch = 0; }

std::string status() {
	if (!serviceOn()) return "off";
	if (token().empty()) return "needs a token (listenbrainz.org/settings)";
	if (needsCa(baseUrl()) && caPath().empty()) return "needs cacert.pem (see the README)";
	if (!db::historyReady()) return "the history is not available";
	std::string s;
	int state, waitingNow;
	int64_t lastOk;
	std::string error;
	if (g_mu) { SDL_LockMutex(g_mu); state = g_state; error = g_error; lastOk = g_lastOk; waitingNow = g_waiting; SDL_UnlockMutex(g_mu); }
	else { state = 0; lastOk = 0; waitingNow = 0; }
	if (!wifiConnected()) s = "waiting for Wi-Fi";
	else if (state == 2) s = "token rejected: check it";
	else if (state == 3) s = "problem: " + error;
	else s = lastOk > 0 ? "on  -  last sent " + clockText(lastOk) : std::string("on");
	if (waitingNow > 0) s += "  -  " + std::to_string(waitingNow) + " waiting";
	return s;
}

void poll() {
	const uint32_t now = SDL_GetTicks();
	if (!g_mu || now - g_lastPoll < 1000) return;
	g_lastPoll = now;
	const std::string tok = token(), base = baseUrl();
	SDL_LockMutex(g_mu);
	g_tokenCopy = tok;
	g_urlCopy = base;
	const bool bad = !g_badToken.empty() && g_badToken == tok;
	SDL_UnlockMutex(g_mu);
	if (!serviceOn() || tok.empty() || bad) return;
	if (needsCa(base) && caPath().empty()) return;
	if (!wifiConnected() || !db::historyReady()) return;
	if (!g_fetching && now >= g_nextFetch) {
		ensureThread();
		g_fetching = true;
		g_nextFetch = now + FETCH_EVERY_MS;
		if (!db::postHistory(fetchJob)) g_fetching = false;
	}
}

void nowPlaying(const std::string& artist, const std::string& title, const std::string& album, int durationSeconds) {
	if (!readyForNewPlays() || player::configInt("lb_now", 1) == 0 || artist.empty() || title.empty()) return;
	if (!wifiConnected() || (needsCa(baseUrl()) && caPath().empty())) return;
	ensureThread();
	SDL_LockMutex(g_mu);
	if (!g_badToken.empty() && g_badToken == token()) { SDL_UnlockMutex(g_mu); return; }
	g_tokenCopy = token();
	g_urlCopy = baseUrl();
	g_now.artist = artist; g_now.title = title; g_now.album = album; g_now.duration = durationSeconds;
	g_nowPending = true;
	SDL_CondSignal(g_cv);
	SDL_UnlockMutex(g_mu);
}

void sendEarlier() {
	db::postHistory([](sqlite3* h) { db::exec(h, "UPDATE plays SET lb_sent=0 WHERE lb_sent=3;"); });
	g_nextFetch = 0;
}

void shutdown() {
	if (!g_thread) return;
	SDL_LockMutex(g_mu);
	g_quit = true;
	g_abort = 1;
	SDL_CondBroadcast(g_cv);
	SDL_UnlockMutex(g_mu);
	// Wait for the thread (a request in progress stops within a moment). A thread still running when main() returns would crash the
	// app: its code is gone by then. Only a thread that is really stuck is left behind.
	for (int i = 0; i < 150 && !g_exited; i++) SDL_Delay(10);
	if (g_exited) SDL_WaitThread(g_thread, nullptr);
	else { exitguard::leftBehind(); SDL_DetachThread(g_thread); }
	g_thread = nullptr;
}

} // namespace scrobble
