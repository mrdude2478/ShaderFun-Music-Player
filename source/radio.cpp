#include "radio.h"

#include "exitguard.h"
#include "icydemux.h"
#include "pcmresample.h"
#include "radioplaylist.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>
#include <curl/curl.h>
#include <mpg123.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <vector>

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

namespace radio {

bool isRadioPath(const std::string& path) { return path.compare(0, strlen(PATH_PREFIX), PATH_PREFIX) == 0; }
std::string pathFor(const std::string& url) { return std::string(PATH_PREFIX) + url; }
std::string urlOf(const std::string& path) { return isRadioPath(path) ? path.substr(strlen(PATH_PREFIX)) : std::string(); }

namespace {

void (*g_log)(const char*) = nullptr;
Tuning g_tuning;

void logf(const char* fmt, ...) {
	if (!g_log) return;
	char buf[400];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	g_log(buf);
}

enum Net { N_CONNECTING, N_RECONNECTING, N_STREAMING, N_FAILED };

// Everything that belongs to one station that was started. Its worker thread only ever touches its own Session, so a station that was
// stopped (and is still winding down) cannot disturb the one that was started after it.
struct Session {
	std::string url;
	std::atomic<bool> abort{ false };
	std::atomic<bool> done{ false };      // the worker has finished
	std::atomic<int> net{ N_CONNECTING };
	std::atomic<bool> started{ false };   // the audio hook is playing from the buffer (false while it fills)
	std::atomic<bool> hasPlayed{ false };
	std::vector<int16_t> ring;            // stereo frames; one writer (the worker), one reader (the audio hook)
	size_t cap = 0, mask = 0;
	std::atomic<size_t> rd{ 0 }, wr{ 0 };
	std::atomic<uint64_t> played{ 0 };
	std::atomic<int> bitrate{ 0 }, rate{ 0 };
	std::atomic<uint32_t> titleCount{ 0 };
	SDL_mutex* mu = nullptr;
	std::string name, title, error;
	int devRate = 44100;
	SDL_Thread* thread = nullptr;
};

Session* g_cur = nullptr;               // the station the audio hook plays (changed only with the hook removed)
std::vector<Session*> g_old;            // stopped stations whose threads are still ending
std::string g_lastError;
bool g_mpg123Ready = false;

std::string getStr(Session* s, const std::string Session::*field) {
	SDL_LockMutex(s->mu);
	const std::string v = s->*field;
	SDL_UnlockMutex(s->mu);
	return v;
}
void setStr(Session* s, std::string Session::*field, const std::string& v) {
	SDL_LockMutex(s->mu);
	s->*field = v;
	SDL_UnlockMutex(s->mu);
}

// ------------------------------------------------------------------ the audio hook (SDL_mixer calls this for the music)
void SDLCALL audioHook(void*, Uint8* stream, int len) {
	Session* s = g_cur;
	if (!s || len <= 0) { SDL_memset(stream, 0, (size_t)len); return; }
	int16_t* out = (int16_t*)stream;
	const size_t want = (size_t)len / 4; // stereo S16
	const size_t wr = s->wr.load(std::memory_order_acquire);
	size_t rd = s->rd.load(std::memory_order_relaxed);
	const size_t avail = wr - rd;
	if (!s->started) {
		// it starts when enough has been collected (or the buffer is nearly full: it could not hold more anyway)
		const size_t need = (size_t)s->devRate * (size_t)(s->hasPlayed ? g_tuning.resumeMs : g_tuning.prebufferMs) / 1000;
		if (avail >= need || avail + s->cap / 16 >= s->cap) s->started = true;
	}
	if (!s->started) { SDL_memset(stream, 0, (size_t)len); return; }
	const size_t n = std::min(avail, want);
	const int vol = Mix_VolumeMusic(-1); // 0..128 (the same volume the songs use, with the sleep timer's fade in it); -1 only asks
	for (size_t i = 0; i < n; i++) {
		const size_t idx = ((rd + i) & s->mask) * 2;
		out[i * 2] = (int16_t)(((int32_t)s->ring[idx] * vol) >> 7);
		out[i * 2 + 1] = (int16_t)(((int32_t)s->ring[idx + 1] * vol) >> 7);
	}
	if (n < want) {
		SDL_memset(out + n * 2, 0, (want - n) * 4);
		s->started = false; // ran dry: wait until a bit has been collected again
	}
	s->hasPlayed = true;
	s->rd.store(rd + n, std::memory_order_release);
	s->played += n;
}

// ------------------------------------------------------------------ the buffer
// waits while the buffer is full (that is what makes the network wait too); false when the station was stopped meanwhile
bool ringWrite(Session* s, const int16_t* data, size_t frames) {
	while (frames > 0) {
		if (s->abort) return false;
		const size_t rd = s->rd.load(std::memory_order_acquire);
		const size_t wr = s->wr.load(std::memory_order_relaxed);
		const size_t room = s->cap - (wr - rd);
		if (room == 0) { SDL_Delay(5); continue; }
		const size_t take = std::min(room, frames);
		for (size_t i = 0; i < take; i++) {
			const size_t idx = ((wr + i) & s->mask) * 2;
			s->ring[idx] = data[i * 2];
			s->ring[idx + 1] = data[i * 2 + 1];
		}
		s->wr.store(wr + take, std::memory_order_release);
		data += take * 2;
		frames -= take;
	}
	return true;
}

// ------------------------------------------------------------------ one connection
const size_t PLAYLIST_MAX = 65536;
const size_t NOT_MP3_AFTER = 262144; // bytes of "audio" without a single MP3 frame in it: it is something else

struct Conn {
	Session* s = nullptr;
	CURL* curl = nullptr;
	bool forcePlaylist = false;
	// from the headers
	std::string contentType, icyName;
	int metaint = 0, icyBr = 0;
	// state
	bool checked = false, isPlaylist = false, gotAudio = false, fatal = false, haveFormat = false;
	std::string message, playlistBody;
	size_t audioBytes = 0;
	int errors = 0;
	mpg123_handle* mh = nullptr;
	icy::Demux demux;
	pcm::Resampler resampler;
	std::vector<uint8_t> audio;
	std::vector<int16_t> pcmIn, pcmOut;
	std::vector<unsigned char> dec = std::vector<unsigned char>(16384);
};

std::string lowerCopy(const std::string& s) { return radioplaylist::lowerCase(s); }

bool startsWithNoCase(const std::string& s, const char* p) {
	const size_t n = strlen(p);
	return s.size() >= n && lowerCopy(s.substr(0, n)) == p;
}

size_t onHeader(char* buf, size_t sz, size_t n, void* ud) {
	Conn* c = (Conn*)ud;
	const size_t len = sz * n;
	std::string line(buf, len);
	while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
	if (startsWithNoCase(line, "http/") || startsWithNoCase(line, "icy ")) { // a new response (a redirect gives several)
		c->contentType.clear();
		c->icyName.clear();
		c->metaint = 0;
		c->icyBr = 0;
		return len;
	}
	const size_t colon = line.find(':');
	if (colon == std::string::npos) return len;
	const std::string key = lowerCopy(radioplaylist::trimmed(line.substr(0, colon)));
	const std::string val = radioplaylist::trimmed(line.substr(colon + 1));
	if (key == "content-type") c->contentType = val;
	else if (key == "icy-metaint") c->metaint = atoi(val.c_str());
	else if (key == "icy-name") c->icyName = icy::cleanTitle(val);
	else if (key == "icy-br") c->icyBr = atoi(val.c_str());
	return len;
}

int onProgress(void* ud, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
	Conn* c = (Conn*)ud;
	return c->s->abort ? 1 : 0;
}

mpg123_handle* newDecoder() {
	int err = 0;
	mpg123_handle* mh = mpg123_new(nullptr, &err);
	if (!mh) return nullptr;
	mpg123_param(mh, MPG123_FLAGS, MPG123_QUIET | MPG123_FORCE_STEREO, 0.0);
	mpg123_param(mh, MPG123_RESYNC_LIMIT, -1, 0.0); // a bad piece in a stream is skipped, whatever its size
	mpg123_format_none(mh);
	const long* rates = nullptr;
	size_t count = 0;
	mpg123_rates(&rates, &count);
	for (size_t i = 0; i < count; i++) mpg123_format(mh, rates[i], MPG123_STEREO, MPG123_ENC_SIGNED_16); // each at its own rate: converted by us
	if (mpg123_open_feed(mh) != MPG123_OK) { mpg123_delete(mh); return nullptr; }
	return mh;
}

std::string statusText(int status) {
	if (status == 404) return "The station was not found (404): check the address";
	if (status == 401 || status == 403) return "The station refused the connection (" + std::to_string(status) + ")";
	return "The server answered with error " + std::to_string(status);
}

// The first data of a response has arrived: is this something we can play? false = stop (c->fatal / c->message say why)
bool firstData(Conn* c) {
	long status = 0;
	curl_easy_getinfo(c->curl, CURLINFO_RESPONSE_CODE, &status);
	if (status >= 400) {
		c->message = statusText((int)status);
		c->fatal = (status == 400 || status == 401 || status == 403 || status == 404 || status == 410 || status == 451);
		return false;
	}
	const std::string ct = lowerCopy(radioplaylist::trimmed(c->contentType.substr(0, c->contentType.find(';'))));
	if (c->forcePlaylist || radioplaylist::isPlaylistContentType(ct)) { c->isPlaylist = true; return true; }
	if (ct.compare(0, 5, "text/") == 0 || ct == "application/json" || ct == "application/xml") {
		c->fatal = true;
		c->message = "That address is a web page, not a stream: look for the station's stream address";
		return false;
	}
	if (ct.find("aac") != std::string::npos || ct.find("mp4") != std::string::npos || ct.find("m4a") != std::string::npos) {
		c->fatal = true;
		c->message = "AAC streams are not supported: use the station's MP3 address if it has one";
		return false;
	}
	if (ct.find("ogg") != std::string::npos || ct.find("opus") != std::string::npos || ct.find("vorbis") != std::string::npos || ct.find("flac") != std::string::npos) {
		c->fatal = true;
		c->message = "Ogg and FLAC streams are not supported yet: use the station's MP3 address if it has one";
		return false;
	}
	c->mh = newDecoder();
	if (!c->mh) { c->fatal = true; c->message = "The MP3 decoder could not start"; return false; }
	c->demux.reset(c->metaint);
	if (!c->icyName.empty()) setStr(c->s, &Session::name, c->icyName);
	if (c->icyBr > 0) c->s->bitrate = c->icyBr;
	return true;
}

// Decodes what the demuxer found and puts the sound in the buffer. false = stop.
bool decodeChunk(Conn* c, const uint8_t* data, size_t len) {
	Session* s = c->s;
	c->audio.clear();
	c->demux.feed(data, len, c->audio);
	if (c->demux.takeChanged()) {
		setStr(s, &Session::title, c->demux.title());
		s->titleCount++;
		logf("title: %s", c->demux.title().c_str());
	}
	if (c->audio.empty()) return true;
	c->audioBytes += c->audio.size();
	if (mpg123_feed(c->mh, c->audio.data(), c->audio.size()) != MPG123_OK) c->errors++;
	int idle = 0;
	for (;;) {
		if (s->abort) return false;
		size_t done = 0;
		const int rc = mpg123_read(c->mh, c->dec.data(), c->dec.size(), &done);
		if (rc == MPG123_NEW_FORMAT) {
			long rate = 0;
			int channels = 0, enc = 0;
			if (mpg123_getformat(c->mh, &rate, &channels, &enc) == MPG123_OK && rate > 0) {
				c->haveFormat = true;
				c->resampler.configure((int)rate, s->devRate);
				s->rate = (int)rate;
				logf("format: %ld Hz", rate);
			}
		}
		if (done >= 4 && c->haveFormat) {
			const size_t frames = done / 4;
			c->pcmIn.resize(frames * 2);
			memcpy(c->pcmIn.data(), c->dec.data(), frames * 4);
			c->pcmOut.clear();
			c->resampler.process(c->pcmIn.data(), frames, c->pcmOut);
			if (!c->pcmOut.empty() && !ringWrite(s, c->pcmOut.data(), c->pcmOut.size() / 2)) return false;
			if (!c->gotAudio) {
				c->gotAudio = true;
				s->net = N_STREAMING;
				mpg123_frameinfo fi;
				if (mpg123_info(c->mh, &fi) == MPG123_OK && fi.bitrate > 0) s->bitrate = fi.bitrate;
			}
			idle = 0;
		}
		else idle++;
		if (rc == MPG123_NEED_MORE) break;
		if (rc == MPG123_ERR) { c->errors++; break; }
		if (rc == MPG123_DONE) break;
		if (idle > 4) break; // (nothing came out of repeated reads: wait for more input)
	}
	if (!c->haveFormat && c->audioBytes > NOT_MP3_AFTER) {
		c->fatal = true;
		c->message = "This is not an MP3 stream (it may be AAC): use the station's MP3 address if it has one";
		return false;
	}
	return true;
}

size_t onData(char* ptr, size_t sz, size_t n, void* ud) {
	Conn* c = (Conn*)ud;
	const size_t len = sz * n;
	if (c->s->abort) return 0;
	if (!c->checked) {
		c->checked = true;
		if (!firstData(c)) return 0;
	}
	if (c->isPlaylist) {
		if (c->playlistBody.size() + len > PLAYLIST_MAX) { c->fatal = true; c->message = "The playlist is far too big"; return 0; }
		c->playlistBody.append(ptr, len);
		return len;
	}
	if (!decodeChunk(c, (const uint8_t*)ptr, len)) return 0;
	return len;
}

std::string caPath() {
	static std::string path;
	static bool done = false;
	if (!done) {
		done = true;
		struct stat st;
		if (stat("romfs:/cacert.pem", &st) == 0) path = "romfs:/cacert.pem";
		else if (stat("sdmc:/switch/shaderfun/cacert.pem", &st) == 0) path = "sdmc:/switch/shaderfun/cacert.pem";
	}
	return path;
}

struct Outcome {
	bool gotAudio = false, fatal = false, aborted = false;
	std::string message;
};

// One try at one address (an address that turns out to be a playlist is followed to the stream it names).
Outcome runConnection(Session* s, const std::string& startUrl) {
	std::string url = startUrl;
	for (int hop = 0; hop < 4; hop++) {
		Conn c;
		c.s = s;
		c.forcePlaylist = radioplaylist::looksLikePlaylistUrl(url);
		c.curl = curl_easy_init();
		Outcome o;
		if (!c.curl) { o.fatal = true; o.message = "curl could not start"; return o; }
		struct curl_slist* headers = curl_slist_append(nullptr, "Icy-MetaData: 1");
		headers = curl_slist_append(headers, "Accept: */*");
		const std::string ua = std::string("ShaderFun/") + APP_VERSION + " (Nintendo Switch)";
		curl_easy_setopt(c.curl, CURLOPT_URL, url.c_str());
		curl_easy_setopt(c.curl, CURLOPT_HTTPHEADER, headers);
		curl_easy_setopt(c.curl, CURLOPT_USERAGENT, ua.c_str());
		curl_easy_setopt(c.curl, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(c.curl, CURLOPT_MAXREDIRS, 5L);
		curl_easy_setopt(c.curl, CURLOPT_CONNECTTIMEOUT, (long)g_tuning.connectTimeoutS);
		curl_easy_setopt(c.curl, CURLOPT_NOSIGNAL, 1L);
		// Old SHOUTcast servers answer "ICY 200 OK" instead of "HTTP/1.0 200 OK". Without this, curl takes such an answer for a response
		// without headers (HTTP/0.9): the headers (icy-metaint, icy-name) would be lost and the titles would stay inside the audio.
		struct curl_slist* aliases = curl_slist_append(nullptr, "ICY");
		curl_easy_setopt(c.curl, CURLOPT_HTTP200ALIASES, aliases);
		curl_easy_setopt(c.curl, CURLOPT_HTTP09_ALLOWED, 1L);
		curl_easy_setopt(c.curl, CURLOPT_TCP_KEEPALIVE, 1L);
		curl_easy_setopt(c.curl, CURLOPT_LOW_SPEED_LIMIT, 1L); // nothing at all for stallSeconds: the connection is dead
		curl_easy_setopt(c.curl, CURLOPT_LOW_SPEED_TIME, (long)g_tuning.stallSeconds);
		curl_easy_setopt(c.curl, CURLOPT_HEADERFUNCTION, onHeader);
		curl_easy_setopt(c.curl, CURLOPT_HEADERDATA, &c);
		curl_easy_setopt(c.curl, CURLOPT_WRITEFUNCTION, onData);
		curl_easy_setopt(c.curl, CURLOPT_WRITEDATA, &c);
		curl_easy_setopt(c.curl, CURLOPT_NOPROGRESS, 0L);
		curl_easy_setopt(c.curl, CURLOPT_XFERINFOFUNCTION, onProgress);
		curl_easy_setopt(c.curl, CURLOPT_XFERINFODATA, &c);
		const std::string ca = caPath();
		if (!ca.empty()) { // with a certificate bundle an https station is checked; without one it is still played (it is only music)
			curl_easy_setopt(c.curl, CURLOPT_CAINFO, ca.c_str());
		}
		else {
			curl_easy_setopt(c.curl, CURLOPT_SSL_VERIFYPEER, 0L);
			curl_easy_setopt(c.curl, CURLOPT_SSL_VERIFYHOST, 0L);
		}
		const CURLcode rc = curl_easy_perform(c.curl);
		long status = 0;
		curl_easy_getinfo(c.curl, CURLINFO_RESPONSE_CODE, &status);
		char* effective = nullptr;
		curl_easy_getinfo(c.curl, CURLINFO_EFFECTIVE_URL, &effective);
		const std::string finalUrl = effective ? effective : url;
		curl_slist_free_all(headers);
		curl_slist_free_all(aliases);
		curl_easy_cleanup(c.curl);
		if (c.mh) mpg123_delete(c.mh);
		o.gotAudio = c.gotAudio;
		if (s->abort) { o.aborted = true; return o; }
		if (c.fatal) { o.fatal = true; o.message = c.message; return o; }
		if (c.isPlaylist) { // the address was a playlist: take the stream out of it and go there
			std::string next;
			const radioplaylist::ParseResult pr = radioplaylist::parse(c.playlistBody, finalUrl, next);
			if (pr != radioplaylist::PL_OK) { o.fatal = true; o.message = radioplaylist::explain(pr); return o; }
			logf("playlist %s -> %s", url.c_str(), next.c_str());
			url = next;
			continue;
		}
		if (!c.checked && status >= 400) { // an error answer without any body
			o.message = statusText((int)status);
			o.fatal = (status == 400 || status == 401 || status == 403 || status == 404 || status == 410 || status == 451);
			return o;
		}
		if (c.message.size() && !c.gotAudio) { o.message = c.message; return o; } // (a transient problem found by firstData)
		o.message = (rc == CURLE_OK) ? std::string("The station ended the stream") : std::string(curl_easy_strerror(rc));
		return o;
	}
	Outcome o;
	o.fatal = true;
	o.message = "Too many playlists pointing to playlists";
	return o;
}

// ------------------------------------------------------------------ the thread of a station
int workerMain(void* p) {
	Session* s = (Session*)p;
	int failures = 0;
	bool everWorked = false;
	while (!s->abort) {
		logf("connecting: %s", s->url.c_str());
		const Outcome o = runConnection(s, s->url);
		if (s->abort || o.aborted) break;
		logf("connection ended: %s%s", o.message.c_str(), o.fatal ? " (fatal)" : "");
		if (o.fatal) {
			setStr(s, &Session::error, o.message);
			s->net = N_FAILED;
			break;
		}
		if (o.gotAudio) { everWorked = true; failures = 0; }
		failures++;
		setStr(s, &Session::error, o.message);
		if (failures >= (everWorked ? g_tuning.giveUpWasWorking : g_tuning.giveUpNeverConnected)) {
			setStr(s, &Session::error, std::string("Could not connect: ") + o.message);
			s->net = N_FAILED;
			break;
		}
		s->net = everWorked ? N_RECONNECTING : N_CONNECTING;
		int delay = g_tuning.retryBaseMs << std::min(failures - 1, 4);
		if (delay > 15 * g_tuning.retryBaseMs) delay = 15 * g_tuning.retryBaseMs;
		for (int waited = 0; waited < delay && !s->abort; waited += 20) SDL_Delay(20);
	}
	s->done = true;
	return 0;
}

void destroySession(Session* s) {
	if (s->thread) SDL_WaitThread(s->thread, nullptr); // (only called for a finished one: returns at once)
	if (s->mu) SDL_DestroyMutex(s->mu);
	delete s;
}

void reapOld() {
	for (size_t i = 0; i < g_old.size();) {
		if (g_old[i]->done) { destroySession(g_old[i]); g_old.erase(g_old.begin() + (long)i); }
		else i++;
	}
}

} // namespace

// ================================================================== public
Tuning& tuning() { return g_tuning; }
void setLogger(void (*fn)(const char* line)) { g_log = fn; }

bool start(const std::string& url) {
	stop();
	reapOld();
	int freq = 0, channels = 0;
	Uint16 format = 0;
	if (!Mix_QuerySpec(&freq, &format, &channels) || format != AUDIO_S16SYS || channels != 2 || freq < 8000) {
		g_lastError = "The audio output is in a format the radio cannot use";
		return false;
	}
	if (!g_mpg123Ready) {
		if (mpg123_init() != MPG123_OK) { g_lastError = "The MP3 decoder could not start"; return false; }
		curl_global_init(CURL_GLOBAL_DEFAULT); // (counted: the other network threads do the same; once here, on the main thread)
		g_mpg123Ready = true;
	}
	Session* s = new Session();
	s->url = url;
	s->devRate = freq;
	s->cap = 1;
	while (s->cap < (size_t)freq * 6) s->cap <<= 1; // about 6 seconds, rounded up to a power of two
	s->mask = s->cap - 1;
	s->ring.assign(s->cap * 2, 0);
	s->mu = SDL_CreateMutex();
	g_lastError.clear();
	s->thread = SDL_CreateThread(workerMain, "radio", s);
	if (!s->thread) {
		SDL_DestroyMutex(s->mu);
		delete s;
		g_lastError = "The radio could not start a thread";
		return false;
	}
	g_cur = s;
	Mix_HookMusic(audioHook, nullptr);
	logf("started: %s (%d Hz)", url.c_str(), freq);
	return true;
}

void stop() {
	if (!g_cur) return;
	Mix_HookMusic(nullptr, nullptr); // (takes the audio lock: when it returns the hook is not running and will not run again)
	Session* s = g_cur;
	g_cur = nullptr;
	if (s->net == N_FAILED) g_lastError = getStr(s, &Session::error);
	s->abort = true;
	g_old.push_back(s);
	logf("stopped");
}

void poll() { reapOld(); }

bool active() { return g_cur && g_cur->net != N_FAILED; }

State state() {
	Session* s = g_cur;
	if (!s) return IDLE;
	switch (s->net) {
	case N_CONNECTING: return CONNECTING;
	case N_RECONNECTING: return RECONNECTING;
	case N_FAILED: return FAILED;
	default: return s->started ? PLAYING : BUFFERING;
	}
}

std::string stationName() { return g_cur ? getStr(g_cur, &Session::name) : std::string(); }
std::string title() { return g_cur ? getStr(g_cur, &Session::title) : std::string(); }
uint32_t titleCounter() { return g_cur ? g_cur->titleCount.load() : 0; }

std::string error() {
	if (g_cur) {
		const std::string e = getStr(g_cur, &Session::error);
		if (!e.empty() || g_cur->net == N_FAILED) return e;
	}
	return g_lastError;
}

double elapsed() { return g_cur && g_cur->devRate > 0 ? (double)g_cur->played.load() / g_cur->devRate : 0.0; }
int bitrateKbps() { return g_cur ? g_cur->bitrate.load() : 0; }

std::string formatText() {
	if (!g_cur || g_cur->rate == 0) return std::string();
	char buf[80];
	if (g_cur->bitrate > 0) snprintf(buf, sizeof(buf), "MP3 %d kbps %.1f kHz", g_cur->bitrate.load(), g_cur->rate / 1000.0);
	else snprintf(buf, sizeof(buf), "MP3 %.1f kHz", g_cur->rate / 1000.0);
	return buf;
}

void shutdown() {
	stop();
	for (int i = 0; i < 150; i++) { // never longer than about 1.5 seconds: a thread stuck in the network is left behind
		reapOld();
		if (g_old.empty()) break;
		SDL_Delay(10);
	}
	for (Session* s : g_old) { // (these could not be stopped in time: they must not be freed under a running thread)
		exitguard::leftBehind();
		SDL_DetachThread(s->thread);
		s->thread = nullptr;
	}
	g_old.clear();
}

} // namespace radio
