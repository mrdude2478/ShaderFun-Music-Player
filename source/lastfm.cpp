#include "exitguard.h"
#include "lastfm.h"
#include "db.h"
#include "lfmutil.h"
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
#include <deque>
#include <map>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace lastfm {
namespace {

const char* const API_URL = "https://ws.audioscrobbler.com/2.0/";
const char* const USER_AGENT = "ShaderFun-Switch/1.0";
const size_t MAX_BODY = 64 * 1024;
const int BATCH = 50;                       // plays per request (the most Last.fm takes in one)
const uint32_t FETCH_EVERY_MS = 20000;      // how often the history is looked at for plays to send

// plays.lfm_sent: 0 = to be sent, 1 = sent, 2 = could not be sent (no artist or title, too short, or Last.fm refused it), 3 = made while Last.fm was off
struct Item { int64_t id = 0; int64_t listenedAt = 0; std::string artist, title, album; int duration = 0; };
struct Now { std::string artist, title, album; int duration = 0; };
struct Creds { std::string key, secret, session; };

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
bool g_loginPending = false;                // a sign-in waits for the sender
std::string g_loginUser, g_loginPass;       // (the password is wiped as soon as the request has been made)
bool g_loginDone = false;                   // the sender's answer, for the main thread
bool g_loginOk = false;
std::string g_loginKey, g_loginName, g_loginMsg;
bool g_signing = false;
std::deque<std::pair<std::string, std::string>> g_loves;   // (artist, title) waiting to be loved
std::string g_loveMsg;
std::atomic<uint32_t> g_loveCount(0);

// shared state (guarded by g_mu)
Creds g_creds;                              // what the sender uses (copied from the settings by poll())
int g_state = 0;                            // 0 nothing sent yet, 1 fine, 2 session refused, 3 server problem, 4 key / secret refused
std::string g_error;
int64_t g_lastOk = 0;
std::string g_badPrint;                     // key|secret|session that Last.fm refused: not used again until one of them changes
int g_waiting = 0;
uint32_t g_backoffMs = 0;
std::string g_message;

std::atomic<bool> g_fetching(false);
std::atomic<uint32_t> g_nextFetch(0);
std::atomic<uint32_t> g_changes(0);
uint32_t g_lastPoll = 0;                    // main thread

// ------------------------------------------------------------------ small helpers
std::string trim(const std::string& s) {
	size_t a = 0, b = s.size();
	while (a < b && (unsigned char)s[a] <= ' ') a++;
	while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
	return s.substr(a, b - a);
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

std::string fingerprint(const Creds& c) { return c.key + "|" + c.secret + "|" + c.session; }

void changed() { g_changes++; }

// ------------------------------------------------------------------ HTTP
size_t onData(char* ptr, size_t size, size_t nmemb, void* user) {
	std::string* body = (std::string*)user;
	const size_t n = size * nmemb;
	if (body->size() + n > MAX_BODY) return 0;
	body->append(ptr, n);
	return n;
}

struct Reply {
	int rc = -1;                // 0 = an answer arrived, otherwise a curl error code
	long http = 0;
	int apiError = 0;           // Last.fm's own error number (0 = none)
	std::string body, err, message;
};

// curl asks this while a request runs: returning non-zero stops it, so closing the app never waits for the network
int onProgress(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
	return g_abort ? 1 : 0;
}

// A signed request: the parameters get their api_sig, and the answer is asked for as JSON.
Reply callApi(std::map<std::string, std::string> params, const std::string& secret) {
	Reply r;
	if (caPath().empty()) { r.err = "cacert.pem is missing"; return r; }
	params["api_sig"] = lfmutil::sign(params, secret);
	params["format"] = "json";
	const std::string form = lfmutil::formBody(params);
	CURL* c = curl_easy_init();
	if (!c) { r.err = "curl could not start"; return r; }
	curl_easy_setopt(c, CURLOPT_URL, API_URL);
	curl_easy_setopt(c, CURLOPT_POST, 1L);
	curl_easy_setopt(c, CURLOPT_POSTFIELDS, form.c_str());
	curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)form.size());
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onData);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
	curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);   // (the password and session key are never sent anywhere else)
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
	curl_easy_setopt(c, CURLOPT_CAINFO, caPath().c_str());   // always checked: the password must not go to an unverified server
	curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
	curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
	const CURLcode rc = curl_easy_perform(c);
	if (rc != CURLE_OK) r.err = curl_easy_strerror(rc);
	else curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.http);
	curl_easy_cleanup(c);
	r.rc = rc == CURLE_OK ? 0 : (int)rc;
	if (r.rc == 0) {
		lfmutil::jsonInt(r.body, "error", r.apiError);
		lfmutil::jsonStr(r.body, "message", r.message);
	}
	return r;
}

enum Outcome { OUT_OK, OUT_RETRY, OUT_BAD_SESSION, OUT_BAD_KEY, OUT_REFUSED };

Outcome classify(const Reply& r, std::string& why) {
	if (r.rc != 0) { why = "cannot reach Last.fm (" + r.err + ")"; return OUT_RETRY; }
	if (r.apiError == 0) {
		if (r.http == 200) return OUT_OK;
		if (r.http == 429 || r.http >= 500) { why = "Last.fm is busy (" + std::to_string(r.http) + ")"; return OUT_RETRY; }
		why = "Last.fm answered " + std::to_string(r.http);
		return OUT_REFUSED;
	}
	switch (r.apiError) {
	case 4: case 9: why = "session no longer valid: sign in again"; return OUT_BAD_SESSION;
	case 10: why = "API key rejected: check it"; return OUT_BAD_KEY;
	case 13: why = "request not accepted: check the API secret"; return OUT_BAD_KEY;
	case 26: why = "the API key was suspended by Last.fm"; return OUT_BAD_KEY;
	case 8: case 11: case 16: case 29: why = r.message.empty() ? std::string("Last.fm is busy") : r.message; return OUT_RETRY;   // (29 = rate limit)
	default: why = r.message.empty() ? "Last.fm error " + std::to_string(r.apiError) : r.message; return OUT_REFUSED;
	}
}

// ------------------------------------------------------------------ sender thread
void setState(int state, const std::string& error) {
	SDL_LockMutex(g_mu);
	const bool differs = (g_state != state) || (g_error != error);
	g_state = state;
	g_error = error;
	if (state == 1) { g_lastOk = (int64_t)time(NULL); g_backoffMs = 0; }
	SDL_UnlockMutex(g_mu);
	if (differs) changed();
}

void markPlays(const std::vector<int64_t>& sent, const std::vector<int64_t>& rejected) {
	if (sent.empty() && rejected.empty()) return;
	db::postHistory([sent, rejected](sqlite3* h) {
		sqlite3_stmt* st = nullptr;
		if (sqlite3_prepare_v2(h, "UPDATE plays SET lfm_sent=?1 WHERE id=?2;", -1, &st, nullptr) != SQLITE_OK) return;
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

void refuse(const Outcome o, const std::string& why, const Creds& c) {
	if (o == OUT_BAD_SESSION || o == OUT_BAD_KEY) {
		SDL_LockMutex(g_mu); g_badPrint = fingerprint(c); SDL_UnlockMutex(g_mu);
		setState(o == OUT_BAD_SESSION ? 2 : 4, why);
	}
	else setState(3, why);
}

// one request with up to 50 plays: track.scrobble
Reply scrobbleCall(const std::vector<Item>& items, const Creds& c) {
	std::map<std::string, std::string> p;
	p["method"] = "track.scrobble";
	p["api_key"] = c.key;
	p["sk"] = c.session;
	for (size_t i = 0; i < items.size(); i++) {
		const std::string n = "[" + std::to_string(i) + "]";
		p["artist" + n] = lfmutil::cleanUtf8(items[i].artist);
		p["track" + n] = lfmutil::cleanUtf8(items[i].title);
		p["timestamp" + n] = std::to_string((long long)items[i].listenedAt);
		if (!items[i].album.empty()) p["album" + n] = lfmutil::cleanUtf8(items[i].album);
		if (items[i].duration > 0) p["duration" + n] = std::to_string(items[i].duration);
	}
	return callApi(p, c.secret);
}

void sendBatch(std::vector<Item>& items, const Creds& c) {
	std::vector<int64_t> sent, rejected;
	std::vector<Item> ok;
	for (const Item& it : items) { // a scrobble needs an artist and a title, and Last.fm does not count songs shorter than 30 seconds
		if (it.artist.empty() || it.title.empty() || (it.duration > 0 && it.duration < 30)) rejected.push_back(it.id); else ok.push_back(it);
	}
	bool retry = false;
	if (!ok.empty()) {
		std::string why;
		const Outcome o = classify(scrobbleCall(ok, c), why);
		if (o == OUT_OK) { for (const Item& it : ok) sent.push_back(it.id); setState(1, ""); }
		else if (o == OUT_RETRY || o == OUT_BAD_SESSION || o == OUT_BAD_KEY) { retry = true; refuse(o, why, c); }
		else if (ok.size() > 1) { // one bad play refuses the whole request: send them one by one to find it
			for (const Item& it : ok) {
				std::vector<Item> one(1, it);
				const Outcome o1 = classify(scrobbleCall(one, c), why);
				if (o1 == OUT_OK) { sent.push_back(it.id); setState(1, ""); }
				else if (o1 == OUT_REFUSED) rejected.push_back(it.id); // this one is refused for good
				else { retry = true; refuse(o1, why, c); break; }
			}
		}
		else { rejected.push_back(ok[0].id); setState(1, ""); } // refused for good (for example a time that is too old)
	}
	markPlays(sent, rejected);
	if (retry) backoff();
	else g_nextFetch = (items.size() >= (size_t)BATCH) ? SDL_GetTicks() : SDL_GetTicks() + FETCH_EVERY_MS; // more waiting: straight away
}

void sendNow(const Now& n, const Creds& c) {
	std::map<std::string, std::string> p;
	p["method"] = "track.updateNowPlaying";
	p["api_key"] = c.key;
	p["sk"] = c.session;
	p["artist"] = lfmutil::cleanUtf8(n.artist);
	p["track"] = lfmutil::cleanUtf8(n.title);
	if (!n.album.empty()) p["album"] = lfmutil::cleanUtf8(n.album);
	if (n.duration > 0) p["duration"] = std::to_string(n.duration);
	std::string why;
	const Outcome o = classify(callApi(p, c.secret), why); // (not retried: it is only about this moment)
	if (o == OUT_BAD_SESSION || o == OUT_BAD_KEY) refuse(o, why, c);
}

// auth.getMobileSession: user name + password -> a session key
void doLogin(const std::string& user, const std::string& pass, const Creds& c) {
	std::map<std::string, std::string> p;
	p["method"] = "auth.getMobileSession";
	p["api_key"] = c.key;
	p["username"] = lfmutil::cleanUtf8(user);
	p["password"] = lfmutil::cleanUtf8(pass);
	const Reply r = callApi(p, c.secret);
	bool ok = false;
	std::string key, name, msg;
	if (r.rc != 0) msg = r.err == "cacert.pem is missing" ? "cacert.pem is missing (see the README)" : "Cannot reach Last.fm (" + r.err + ")";
	else if (r.apiError == 0 && r.http == 200 && lfmutil::jsonStr(r.body, "key", key) && !key.empty()) {
		ok = true;
		if (!lfmutil::jsonStr(r.body, "name", name) || name.empty()) name = user;
		msg = "Signed in to Last.fm as " + name;
	}
	else if (r.apiError == 4) msg = "Last.fm did not accept that user name and password";
	else if (r.apiError == 10) msg = "Last.fm says the API key is wrong. Check it in Settings";
	else if (r.apiError == 13) msg = "Last.fm did not accept the signature: check the API secret in Settings";
	else if (r.apiError == 26) msg = "The API key was suspended by Last.fm";
	else if (r.apiError == 29) msg = "Last.fm says: too many requests. Try again in a few minutes";
	else if (r.apiError != 0) msg = r.message.empty() ? "Last.fm error " + std::to_string(r.apiError) : "Last.fm: " + r.message;
	else msg = "Last.fm answered " + std::to_string(r.http);
	SDL_LockMutex(g_mu);
	g_loginDone = true;
	g_loginOk = ok;
	g_loginKey = key;
	g_loginName = name;
	g_loginMsg = msg;
	SDL_UnlockMutex(g_mu);
	changed();
}

// track.love: the heart
void doLove(const std::string& artist, const std::string& title, const Creds& c) {
	std::map<std::string, std::string> p;
	p["method"] = "track.love";
	p["api_key"] = c.key;
	p["sk"] = c.session;
	p["artist"] = lfmutil::cleanUtf8(artist);
	p["track"] = lfmutil::cleanUtf8(title);
	std::string why;
	const Outcome o = classify(callApi(p, c.secret), why);
	std::string msg;
	if (o == OUT_OK) msg = "Loved on Last.fm: " + artist + " - " + title;
	else if (o == OUT_BAD_SESSION || o == OUT_BAD_KEY) { refuse(o, why, c); msg = "Last.fm: " + why; }
	else if (o == OUT_RETRY) msg = "Could not reach Last.fm (" + why + "). Try again";
	else msg = "Last.fm did not accept it: " + why;
	SDL_LockMutex(g_mu);
	g_message = msg;
	g_loveMsg = msg;
	SDL_UnlockMutex(g_mu);
	g_loveCount++;
	changed();
}

int threadMain(void*) {
#ifdef __SWITCH__
	socketInitializeDefault();
#endif
	curl_global_init(CURL_GLOBAL_DEFAULT);
	SDL_LockMutex(g_mu);
	while (!g_quit) {
		while (!g_quit && !g_batchReady && !g_nowPending && !g_loginPending && g_loves.empty()) SDL_CondWait(g_cv, g_mu);
		if (g_quit) break;
		const Creds c = g_creds;
		if (g_loginPending) {
			std::string user = g_loginUser, pass = g_loginPass;
			g_loginUser.clear();
			g_loginPass.assign(g_loginPass.size(), '\0');   // wipe the password as soon as it has been taken
			g_loginPass.clear();
			g_loginPending = false;
			SDL_UnlockMutex(g_mu);
			doLogin(user, pass, c);
			pass.assign(pass.size(), '\0');
			SDL_LockMutex(g_mu);
			continue;
		}
		if (!g_loves.empty()) {
			const std::pair<std::string, std::string> l = g_loves.front();
			g_loves.pop_front();
			SDL_UnlockMutex(g_mu);
			doLove(l.first, l.second, c);
			SDL_LockMutex(g_mu);
			continue;
		}
		if (g_nowPending) {
			const Now n = g_now;
			g_nowPending = false;
			SDL_UnlockMutex(g_mu);
			sendNow(n, c);
			SDL_LockMutex(g_mu);
			continue;
		}
		std::vector<Item> items;
		items.swap(g_batch);
		g_batchReady = false;
		SDL_UnlockMutex(g_mu);
		sendBatch(items, c);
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
	if (!g_thread) { g_exited = 0; g_thread = SDL_CreateThread(threadMain, "lastfm", nullptr); }
}

// runs on the database thread: the plays that wait to be sent go to the sender
void fetchJob(sqlite3* h) {
	std::vector<Item> items;
	int waiting = 0;
	sqlite3_stmt* st = nullptr;
	if (sqlite3_prepare_v2(h, "SELECT id,played_at,seconds,title,artist,album,duration FROM plays WHERE lfm_sent=0 ORDER BY id LIMIT 50;", -1, &st, nullptr) == SQLITE_OK) {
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
	if (sqlite3_prepare_v2(h, "SELECT COUNT(*) FROM plays WHERE lfm_sent=0;", -1, &st, nullptr) == SQLITE_OK) {
		if (sqlite3_step(st) == SQLITE_ROW) waiting = sqlite3_column_int(st, 0);
		sqlite3_finalize(st);
	}
	SDL_LockMutex(g_mu);
	g_waiting = waiting;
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

Creds currentCreds() {
	Creds c;
	c.key = apiKey();
	c.secret = apiSecret();
	c.session = trim(player::configString("lfm_session", ""));
	return c;
}

bool complete(const Creds& c) { return !c.key.empty() && !c.secret.empty() && !c.session.empty(); }

} // namespace

void init() {
	if (!g_mu) { g_mu = SDL_CreateMutex(); g_cv = SDL_CreateCond(); }
	g_nextFetch = SDL_GetTicks() + 7000;
}

bool serviceOn() { return player::configInt("lfm_enabled", 0) != 0; }

std::string apiKey() { return trim(player::configString("lfm_key", "")); }
std::string apiSecret() { return trim(player::configString("lfm_secret", "")); }

static void forgetProblem() {
	if (g_mu) { SDL_LockMutex(g_mu); g_badPrint.clear(); g_state = 0; g_error.clear(); SDL_UnlockMutex(g_mu); }
	g_nextFetch = 0; // try at once
	changed();
}

void setApiKey(const std::string& k) { player::setConfigString("lfm_key", trim(k)); forgetProblem(); }
void setApiSecret(const std::string& s) { player::setConfigString("lfm_secret", trim(s)); forgetProblem(); }

std::string userName() { return trim(player::configString("lfm_user", "")); }
bool signedIn() { return !trim(player::configString("lfm_session", "")).empty(); }

bool signingIn() {
	if (!g_mu) return false;
	SDL_LockMutex(g_mu);
	const bool s = g_signing;
	SDL_UnlockMutex(g_mu);
	return s;
}

bool signIn(const std::string& user, const std::string& password) {
	if (user.empty() || password.empty()) return false;
	const Creds c = currentCreds();
	if (c.key.empty() || c.secret.empty()) return false;
	if (!wifiConnected()) return false;
	ensureThread();
	SDL_LockMutex(g_mu);
	if (g_signing) { SDL_UnlockMutex(g_mu); return false; }
	g_creds = c;
	g_loginUser = user;
	g_loginPass = password;
	g_loginPending = true;
	g_signing = true;
	g_loginDone = false;
	SDL_CondSignal(g_cv);
	SDL_UnlockMutex(g_mu);
	changed();
	return true;
}

void signOut() {
	player::setConfigString("lfm_session", "", false);
	player::setConfigString("lfm_user", "");
	forgetProblem();
}

bool readyForNewPlays() { return serviceOn() && complete(currentCreds()); }

int waiting() { return g_waiting; }

void kick() { g_nextFetch = 0; }

bool love(const std::string& artist, const std::string& title) {
	if (artist.empty() || title.empty()) return false;
	const Creds c = currentCreds();
	if (!complete(c) || !wifiConnected()) return false;
	ensureThread();
	SDL_LockMutex(g_mu);
	if (g_loves.size() >= 20) { SDL_UnlockMutex(g_mu); return false; }
	g_creds = c;
	g_loves.push_back(std::make_pair(artist, title));
	SDL_CondSignal(g_cv);
	SDL_UnlockMutex(g_mu);
	return true;
}

uint32_t loveCount() { return g_loveCount; }

std::string loveMessage() {
	if (!g_mu) return "";
	SDL_LockMutex(g_mu);
	const std::string m = g_loveMsg;
	SDL_UnlockMutex(g_mu);
	return m;
}

uint32_t changes() { return g_changes; }

std::string takeMessage() {
	if (!g_mu) return "";
	SDL_LockMutex(g_mu);
	std::string m;
	m.swap(g_message);
	SDL_UnlockMutex(g_mu);
	return m;
}

std::string status() {
	if (!serviceOn()) return "off";
	const Creds c = currentCreds();
	if (c.key.empty() || c.secret.empty()) return "needs an API key and secret (last.fm/api/account/create)";
	if (c.session.empty()) return signingIn() ? "signing in..." : "sign in with your Last.fm account";
	if (caPath().empty()) return "needs cacert.pem (see the README)";
	if (!db::historyReady()) return "the history is not available";
	std::string s;
	int state = 0, waitingNow = 0;
	int64_t lastOk = 0;
	std::string error;
	if (g_mu) { SDL_LockMutex(g_mu); state = g_state; error = g_error; lastOk = g_lastOk; waitingNow = g_waiting; SDL_UnlockMutex(g_mu); }
	if (!wifiConnected()) s = "waiting for Wi-Fi";
	else if (state == 2 || state == 4 || state == 3) s = "problem: " + error;
	else s = lastOk > 0 ? "on  -  last sent " + clockText(lastOk) : std::string("on");
	if (waitingNow > 0) s += "  -  " + std::to_string(waitingNow) + " waiting";
	return s;
}

void poll() {
	const uint32_t now = SDL_GetTicks();
	if (!g_mu || now - g_lastPoll < 1000) return;
	g_lastPoll = now;

	// the answer to a sign-in: keep the session key (never the password) and tell the person
	bool done = false, ok = false;
	std::string key, name, msg;
	SDL_LockMutex(g_mu);
	if (g_loginDone) {
		done = true; ok = g_loginOk; key = g_loginKey; name = g_loginName; msg = g_loginMsg;
		g_loginDone = false; g_loginKey.clear(); g_signing = false;
	}
	SDL_UnlockMutex(g_mu);
	if (done) {
		if (ok) {
			player::setConfigString("lfm_session", key, false);
			player::setConfigString("lfm_user", name, false);
			if (!serviceOn()) player::setConfigInt("lfm_enabled", 1); // (saves the file too)
			else player::setConfigString("lfm_user", name);
			forgetProblem();
			msg += serviceOn() ? ". Plays are sent from now on" : "";
		}
		SDL_LockMutex(g_mu); g_message = msg; SDL_UnlockMutex(g_mu);
		changed();
	}

	const Creds c = currentCreds();
	SDL_LockMutex(g_mu);
	if (!g_loginPending && !g_signing) g_creds = c;
	const bool bad = !g_badPrint.empty() && g_badPrint == fingerprint(c);
	SDL_UnlockMutex(g_mu);
	if (!serviceOn() || !complete(c) || bad) return;
	if (caPath().empty()) return;
	if (!wifiConnected() || !db::historyReady()) return;
	if (!g_fetching && now >= g_nextFetch) {
		ensureThread();
		g_fetching = true;
		g_nextFetch = now + FETCH_EVERY_MS;
		if (!db::postHistory(fetchJob)) g_fetching = false;
	}
}

void nowPlaying(const std::string& artist, const std::string& title, const std::string& album, int durationSeconds) {
	if (!readyForNewPlays() || player::configInt("lfm_now", 1) == 0 || artist.empty() || title.empty()) return;
	if (!wifiConnected() || caPath().empty()) return;
	const Creds c = currentCreds();
	ensureThread();
	SDL_LockMutex(g_mu);
	if (!g_badPrint.empty() && g_badPrint == fingerprint(c)) { SDL_UnlockMutex(g_mu); return; }
	g_creds = c;
	g_now.artist = artist; g_now.title = title; g_now.album = album; g_now.duration = durationSeconds;
	g_nowPending = true;
	SDL_CondSignal(g_cv);
	SDL_UnlockMutex(g_mu);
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

} // namespace lastfm
