#include "exitguard.h"
#include "shaderupdate.h"
#include "lfmutil.h" // jsonStr(): reads "tag_name" from GitHub's answer
#include "player.h"  // the on / off setting lives in config.ini
#include "smbnet.h"  // trace(): the log

#include <SDL2/SDL.h>
#include <switch.h>
#include <curl/curl.h>
#include <minizip/unzip.h>

#include <ctype.h>
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <vector>

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

namespace shaderupdate {
namespace {

// ---- the repository: change these three lines (and nothing else) if it ever moves
const char* const API_URL = "https://api.github.com/repos/mrdude2478/shaderfun-shaders/releases/latest";
const char* const RELEASES_URL = "https://github.com/mrdude2478/shaderfun-shaders/releases";
const char* const USER_AGENT = "ShaderFun-Switch/" APP_VERSION;
const char* const ASSET_PREFIX = "https://github.com/mrdude2478/shaderfun-shaders/releases/download/"; // compared without regard to upper / lower case

const char* const APP_DIR = "sdmc:/switch/shaderfun";
const char* const WORK_DIR = "sdmc:/switch/shaderfun/shaderupdate";
const char* const STAGE_DIR = "sdmc:/switch/shaderfun/shaderupdate/stage";
const char* const ZIP_PATH = "sdmc:/switch/shaderfun/shaderupdate/shaders.zip";
const char* const VERSION_PATH = "sdmc:/switch/shaderfun/shaders_version.txt";
const char* const LOG_PATH = "sdmc:/switch/shaderfun/shaderupdate.log";

const size_t MAX_ZIP = 400u * 1024u * 1024u;                // the download (models and images can be large)
const unsigned long MAX_UNPACKED = 800ul * 1024ul * 1024ul; // everything inside it
const size_t MAX_BODY = 512 * 1024;
const Uint32 START_DELAY_MS = 8000;                         // after the program update check, once the app has settled
const Uint32 RETRY_MS = 5 * 60 * 1000;

enum State { ST_IDLE, ST_CHECKING, ST_UPTODATE, ST_UPDATE, ST_FAILED };
enum InState { IN_NONE, IN_DOWNLOADING, IN_UNPACKING, IN_INSTALLING, IN_DONE, IN_FAILED };

struct Staged {
	std::string stage;  // where the unpacked file waits
	std::string rel;    // its path inside sdmc:/switch/shaderfun/ (shaders/..., images/..., models/...)
};

SDL_mutex* g_mu = nullptr;
SDL_Thread* g_thread = nullptr;     // main thread only
volatile int g_quit = 0;
volatile int g_exited = 0;
State g_state = ST_IDLE;            // (g_mu)
std::string g_latest;               // (g_mu)
std::string g_zipUrl;               // (g_mu)
Uint32 g_retryAt = 0;               // (g_mu)

SDL_Thread* g_inThread = nullptr;   // main thread only
volatile int g_inExited = 0;
volatile int g_inState = IN_NONE;
volatile int g_inPercent = 0;
volatile int g_trackDownload = 0;
std::string g_inError;              // (g_mu)
std::string g_doneNote;             // (g_mu) set when an install finished
bool g_doneUnread = false;          // (g_mu)
int g_doneFiles = 0;                // (g_mu)

void ensureMutex() {
	if (!g_mu) g_mu = SDL_CreateMutex();
}

// ------------------------------------------------------------------ helpers
std::string lower(std::string s) {
	for (char& c : s) c = (char)tolower((unsigned char)c);
	return s;
}
bool startsWithI(const std::string& s, const std::string& prefix) {
	return s.size() >= prefix.size() && lower(s.substr(0, prefix.size())) == lower(prefix);
}
bool endsWithI(const std::string& s, const char* suffix) {
	const std::string x = lower(suffix);
	return s.size() >= x.size() && lower(s.substr(s.size() - x.size())) == x;
}
bool fileExists(const std::string& p) {
	struct stat st;
	return stat(p.c_str(), &st) == 0;
}
std::string parentDir(const std::string& path) {
	const size_t p = path.find_last_of('/');
	return p == std::string::npos ? std::string() : path.substr(0, p);
}
std::string trim(std::string s) {
	while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
	size_t i = 0;
	while (i < s.size() && isspace((unsigned char)s[i])) i++;
	return s.substr(i);
}

void makeDirs(const std::string& dir) {
	size_t i = dir.find(":/");
	i = (i == std::string::npos) ? 0 : i + 2;
	while (i <= dir.size()) {
		const size_t j = dir.find('/', i);
		const size_t e = j == std::string::npos ? dir.size() : j;
		if (e > i) mkdir(dir.substr(0, e).c_str(), 0777);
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

// ------------------------------------------------------------------ version tags
bool parseVersion(const std::string& s, int v[4]) {
	for (int i = 0; i < 4; i++) v[i] = 0;
	size_t i = 0;
	while (i < s.size() && !isdigit((unsigned char)s[i])) i++;
	if (i >= s.size()) return false;
	int part = 0;
	while (i < s.size() && part < 4 && isdigit((unsigned char)s[i])) {
		long n = 0;
		while (i < s.size() && isdigit((unsigned char)s[i])) { if (n < 100000000) n = n * 10 + (s[i] - '0'); i++; }
		v[part++] = (int)n;
		if (i < s.size() && (s[i] == '.' || s[i] == '-')) i++;
		else break;
	}
	return true;
}

// A pack is offered when its tag differs from the installed one, unless both are numbers and the installed one is the higher.
// (Tags such as "v1.2", "2.0.1" or "2026-12-05" all work.)
bool isNewer(const std::string& latest, const std::string& installed) {
	if (trim(latest).empty()) return false;
	if (trim(latest) == trim(installed)) return false;
	if (installed.empty()) return true;
	int a[4], b[4];
	if (parseVersion(latest, a) && parseVersion(installed, b)) {
		for (int i = 0; i < 4; i++) {
			if (a[i] != b[i]) return a[i] > b[i];
		}
		return false; // the same number written differently (v1.2 / 1.2.0)
	}
	return true;
}

void writeInstalledVersion(const std::string& tag) {
	FILE* f = fopen(VERSION_PATH, "wb");
	if (!f) return;
	fprintf(f, "%s\n", tag.c_str());
	fclose(f);
}

// ------------------------------------------------------------------ HTTP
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
	if (s->total + n > MAX_ZIP) return 0;
	const size_t w = fwrite(ptr, 1, n, s->f);
	s->total += w;
	return w;
}

int onProgress(void*, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
	if (g_trackDownload && dltotal > 0) g_inPercent = (int)((dlnow * 100) / dltotal);
	return g_quit ? 1 : 0;
}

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

bool downloadFile(const std::string& url, const std::string& path, std::string& err) {
	CURL* c = curl_easy_init();
	if (!c) { err = "curl could not start"; return false; }
	if (!setupCurl(c, url, true, err)) { curl_easy_cleanup(c); return false; }
	FileSink sink = { fopen(path.c_str(), "wb"), 0 };
	if (!sink.f) { err = "could not write " + path; curl_easy_cleanup(c); return false; }
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, onFileData);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
	curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);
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

// the first .zip among the release's files that comes from this repository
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
		if (endsWithI(url, ".zip") && startsWithI(url, ASSET_PREFIX)) return url;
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
	if (rc != 0) { smbnet::trace("shader update check: request failed: %s", err.c_str()); setState(ST_FAILED); return; }
	if (status == 404) { smbnet::trace("shader update check: no release published yet"); setState(ST_UPTODATE); return; }
	if (status != 200) { smbnet::trace("shader update check: GitHub answered %ld", status); setState(ST_FAILED); return; }
	std::string tag;
	if (!lfmutil::jsonStr(body, "tag_name", tag) || tag.empty()) { smbnet::trace("shader update check: no tag_name"); setState(ST_FAILED); return; }
	const std::string installed = installedVersion();
	if (isNewer(tag, installed)) {
		const std::string zip = findZipAsset(body);
		smbnet::trace("shader update check: %s is available (installed: %s), zip: %s", tag.c_str(), installed.empty() ? "none" : installed.c_str(), zip.empty() ? "none" : zip.c_str());
		setState(ST_UPDATE, tag, zip);
	}
	else {
		SDL_LockMutex(g_mu);
		g_latest = tag;
		SDL_UnlockMutex(g_mu);
		smbnet::trace("shader update check: %s is the latest, installed: %s", tag.c_str(), installed.c_str());
		setState(ST_UPTODATE);
	}
}

int workerMain(void*) {
	socketInitializeDefault();
	curl_global_init(CURL_GLOBAL_DEFAULT);
	checkNow();
	g_exited = 1;
	return 0;
}

// ------------------------------------------------------------------ the install
enum PathResult { P_OK, P_SKIP, P_BAD };

// A zip entry name -> a path inside sdmc:/switch/shaderfun/. Only shaders/, images/ and models/ are accepted.
// (Entries may also be written as "switch/shaderfun/shaders/...", relative to the SD card.)
PathResult relPath(const std::string& nameIn, std::string& rel) {
	std::string n = nameIn;
	for (char& c : n) if (c == '\\') c = '/';
	while (n.compare(0, 2, "./") == 0) n.erase(0, 2);
	if (n.empty()) return P_SKIP;
	if (n[0] == '/' || n.find(':') != std::string::npos) return P_BAD;
	size_t i = 0;
	while (i <= n.size()) {
		size_t j = n.find('/', i);
		if (j == std::string::npos) j = n.size();
		if (n.substr(i, j - i) == "..") return P_BAD;
		i = j + 1;
	}
	if (startsWithI(n, "__MACOSX/")) return P_SKIP;
	if (startsWithI(n, "switch/shaderfun/")) n.erase(0, strlen("switch/shaderfun/"));
	if (n.empty() || n.back() == '/') return P_SKIP; // a folder entry
	const size_t slash = n.find('/');
	if (slash == std::string::npos) return P_SKIP;   // a file in the top of the zip (readme ...): not content
	const std::string top = lower(n.substr(0, slash));
	if (top != "shaders" && top != "images" && top != "models") return P_SKIP;
	n = top + n.substr(slash); // the three folders are lower case on the SD card
	const std::string base = n.substr(n.find_last_of('/') + 1);
	if (base.empty() || base[0] == '.') return P_SKIP; // .DS_Store and friends
	rel = n;
	return P_OK;
}

struct ZipEntry {
	unz_file_pos pos;
	std::string rel;
	unsigned long size;
};

bool unpackZip(std::vector<Staged>& staged, std::string& err) {
	unzFile uz = unzOpen(ZIP_PATH);
	if (!uz) { err = "the download is not a valid zip file"; return false; }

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
	if (list.empty()) { err = "the zip has no shaders, images or models folder"; unzClose(uz); return false; }
	if (total > MAX_UNPACKED) { err = "the zip is much bigger than expected"; unzClose(uz); return false; }

	removeTree(STAGE_DIR);
	makeDirs(STAGE_DIR);
	std::vector<unsigned char> buf(64 * 1024);
	unsigned long done = 0;
	staged.clear();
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
		const int crc = unzCloseCurrentFile(uz);
		if (!bad && (crc != UNZ_OK || written != e.size)) { bad = true; err = "a file in the zip failed its checksum"; }
		if (bad) { unzClose(uz); return false; }
		staged.push_back({ stage, e.rel });
	}
	unzClose(uz);
	ilog("unpacked %d files (%lu bytes)", (int)staged.size(), total);
	return true;
}

// moves the unpacked files into sdmc:/switch/shaderfun/. The program is not involved, so this can happen while it runs.
bool moveIntoPlace(const std::vector<Staged>& staged, int& moved) {
	moved = 0;
	bool allOk = true;
	for (const Staged& st : staged) {
		const std::string target = std::string(APP_DIR) + "/" + st.rel;
		makeDirs(parentDir(target));
		remove(target.c_str());
		if (rename(st.stage.c_str(), target.c_str()) != 0) {
			ilog("could not move %s -> %s", st.stage.c_str(), target.c_str());
			allOk = false;
			continue;
		}
		moved++;
	}
	return allOk;
}

bool doInstall(std::string& tag, int& moved, std::string& err) {
	std::string url;
	SDL_LockMutex(g_mu);
	url = g_zipUrl;
	tag = g_latest;
	SDL_UnlockMutex(g_mu);
	remove(LOG_PATH);
	ilog("shader pack %s from %s", tag.c_str(), url.c_str());
	makeDirs(WORK_DIR);
	removeTree(STAGE_DIR);
	remove(ZIP_PATH);
	g_inPercent = 0;
	if (!downloadFile(url, ZIP_PATH, err)) { ilog("download failed: %s", err.c_str()); return false; }
	if (g_quit) { err = "cancelled"; return false; }
	SDL_LockMutex(g_mu);
	g_inState = IN_UNPACKING;
	SDL_UnlockMutex(g_mu);
	g_inPercent = 0;
	std::vector<Staged> staged;
	const bool ok = unpackZip(staged, err);
	remove(ZIP_PATH);
	if (!ok) { ilog("unpacking failed: %s", err.c_str()); removeTree(STAGE_DIR); return false; }
	if (g_quit) { err = "cancelled"; removeTree(STAGE_DIR); return false; }
	SDL_LockMutex(g_mu);
	g_inState = IN_INSTALLING;
	SDL_UnlockMutex(g_mu);
	const bool placed = moveIntoPlace(staged, moved);
	removeTree(WORK_DIR);
	if (!placed) { err = "some files could not be written (" + std::to_string(moved) + " of " + std::to_string(staged.size()) + " installed)"; ilog("%s", err.c_str()); return false; }
	writeInstalledVersion(tag);
	ilog("done: %d files", moved);
	return true;
}

int installMain(void*) {
	socketInitializeDefault();
	curl_global_init(CURL_GLOBAL_DEFAULT);
	std::string tag, err;
	int moved = 0;
	const bool ok = doInstall(tag, moved, err);
	SDL_LockMutex(g_mu);
	if (ok) {
		g_inState = IN_DONE;
		g_doneNote = "Shaders " + tag + " installed (" + std::to_string(moved) + " files)";
		g_doneFiles = moved;
		g_doneUnread = true;
		g_state = ST_UPTODATE;
		g_zipUrl.clear();
	}
	else { g_inState = IN_FAILED; g_inError = err; }
	SDL_UnlockMutex(g_mu);
	g_inExited = 1;
	return 0;
}

} // namespace

// ================================================================== public API
const char* releasesUrl() { return RELEASES_URL; }

bool enabled() { return player::configInt("shader_update_check", 1) != 0; }

void setEnabled(bool on) {
	player::setConfigInt("shader_update_check", on ? 1 : 0);
	if (!on) return;
	ensureMutex();
	SDL_LockMutex(g_mu);
	if (g_state != ST_CHECKING) g_state = ST_IDLE; // switching it on again looks again
	SDL_UnlockMutex(g_mu);
}

std::string installedVersion() {
	FILE* f = fopen(VERSION_PATH, "rb");
	if (!f) return std::string();
	char line[200] = { 0 };
	if (!fgets(line, sizeof(line), f)) line[0] = 0;
	fclose(f);
	return trim(line);
}

void maintain(bool online) {
	if (!enabled() || !online || g_quit) return;
	if (SDL_GetTicks() < START_DELAY_MS) return;
	ensureMutex();
	if (g_thread && g_exited) {
		SDL_WaitThread(g_thread, nullptr);
		g_thread = nullptr;
	}
	if (g_thread) return;
	SDL_LockMutex(g_mu);
	const bool start = g_state == ST_IDLE || (g_state == ST_FAILED && SDL_GetTicks() >= g_retryAt);
	if (start) g_state = ST_CHECKING;
	SDL_UnlockMutex(g_mu);
	if (!start) return;
	g_exited = 0;
	g_thread = SDL_CreateThread(workerMain, "shader-update-check", nullptr);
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
	const std::string inst = installedVersion();
	switch (s) {
	case ST_CHECKING: return "on - checking...";
	case ST_UPTODATE: return inst.empty() ? std::string("on - up to date") : "on - up to date (" + inst + ")";
	case ST_UPDATE: return "on - " + latest + " is available";
	case ST_FAILED: return "on - could not check (offline?)";
	default: return inst.empty() ? std::string("on") : "on (" + inst + ")";
	}
}

bool installVisible() {
	if (!g_mu) return false;
	SDL_LockMutex(g_mu);
	const bool v = (g_state == ST_UPDATE && !g_zipUrl.empty()) || g_inState != IN_NONE;
	SDL_UnlockMutex(g_mu);
	return v;
}

bool installBusy() { return g_inState == IN_DOWNLOADING || g_inState == IN_UNPACKING || g_inState == IN_INSTALLING; }

std::string installStatus() {
	switch (g_inState) {
	case IN_DOWNLOADING: return "downloading " + std::to_string((int)g_inPercent) + "%";
	case IN_UNPACKING: return "unpacking " + std::to_string((int)g_inPercent) + "%";
	case IN_INSTALLING: return "installing...";
	case IN_DONE: {
		std::string n;
		if (g_mu) { SDL_LockMutex(g_mu); n = g_doneNote; SDL_UnlockMutex(g_mu); }
		return n.empty() ? std::string("installed") : n;
	}
	case IN_FAILED: {
		std::string e;
		if (g_mu) { SDL_LockMutex(g_mu); e = g_inError; SDL_UnlockMutex(g_mu); }
		return "failed: " + e + "  (A: try again)";
	}
	default: return "press A (no restart needed)";
	}
}

bool startInstall(std::string& error) {
	ensureMutex();
	SDL_LockMutex(g_mu);
	if (g_inState == IN_DOWNLOADING || g_inState == IN_UNPACKING || g_inState == IN_INSTALLING) {
		SDL_UnlockMutex(g_mu);
		error = "The shaders are already being installed";
		return false;
	}
	if (g_zipUrl.empty()) {
		SDL_UnlockMutex(g_mu);
		error = g_state == ST_UPDATE ? "This release has no zip file: download it from the Releases page" : "The shaders are up to date";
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
	if (g_inThread) { SDL_WaitThread(g_inThread, nullptr); g_inThread = nullptr; }
	g_inExited = 0;
	g_inThread = SDL_CreateThread(installMain, "shader-update-install", nullptr);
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

bool takeInstalled(std::string& message) {
	if (!g_mu) return false;
	SDL_LockMutex(g_mu);
	const bool r = g_doneUnread;
	if (r) { message = g_doneNote; g_doneUnread = false; }
	SDL_UnlockMutex(g_mu);
	return r;
}

void shutdown() {
	g_quit = 1;
	if (g_thread) {
		for (int i = 0; i < 150 && !g_exited; i++) SDL_Delay(10);
		if (g_exited) SDL_WaitThread(g_thread, nullptr);
		else { exitguard::leftBehind(); SDL_DetachThread(g_thread); }
		g_thread = nullptr;
	}
	if (g_inThread) { // an install in progress is cancelled; the work folder is cleaned next time
		for (int i = 0; i < 150 && !g_inExited; i++) SDL_Delay(10);
		if (g_inExited) SDL_WaitThread(g_inThread, nullptr);
		else { exitguard::leftBehind(); SDL_DetachThread(g_inThread); }
		g_inThread = nullptr;
	}
}

} // namespace shaderupdate
