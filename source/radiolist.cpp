#include "radiolist.h"

#include <SDL2/SDL.h>
#include <sys/stat.h>

#include "player.h"   // CHANGED: player::refreshRadioQueue() when the station list changes
#include "smbnet.h" // trace()

namespace radiolist {
namespace {

const char* const PATH = "sdmc:/switch/shaderfun/radio.txt";

std::vector<radiostations::Station> g_list;
uint32_t g_version = 1;
time_t g_fileTime = 0;     // the modification time of the file when it was last read or written
uint32_t g_lastCheck = 0;

time_t fileTime() {
	struct stat st;
	return stat(PATH, &st) == 0 ? st.st_mtime : 0;
}

void bump() { g_version++; }

bool saveList() {
	const bool ok = radiostations::save(PATH, g_list);
	g_fileTime = fileTime();
	if (!ok) smbnet::trace("radio: could not write %s", PATH);
	return ok;
}

} // namespace

void init() {
	radiostations::load(PATH, g_list);
	g_fileTime = fileTime();
	bump();
	smbnet::trace("radio: %d stations", (int)g_list.size());
}

void poll() {
	const uint32_t now = SDL_GetTicks();
	if (now - g_lastCheck < 3000) return;
	g_lastCheck = now;
	const time_t t = fileTime();
	if (t == g_fileTime) return;
	g_fileTime = t;
	radiostations::load(PATH, g_list); // (a file that was deleted: the list becomes empty)
	bump();
	smbnet::trace("radio: radio.txt changed: %d stations", (int)g_list.size());
}

const std::vector<radiostations::Station>& stations() { return g_list; }
int count() { return (int)g_list.size(); }
uint32_t version() { return g_version; }

bool add(const std::string& name, const std::string& url, std::string& error) {
	if (!radiostations::add(g_list, name, url, error)) return false;
	if (!saveList()) { g_list.pop_back(); error = "The list could not be saved (is the SD card write protected?)"; return false; }
	bump();
	player::refreshRadioQueue(); // CHANGED: the player's radio:// queue is a snapshot; rebuild it so the new station can be played
	return true;
}

bool remove(int index) {
	if (index < 0 || index >= (int)g_list.size()) return false;
	const radiostations::Station gone = g_list[(size_t)index];
	radiostations::removeAt(g_list, (size_t)index);
	if (!saveList()) { g_list.insert(g_list.begin() + index, gone); return false; }
	bump();
	player::refreshRadioQueue(); // CHANGED: keep the player's radio:// queue in step with the list
	return true;
}

bool rename(int index, const std::string& name, std::string& error) {
	if (index < 0 || index >= (int)g_list.size()) { error = "No such station"; return false; }
	const std::string before = g_list[(size_t)index].name;
	if (!radiostations::renameAt(g_list, (size_t)index, name, error)) return false;
	if (!saveList()) { g_list[(size_t)index].name = before; error = "The list could not be saved"; return false; }
	bump();
	player::refreshRadioQueue(); // CHANGED: the station's path is unchanged, but keeping the call here makes the three editors symmetric
	return true;
}

std::string nameFor(const std::string& url) {
	const int i = radiostations::indexOfUrl(g_list, url);
	return i >= 0 ? g_list[(size_t)i].name : radiostations::hostOf(url);
}

} // namespace radiolist
