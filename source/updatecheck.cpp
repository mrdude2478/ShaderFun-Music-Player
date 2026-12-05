#include "exitguard.h"
#include "updatecheck.h"
#include "lfmutil.h" // jsonStr(): reads "tag_name" from GitHub's answer
#include "player.h"  // the on / off setting lives in config.ini
#include "smbnet.h"  // trace(): the log

#include <SDL2/SDL.h>
#include <switch.h>
#include <curl/curl.h>
#include <minizip/unzip.h> // reading the downloaded zip (needs -lminizip, as in TinWoo)

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

// (only the PC test of this file changes the SD card root)
#ifndef UPDATE_SDMC_ROOT
#define UPDATE_SDMC_ROOT "sdmc:"
#endif

// The version comes from the Makefile (APP_VERSION := 1.0.0, passed on as -DAPP_VERSION="..."), the same way TinWoo does it.
#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

namespace updatecheck {
namespace {

const char* const API_URL = "https://api.github.com/repos/mrdude2478/ShaderFun-Music-Player/releases/latest";
const char* const RELEASES_URL = "https://github.com/mrdude2478/ShaderFun-Music-Player/releases";
const char* const USER_AGENT = "ShaderFun-Switch/" APP_VERSION; // GitHub's API refuses requests without a User-Agent
// A download is only accepted from this repository's release files (the address comes out of GitHub's answer)
const char* const ASSET_PREFIX = "https://github.com/mrdude2478/ShaderFun-Music-Player/releases/download/";
const char* const APP_DIR = UPDATE_SDMC_ROOT "/switch/shaderfun";
const char* const UPDATE_DIR = UPDATE_SDMC_ROOT "/switch/shaderfun/update";
const char* const STAGE_DIR = UPDATE_SDMC_ROOT "/switch/shaderfun/update/stage";
const char* const ZIP_PATH = UPDATE_SDMC_ROOT "/switch/shaderfun/update/update.zip";
const char* const LOG_PATH = UPDATE_SDMC_ROOT "/switch/shaderfun/update.log";
const char* const PENDING_PATH = UPDATE_SDMC_ROOT "/switch/shaderfun/update/pending.txt";       // the list of staged files: its existence = "install me"
const char* const PENDING_TMP = UPDATE_SDMC_ROOT "/switch/shaderfun/update/pending.txt.tmp";
const char* const FAILED_PATH = UPDATE_SDMC_ROOT "/switch/shaderfun/update/pending.failed";     // a pending update that could not be installed (not retried)
const size_t MAX_ZIP = 160u * 1024u * 1024u;                     // the download
const unsigned long MAX_UNPACKED = 320ul * 1024ul * 1024ul;      // everything inside it
const size_t MAX_BODY = 512 * 1024;                              // a release answer is a few KB; far more means something is wrong
const Uint32 START_DELAY_MS = 5000;                              // let the app start up (library, audio) before using the network
const Uint32 RETRY_MS = 5 * 60 * 1000;                           // after a failed attempt (offline, GitHub busy)

enum State { ST_IDLE, ST_CHECKING, ST_UPTODATE, ST_UPDATE, ST_FAILED };
enum InState { IN_NONE, IN_DOWNLOADING, IN_UNPACKING, IN_READY, IN_FAILED };

struct Staged {
	std::string stage;  // where the unpacked file waits
	std::string rel;    // its path inside sdmc:/switch/shaderfun/
	bool isNro;         // the app itself
};

SDL_mutex* g_mu = nullptr;
SDL_Thread* g_thread = nullptr;     // main thread only
volatile int g_quit = 0;
volatile int g_exited = 0;
State g_state = ST_IDLE;            // (g_mu)
std::string g_latest;               // (g_mu)
Uint32 g_retryAt = 0;               // (g_mu)
std::string g_zipUrl;               // (g_mu) the release's .zip file ("" when it has none)

// ---- the install (worker thread: installMain)
SDL_Thread* g_inThread = nullptr;   // main thread only
volatile int g_inExited = 0;
volatile int g_inState = IN_NONE;   // written under g_mu, read without
volatile int g_inPercent = 0;
volatile int g_trackDownload = 0;   // onProgress() reports the download percentage
std::string g_inError;              // (g_mu)
std::vector<Staged> g_staged;       // filled by the worker before IN_READY, used by applyStaged()
std::string g_runPath;              // the .nro this process was started from ("" when unknown)

void ensureMutex() {
	if (!g_mu) g_mu = SDL_CreateMutex();
}

// ------------------------------------------------------------------ version numbers
// "v1.2.0", "1.2" or "1.2.0-beta" -> 1, 2, 0, 0. false when there is no number in it.
bool parseVersion(const std::string& s, int v[4]) {
	for (int i = 0; i < 4; i++) v[i] = 0;
	size_t i = 0;
	while (i < s.size() && !isdigit((unsigned char)s[i])) i++; // skip a leading "v"
	if (i >= s.size()) return false;
	int part = 0;
	while (i < s.size() && part < 4 && isdigit((unsigned char)s[i])) {
		long n = 0;
		while (i < s.size() && isdigit((unsigned char)s[i])) { if (n < 1000000) n = n * 10 + (s[i] - '0'); i++; }
		v[part++] = (int)n;
		if (i < s.size() && s[i] == '.') i++;
		else break;
	}
	return true;
}

// TinWoo only checks "is the tag different from my version?". A real comparison is better: someone running a newer test
// build than the last release is not told to "update" to an older one.
bool isNewer(const std::string& latest, const std::string& current) {
	int a[4], b[4];
	if (!parseVersion(latest, a) || !parseVersion(current, b)) return false;
	for (int i = 0; i < 4; i++) {
		if (a[i] != b[i]) return a[i] > b[i];
	}
	return false;
}

// ------------------------------------------------------------------ small helpers
bool fileExists(const std::string& p) {
	struct stat st;
	return stat(p.c_str(), &st) == 0;
}

std::string lower(std::string s) {
	for (char& c : s) c = (char)tolower((unsigned char)c);
	return s;
}
bool startsWithI(const std::string& s, const char* prefix) {
	const std::string p = lower(prefix);
	return lower(s.substr(0, p.size())) == p;
}
bool endsWithI(const std::string& s, const char* suffix) {
	const std::string x = lower(suffix);
	return s.size() >= x.size() && lower(s.substr(s.size() - x.size())) == x;
}

std::string parentDir(const std::string& path) {
	const size_t p = path.find_last_of('/');
	return p == std::string::npos ? std::string() : path.substr(0, p);
}

// mkdir -p ("sdmc:/a/b/c"); the part up to the first ":/" is the device and is left alone
void makeDirs(const std::string& dir) {
	size_t i = dir.find(":/");
	i = (i == std::string::npos) ? 0 : i + 2;
	while (i <= dir.size()) {
		const size_t j = dir.find('/', i);
		const size_t e = j == std::string::npos ? dir.size() : j;
		if (e > i) mkdir(dir.substr(0, e).c_str(), 0777); // (fails harmlessly when it exists)
		if (j == std::string::npos) break;
		i = j + 1;
	}
}

void removeTree(const std::string& path) {
	DIR* d = opendir(path.c_str());
	if (!d) { remove(path.c_str()); return; }
	while (struct dirent* e = readdir(d)) {
		const std::string n = e->d_name;
		if (n == "." || n == "..") continue;
		const std::string full = path + "/" + n;
		struct stat st;
		if (stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) removeTree(full);
		else remove(full.c_str());
	}
	closedir(d);
	rmdir(path.c_str());
}

// the install log (sdmc:/switch/shaderfun/update.log): what was done, and why when something failed
void ilog(const char* fmt, ...) {
	char buf[600];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	FILE* f = fopen(LOG_PATH, "ab");
	if (!f) return;
	fprintf(f, "%s\n", buf);
	fclose(f);
}

// ------------------------------------------------------------------ HTTP (libcurl), same approach as lrclib.cpp
// The certificate bundle: in the app's romfs or on the SD card (the same places the scrobbling code looks).
const std::string& caPath() {
	static std::string path;
	static bool done = false;
	if (!done) {
		done = true;
		if (fileExists("romfs:/cacert.pem")) path = "romfs:/cacert.pem";
		else if (fileExists(std::string(APP_DIR) + "/cacert.pem")) path = std::string(APP_DIR) + "/cacert.pem";
	}
	return path;
}

size_t onData(char* ptr, size_t size, size_t nmemb, void* user) {
	std::string* body = (std::string*)user;
	const size_t n = size * nmemb;
	if (body->size() + n > MAX_BODY) return 0;
	body->append(ptr, n);
	return n;
}

struct FileSink {
	FILE* f;
	size_t total;
};
size_t onFileData(char* ptr, size_t size, size_t nmemb, void* user) {
	FileSink* s = (FileSink*)user;
	const size_t n = size * nmemb;
	if (s->total + n > MAX_ZIP) return 0; // far bigger than a ShaderFun release: give up
	const size_t w = fwrite(ptr, 1, n, s->f);
	s->total += w;
	return w;
}

// called by curl while it works: returning non-zero stops the transfer, so closing the app never waits for the network
int onProgress(void*, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
	if (g_trackDownload && dltotal > 0) g_inPercent = (int)((dlnow * 100) / dltotal);
	return g_quit ? 1 : 0;
}

// strict = the server's certificate must be checked (needs a certificate bundle): used for the download, which is run as a program
bool setupCurl(CURL* c, const std::string& url, bool strict, std::string& err) {
	const std::string& ca = caPath();
	if (strict && ca.empty()) { err = "cacert.pem is missing (see the README)"; return false; }
	curl_easy_setopt(c, CURLOPT_URL, url.c_str());
	curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
	curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 8L);
	curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
	curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, onProgress);
	// With a certificate bundle the server is checked; without one the (harmless) update check still works, unverified.
	if (!ca.empty()) {
		curl_easy_setopt(c, CURLOPT_CAINFO, ca.c_str());
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
	}
	else {
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
		curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
	}
	return true;
}

// returns the curl result code (0 = a response arrived; 'status' is the HTTP status)
int httpGet(const std::string& url, std::string& body, long& status, std::string& err) {
	body.clear();
	status = 0;
	CURL* c = curl_easy_init();
	if (!c) { err = "curl could not start"; return -1; }
	if (!setupCurl(c, url, false, err)) { curl_easy_cleanup(c); return -1; }
	struct curl_slist* headers = curl_slist_append(nullptr, "Accept: application/vnd.github+json");
	curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onData);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 12L);
	const CURLcode rc = curl_easy_perform(c);
	if (rc != CURLE_OK) {
		err = curl_easy_strerror(rc);
		curl_slist_free_all(headers);
		curl_easy_cleanup(c);
		return (int)rc;
	}
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
	curl_slist_free_all(headers);
	curl_easy_cleanup(c);
	return 0;
}

// downloads 'url' into the file 'path'
bool downloadFile(const std::string& url, const std::string& path, bool strict, std::string& err) {
	CURL* c = curl_easy_init();
	if (!c) { err = "curl could not start"; return false; }
	if (!setupCurl(c, url, strict, err)) { curl_easy_cleanup(c); return false; }
	FileSink sink = { fopen(path.c_str(), "wb"), 0 };
	if (!sink.f) { err = "could not write " + path; curl_easy_cleanup(c); return false; }
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onFileData);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L); // no overall time limit (a slow connection is fine), but not a stalled one
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 25L);
	g_trackDownload = 1;
	const CURLcode rc = curl_easy_perform(c);
	g_trackDownload = 0;
	long status = 0;
	curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
	curl_easy_cleanup(c);
	fflush(sink.f);
	fclose(sink.f);
	if (rc != CURLE_OK) { err = g_quit ? "cancelled" : curl_easy_strerror(rc); remove(path.c_str()); return false; }
	if (status != 200) { err = "GitHub answered " + std::to_string(status); remove(path.c_str()); return false; }
	return true;
}

// The first .zip among the release's files: "browser_download_url":"https://github.com/.../releases/download/v1.2.0/ShaderFun.zip"
std::string findZipAsset(const std::string& body) {
	const std::string key = "\"browser_download_url\":";
	size_t pos = 0;
	while ((pos = body.find(key, pos)) != std::string::npos) {
		pos += key.size();
		while (pos < body.size() && body[pos] == ' ') pos++;
		if (pos >= body.size() || body[pos] != '"') continue;
		const size_t end = body.find('"', pos + 1);
		if (end == std::string::npos) break;
		const std::string url = body.substr(pos + 1, end - pos - 1);
		pos = end;
		if (endsWithI(url, ".zip") && url.compare(0, strlen(ASSET_PREFIX), ASSET_PREFIX) == 0) return url;
	}
	return std::string();
}

void setState(State s, const std::string& latest = std::string(), const std::string& zipUrl = std::string()) {
	SDL_LockMutex(g_mu);
	g_state = s;
	if (s == ST_UPDATE) { g_latest = latest; g_zipUrl = zipUrl; }
	if (s == ST_FAILED) g_retryAt = SDL_GetTicks() + RETRY_MS;
	SDL_UnlockMutex(g_mu);
}

void checkNow() {
	std::string body, err;
	long status = 0;
	const int rc = httpGet(API_URL, body, status, err);
	if (g_quit) return;
	if (rc != 0) {
		smbnet::trace("update check: request failed: %s", err.c_str());
		setState(ST_FAILED);
		return;
	}
	if (status == 404) { // the repository has no release yet: nothing to offer
		smbnet::trace("update check: no release published yet");
		setState(ST_UPTODATE);
		return;
	}
	if (status != 200) { // 403 = GitHub's rate limit for this address, 5xx = GitHub is busy: try again later
		smbnet::trace("update check: GitHub answered %ld", status);
		setState(ST_FAILED);
		return;
	}
	std::string tag;
	if (!lfmutil::jsonStr(body, "tag_name", tag) || tag.empty()) {
		smbnet::trace("update check: no tag_name in the answer");
		setState(ST_FAILED);
		return;
	}
	if (isNewer(tag, APP_VERSION)) {
		const std::string zip = findZipAsset(body);
		smbnet::trace("update check: %s is available (this is %s), zip: %s", tag.c_str(), APP_VERSION, zip.empty() ? "none" : zip.c_str());
		setState(ST_UPDATE, tag, zip);
	}
	else {
		smbnet::trace("update check: %s is the latest, this is %s", tag.c_str(), APP_VERSION);
		setState(ST_UPTODATE);
	}
}

int workerMain(void*) {
	socketInitializeDefault(); // the network service (already running if something else started it)
	curl_global_init(CURL_GLOBAL_DEFAULT);
	checkNow();
	g_exited = 1;
	return 0;
}

// ------------------------------------------------------------------ the install: unpack into a staging folder
enum PathResult { P_OK, P_SKIP, P_BAD };

// Files that belong to the user and are never replaced, even if a zip happens to contain them.
bool isProtected(const std::string& rel) {
	const size_t slash = rel.find('/');
	if (slash != std::string::npos) {
		const std::string top = lower(rel.substr(0, slash));
		return top == "music" || top == "playlists" || top == "cache" || top == "lyrics" || top == "update";
	}
	static const char* const FILES[] = { "config.ini", "library.db", "library.idx", "history.db", "smb.ini", "smb.log", "smbscan.log", "usbscan.log",
		"ftp_config.txt", "last_queue.txt", "scroller.txt", "cacert.pem", "font.ttf", "update.log" };
	const std::string n = lower(rel);
	for (const char* f : FILES) if (n == f) return true;
	return false;
}

// A zip entry name -> the path inside sdmc:/switch/shaderfun/. Zips may be laid out as "shaderfun.nro", "shaders/x.frag"
// or as "switch/shaderfun/shaderfun.nro" (relative to the SD card, like TinWoo's). Nothing can ever land outside that folder.
PathResult relPath(const std::string& nameIn, std::string& rel) {
	std::string n = nameIn;
	for (char& c : n) if (c == '\\') c = '/';
	while (n.compare(0, 2, "./") == 0) n.erase(0, 2);
	if (n.empty()) return P_SKIP;
	if (n[0] == '/' || n.find(':') != std::string::npos) return P_BAD;
	size_t i = 0;
	while (i <= n.size()) { // no ".." anywhere
		size_t j = n.find('/', i);
		if (j == std::string::npos) j = n.size();
		if (n.substr(i, j - i) == "..") return P_BAD;
		i = j + 1;
	}
	if (startsWithI(n, "__MACOSX/")) return P_SKIP;
	if (startsWithI(n, "switch/shaderfun/")) n.erase(0, strlen("switch/shaderfun/"));
	else if (startsWithI(n, "switch/")) return P_SKIP; // someone else's folder
	if (n.empty() || n.back() == '/') return P_SKIP;   // a folder entry: folders are made when a file needs them
	if (isProtected(n)) return P_SKIP;
	rel = n;
	return P_OK;
}

struct ZipEntry {
	unz_file_pos pos;
	std::string rel;
	unsigned long size;
};

bool unpackZip(std::string& err) {
	unzFile uz = unzOpen(ZIP_PATH);
	if (!uz) { err = "the download is not a valid zip file"; return false; }

	// pass 1: look at everything before writing anything
	std::vector<ZipEntry> list;
	unsigned long total = 0;
	int rc = unzGoToFirstFile(uz);
	while (rc == UNZ_OK) {
		char name[512];
		unz_file_info fi;
		if (unzGetCurrentFileInfo(uz, &fi, name, sizeof(name), nullptr, 0, nullptr, 0) != UNZ_OK) { err = "the zip file is damaged"; unzClose(uz); return false; }
		if (fi.size_filename >= sizeof(name)) { err = "a file name in the zip is too long"; unzClose(uz); return false; }
		ZipEntry e;
		const PathResult pr = relPath(name, e.rel);
		if (pr == P_BAD) { err = "the zip contains an unsafe file path"; ilog("rejected entry: %s", name); unzClose(uz); return false; }
		if (pr == P_OK) {
			unzGetFilePos(uz, &e.pos);
			e.size = fi.uncompressed_size;
			total += e.size;
			list.push_back(e);
		}
		else ilog("skipped entry: %s", name);
		rc = unzGoToNextFile(uz);
	}
	if (rc != UNZ_END_OF_LIST_OF_FILE) { err = "the zip file is damaged"; unzClose(uz); return false; }
	if (list.empty()) { err = "the zip has no files for ShaderFun"; unzClose(uz); return false; }
	if (total > MAX_UNPACKED) { err = "the zip is much bigger than expected"; unzClose(uz); return false; }
	std::string nroRel;
	for (const ZipEntry& e : list) if (e.rel.find('/') == std::string::npos && endsWithI(e.rel, ".nro")) { nroRel = e.rel; break; }
	if (nroRel.empty()) { err = "the zip has no .nro file"; unzClose(uz); return false; }

	// pass 2: unpack into the staging folder (nothing live is touched)
	removeTree(STAGE_DIR);
	makeDirs(STAGE_DIR);
	std::vector<unsigned char> buf(64 * 1024);
	unsigned long done = 0;
	g_staged.clear();
	for (const ZipEntry& e : list) {
		unz_file_pos pos = e.pos;
		if (unzGoToFilePos(uz, &pos) != UNZ_OK || unzOpenCurrentFile(uz) != UNZ_OK) { err = "the zip file is damaged"; unzClose(uz); return false; }
		const std::string stage = std::string(STAGE_DIR) + "/" + e.rel;
		makeDirs(parentDir(stage));
		FILE* f = fopen(stage.c_str(), "wb");
		if (!f) { err = "could not write " + e.rel; unzCloseCurrentFile(uz); unzClose(uz); return false; }
		unsigned long written = 0;
		bool bad = false;
		while (true) {
			if (g_quit) { bad = true; err = "cancelled"; break; }
			const int n = unzReadCurrentFile(uz, buf.data(), (unsigned)buf.size());
			if (n < 0) { bad = true; err = "the zip file is damaged"; break; }
			if (n == 0) break;
			if (fwrite(buf.data(), 1, (size_t)n, f) != (size_t)n) { bad = true; err = "the SD card is full or not writable"; break; }
			written += (unsigned long)n;
			done += (unsigned long)n;
			if (total > 0) g_inPercent = (int)(((unsigned long long)done * 100ull) / total);
		}
		fflush(f);
		fclose(f);
		const int crc = unzCloseCurrentFile(uz); // also checks the file's checksum
		if (!bad && (crc != UNZ_OK || written != e.size)) { bad = true; err = "a file in the zip failed its checksum"; }
		if (bad) { unzClose(uz); return false; }
		g_staged.push_back({ stage, e.rel, e.rel == nroRel });
	}
	unzClose(uz);
	ilog("unpacked %d files (%lu bytes), app: %s", (int)g_staged.size(), total, nroRel.c_str());
	return true;
}

bool writePending(const std::vector<Staged>& list); // (below)

bool doInstall(std::string& err) {
	std::string url;
	SDL_LockMutex(g_mu);
	url = g_zipUrl;
	SDL_UnlockMutex(g_mu);
	remove(LOG_PATH);
	ilog("update to %s from %s", latestVersion().c_str(), url.c_str());
	makeDirs(UPDATE_DIR);
	removeTree(STAGE_DIR);
	remove(ZIP_PATH);
	remove(PENDING_PATH); // (an older pending update is replaced by this one)
	g_inPercent = 0;
	if (!downloadFile(url, ZIP_PATH, true, err)) { ilog("download failed: %s", err.c_str()); return false; }
	if (g_quit) { err = "cancelled"; return false; }
	SDL_LockMutex(g_mu);
	g_inState = IN_UNPACKING;
	SDL_UnlockMutex(g_mu);
	g_inPercent = 0;
	const bool ok = unpackZip(err);
	remove(ZIP_PATH);
	if (!ok) { ilog("unpacking failed: %s", err.c_str()); removeTree(STAGE_DIR); g_staged.clear(); return false; }
	if (!writePending(g_staged)) { err = "could not write the list of files"; ilog("%s", err.c_str()); removeTree(STAGE_DIR); g_staged.clear(); return false; }
	return true;
}

int installMain(void*) {
	socketInitializeDefault();
	curl_global_init(CURL_GLOBAL_DEFAULT);
	std::string err;
	const bool ok = doInstall(err);
	SDL_LockMutex(g_mu);
	if (ok) g_inState = IN_READY;
	else { g_inState = IN_FAILED; g_inError = err; }
	SDL_UnlockMutex(g_mu);
	g_inExited = 1;
	return 0;
}

// moves one staged file into place; the app itself keeps a backup of the old .nro (shaderfun.nro.bak)
bool replaceFile(const std::string& stage, const std::string& target, bool keepBackup) {
	makeDirs(parentDir(target));
	const std::string bak = target + ".bak";
	if (keepBackup) {
		remove(bak.c_str());
		rename(target.c_str(), bak.c_str()); // (fails harmlessly when there is no old file)
	}
	else remove(target.c_str());
	if (rename(stage.c_str(), target.c_str()) != 0) {
		ilog("could not move %s -> %s (errno %d)", stage.c_str(), target.c_str(), errno);
		if (keepBackup) rename(bak.c_str(), target.c_str());
		return false;
	}
	return true;
}


// ------------------------------------------------------------------ the list of staged files (pending.txt)
// Written when everything is unpacked. Whoever finds it first installs the update: the app on its way out, or - if that did not
// happen (the app closed abnormally) - the next start of the app, before anything has the .nro open.
bool safeRel(const std::string& rel) {
	if (rel.empty() || rel[0] == '/' || rel.find(':') != std::string::npos || rel.find('\\') != std::string::npos) return false;
	size_t i = 0;
	while (i <= rel.size()) {
		size_t j = rel.find('/', i);
		if (j == std::string::npos) j = rel.size();
		const std::string seg = rel.substr(i, j - i);
		if (seg == ".." || seg.empty()) return false;
		i = j + 1;
	}
	return !isProtected(rel);
}

bool writePending(const std::vector<Staged>& list) {
	FILE* f = fopen(PENDING_TMP, "wb");
	if (!f) return false;
	fprintf(f, "ShaderFun-update 1\n");
	for (const Staged& st : list) fprintf(f, "%d %s\n", st.isNro ? 1 : 0, st.rel.c_str());
	fflush(f);
	fclose(f);
	remove(PENDING_PATH);
	return rename(PENDING_TMP, PENDING_PATH) == 0;
}

bool readPending(std::vector<Staged>& out) {
	out.clear();
	FILE* f = fopen(PENDING_PATH, "rb");
	if (!f) return false;
	char line[700];
	bool header = false, nro = false;
	while (fgets(line, sizeof(line), f)) {
		std::string l = line;
		while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
		if (!header) { header = (l == "ShaderFun-update 1"); if (!header) break; continue; }
		if (l.size() < 3 || (l[0] != '0' && l[0] != '1') || l[1] != ' ') continue;
		Staged st;
		st.isNro = l[0] == '1';
		st.rel = l.substr(2);
		st.stage = std::string(STAGE_DIR) + "/" + st.rel;
		if (!safeRel(st.rel)) { ilog("pending list: unsafe path ignored: %s", st.rel.c_str()); continue; }
		if (!fileExists(st.stage)) { ilog("pending list: staged file is missing: %s", st.rel.c_str()); continue; }
		if (st.isNro) { if (nro) continue; nro = true; } // only one app
		out.push_back(st);
	}
	fclose(f);
	return header && nro; // without the app itself there is nothing worth installing
}

// moves the staged files into place. 'nroReplaced' = the app itself is now the new version; 'relaunch' = hbmenu was also asked to
// start it when this process ends (only when the user switched that on: see relaunchEnabled())
bool applyList(const std::vector<Staged>& list, const char* argv0, bool& nroReplaced, bool& relaunch) {
	nroReplaced = false;
	relaunch = false;
	const std::string sd = std::string(UPDATE_SDMC_ROOT) + "/";
	// the copy that is running now (it may not be in switch/shaderfun/): that one gets the new version
	const std::string running = (argv0 && startsWithI(argv0, sd.c_str()) && endsWithI(argv0, ".nro")) ? std::string(argv0) : std::string();
	ilog("installing %d files (running: %s)", (int)list.size(), running.empty() ? "unknown" : running.c_str());

	bool allOk = true;
	for (const Staged& st : list) { // everything except the app first...
		if (st.isNro) continue;
		if (!replaceFile(st.stage, std::string(APP_DIR) + "/" + st.rel, false)) allOk = false;
	}
	std::string nroTarget;
	for (const Staged& st : list) { // ...then the app
		if (!st.isNro) continue;
		nroTarget = running.empty() ? std::string(APP_DIR) + "/" + st.rel : running;
		if (!replaceFile(st.stage, nroTarget, true)) { allOk = false; nroTarget.clear(); }
		else nroReplaced = true;
	}
	ilog(allOk ? "done" : "finished with errors (the files that could not be replaced are still the old ones)");
	if (allOk) removeTree(UPDATE_DIR);
	else rename(PENDING_PATH, FAILED_PATH); // not tried again at every start; the staged files stay, for a look

	// start the new version: hbmenu does this for us when the app was started from it (the usual way)
	if (!nroTarget.empty() && relaunchEnabled() && envHasNextLoad()) {
		const std::string quoted = "\"" + nroTarget + "\"";
		relaunch = R_SUCCEEDED(envSetNextLoad(nroTarget.c_str(), quoted.c_str()));
		ilog(relaunch ? "asked hbmenu to start the new version" : "could not ask hbmenu to start the new version");
	}
	else if (nroReplaced) ilog("not restarting by itself: ShaderFun now closes, start it again to use the new version");
	return allOk;
}

} // namespace

// ================================================================== public API
const char* currentVersion() { return APP_VERSION; }
const char* releasesUrl() { return RELEASES_URL; }

bool enabled() { return player::configInt("update_check", 1) != 0; }

// config.ini: update_relaunch=0 stops ShaderFun asking hbmenu to start the new version by itself after an install (it does by default).
// hbmenu runs the next program inside the same process, so a closing app must not leave threads or services behind: see exitguard.h.
bool relaunchEnabled() { return player::configInt("update_relaunch", 1) != 0; }

void setEnabled(bool on) {
	player::setConfigInt("update_check", on ? 1 : 0);
	if (!on) return;
	ensureMutex();
	SDL_LockMutex(g_mu);
	if (g_state != ST_CHECKING) g_state = ST_IDLE; // switching it on again looks again
	SDL_UnlockMutex(g_mu);
}

// After an install the old program is kept as <name>.nro.bak, until the new version has run for a few seconds: if it could not even
// start, the old one is still there. Then it is not needed any more.
void removeOldBackup() {
	static bool done = false;
	if (done || g_runPath.empty()) return;
	done = true;
	const std::string bak = g_runPath + ".bak";
	if (fileExists(bak) && remove(bak.c_str()) == 0) ilog("removed %s (the new version started fine)", bak.c_str());
}

void maintain(bool online) {
	if (SDL_GetTicks() >= START_DELAY_MS && !g_quit) removeOldBackup();
	if (!enabled() || !online || g_quit) return;
	if (SDL_GetTicks() < START_DELAY_MS) return;
	ensureMutex();
	if (g_thread && g_exited) { // the last check is over
		SDL_WaitThread(g_thread, nullptr);
		g_thread = nullptr;
	}
	if (g_thread) return; // still running
	SDL_LockMutex(g_mu);
	const bool start = g_state == ST_IDLE || (g_state == ST_FAILED && SDL_GetTicks() >= g_retryAt);
	if (start) g_state = ST_CHECKING;
	SDL_UnlockMutex(g_mu);
	if (!start) return;
	g_exited = 0;
	g_thread = SDL_CreateThread(workerMain, "update-check", nullptr);
	if (!g_thread) setState(ST_FAILED);
}

bool available() {
	if (!g_mu) return false;
	SDL_LockMutex(g_mu);
	const bool a = g_state == ST_UPDATE;
	SDL_UnlockMutex(g_mu);
	return a;
}

std::string latestVersion() {
	if (!g_mu) return std::string();
	SDL_LockMutex(g_mu);
	const std::string s = g_latest;
	SDL_UnlockMutex(g_mu);
	return s;
}

std::string message() {
	// plain Latin-1 text for the scroller ('#' and '$' are control characters there, so none are used)
	return "Update available: ShaderFun " + latestVersion() + " (you have " + std::string(APP_VERSION) +
		") - download it from github.com/mrdude2478/ShaderFun-Music-Player/releases";
}

std::string status() {
	if (!enabled()) return "off";
	State s = ST_IDLE;
	std::string latest;
	if (g_mu) {
		SDL_LockMutex(g_mu);
		s = g_state;
		latest = g_latest;
		SDL_UnlockMutex(g_mu);
	}
	switch (s) {
	case ST_CHECKING: return "on - checking...";
	case ST_UPTODATE: return std::string("on - up to date (") + APP_VERSION + ")";
	case ST_UPDATE: return "on - " + latest + " is available";
	case ST_FAILED: return "on - could not check (offline?)";
	default: return std::string("on (") + APP_VERSION + ")";
	}
}

bool installVisible() {
	if (!g_mu) return false;
	SDL_LockMutex(g_mu);
	const bool v = (g_state == ST_UPDATE && !g_zipUrl.empty()) || g_inState != IN_NONE;
	SDL_UnlockMutex(g_mu);
	return v;
}

bool installBusy() { return g_inState == IN_DOWNLOADING || g_inState == IN_UNPACKING; }
bool installReady() { return g_inState == IN_READY; }

std::string installStatus() {
	switch (g_inState) {
	case IN_DOWNLOADING: return "downloading " + std::to_string((int)g_inPercent) + "%";
	case IN_UNPACKING: return "unpacking " + std::to_string((int)g_inPercent) + "%";
	case IN_READY: return "ready - closing";
	case IN_FAILED: {
		std::string e;
		if (g_mu) { SDL_LockMutex(g_mu); e = g_inError; SDL_UnlockMutex(g_mu); }
		return "failed: " + e + "  (A: try again)";
	}
	default: return relaunchEnabled() ? "press A (the app closes and starts again)" : "press A (the app closes to install it)";
	}
}

bool startInstall(std::string& error) {
	ensureMutex();
	SDL_LockMutex(g_mu);
	if (g_inState == IN_DOWNLOADING || g_inState == IN_UNPACKING || g_inState == IN_READY) {
		SDL_UnlockMutex(g_mu);
		error = "The update is already being installed";
		return false;
	}
	if (g_zipUrl.empty()) {
		SDL_UnlockMutex(g_mu);
		error = "This release has no zip file: download it from the Releases page";
		return false;
	}
	if (caPath().empty()) {
		SDL_UnlockMutex(g_mu);
		error = "Downloading needs cacert.pem so GitHub's certificate can be checked (see the README)";
		return false;
	}
	g_inState = IN_DOWNLOADING;
	g_inPercent = 0;
	g_inError.clear();
	SDL_UnlockMutex(g_mu);
	if (g_inThread) { SDL_WaitThread(g_inThread, nullptr); g_inThread = nullptr; } // an earlier, finished attempt
	g_inExited = 0;
	g_inThread = SDL_CreateThread(installMain, "update-install", nullptr);
	if (!g_inThread) {
		SDL_LockMutex(g_mu);
		g_inState = IN_FAILED;
		g_inError = "the install could not start";
		SDL_UnlockMutex(g_mu);
		error = "The install could not start";
		return false;
	}
	return true;
}

// Runs after SDL, the audio and romfs have been shut down: the .nro is no longer open, so it can be replaced.
bool applyStaged(const char* argv0) {
	if (g_inState != IN_READY || g_staged.empty()) return false;
	const std::vector<Staged> list = g_staged;
	g_staged.clear();
	bool nroReplaced = false, relaunch = false;
	return applyList(list, argv0, nroReplaced, relaunch);
}

// Runs first thing in main(), before romfsInit(): nothing has the .nro open yet. Installs an update that was downloaded earlier but
// not installed (the app closed in an unexpected way). Returns true when the new version was started: main() should return at once.
bool applyPendingAtStartup(const char* argv0) {
	const std::string sd = std::string(UPDATE_SDMC_ROOT) + "/";
	if (argv0 && startsWithI(argv0, sd.c_str()) && endsWithI(argv0, ".nro")) g_runPath = argv0;
	if (!fileExists(PENDING_PATH)) return false;
	ilog("found an update that is waiting to be installed");
	std::vector<Staged> list;
	if (!readPending(list)) {
		ilog("the list of staged files is not usable: the update is not installed");
		rename(PENDING_PATH, FAILED_PATH);
		return false;
	}
	bool nroReplaced = false, relaunch = false;
	applyList(list, argv0, nroReplaced, relaunch);
	// The program file is the new version now but the code running here is the old one (and romfs would be opened from the new file):
	// it must not carry on. main() returns at once; the new version is started by hbmenu (relaunch) or by the user.
	return nroReplaced;
}

// breadcrumbs in update.log while an update is being installed: if the app ever dies on its way out, the log shows how far it got
void exitNote(const char* text) {
	if (g_inState == IN_READY) ilog("exit: %s", text);
}

void shutdown() {
	g_quit = 1; // the transfer in progress notices this within a moment (onProgress)
	if (g_thread) {
		for (int i = 0; i < 150 && !g_exited; i++) SDL_Delay(10); // never wait long: a request may be stuck on the network
		if (g_exited) SDL_WaitThread(g_thread, nullptr);
		else { exitguard::leftBehind(); SDL_DetachThread(g_thread); }
		g_thread = nullptr;
	}
	if (g_inThread) { // an install in progress is cancelled (the download stops within a moment; the staging folder is cleaned next time)
		for (int i = 0; i < 150 && !g_inExited; i++) SDL_Delay(10);
		if (g_inExited) SDL_WaitThread(g_inThread, nullptr);
		else { exitguard::leftBehind(); SDL_DetachThread(g_inThread); }
		g_inThread = nullptr;
	}
}

} // namespace updatecheck
