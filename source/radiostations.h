#pragma once
// The list of stations: sdmc:/switch/shaderfun/radio.txt, one per line, "Name | address" (lines starting with # are comments). A plain
// text file like smb.ini, so it can be edited on a computer, copied, and backed up. The Switch (keyboard), the web remote and the file
// all end up here.

#include <stdio.h>

#include <fstream>
#include <string>
#include <vector>

#include "icydemux.h"      // (the text helpers: cleanTitle / cutUtf8)
#include "radioplaylist.h" // (trimmed, isHttpUrl, lowerCase)

namespace radiostations {

struct Station {
	std::string name, url;
};

const size_t MAX_STATIONS = 200;
const size_t MAX_URL = 500;
const size_t MAX_NAME = 60;

// "http://host:8000/live" -> "host"
inline std::string hostOf(const std::string& url) {
	size_t s = url.find("://");
	s = (s == std::string::npos) ? 0 : s + 3;
	size_t e = url.find_first_of("/:?#", s);
	std::string h = url.substr(s, e == std::string::npos ? std::string::npos : e - s);
	const size_t at = h.find('@');
	return at == std::string::npos ? h : h.substr(at + 1);
}

// What was typed or pasted as an address, made into one: "stream.example.com:8000/live" gets http:// in front. false (with a reason)
// when it cannot be an address.
inline bool normalizeUrl(const std::string& typed, std::string& url, std::string& why) {
	std::string u = radioplaylist::trimmed(typed);
	if (u.empty()) { why = "There is no address"; return false; }
	for (unsigned char c : u) if (c <= ' ' || c == 0x7F || c == '|') { why = "The address has spaces or odd characters in it"; return false; }
	if (!radioplaylist::isHttpUrl(u)) {
		if (u.find("://") != std::string::npos) { why = "Only http:// and https:// addresses work"; return false; }
		if (u.find('.') == std::string::npos && u.find(':') == std::string::npos) { why = "That does not look like an address"; return false; }
		u = "http://" + u;
	}
	if (u.size() > MAX_URL) { why = "The address is too long"; return false; }
	if (hostOf(u).empty()) { why = "The address has no host name"; return false; }
	url = u;
	return true;
}

// a name without '|' or control characters, at most MAX_NAME bytes; the host name when nothing is left
inline std::string cleanName(const std::string& raw, const std::string& url) {
	std::string n = raw;
	for (char& c : n) if (c == '|') c = ' ';
	n = icy::cutUtf8(icy::cleanTitle(n), MAX_NAME);
	return n.empty() ? hostOf(url) : n;
}

// One line of the file. false for comments, empty lines and lines that are no use.
inline bool parseLine(const std::string& rawLine, Station& out) {
	const std::string line = radioplaylist::trimmed(rawLine);
	if (line.empty() || line[0] == '#') return false;
	std::string name, addr;
	const size_t bar = line.find('|');
	if (bar == std::string::npos) addr = line;
	else { name = line.substr(0, bar); addr = line.substr(bar + 1); }
	std::string url, why;
	if (!normalizeUrl(addr, url, why)) return false;
	out.url = url;
	out.name = cleanName(name, url);
	return true;
}

inline std::vector<Station> parse(const std::string& text) {
	std::vector<Station> list;
	size_t pos = 0;
	if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) pos = 3; // a BOM from a Windows editor
	while (pos <= text.size() && list.size() < MAX_STATIONS) {
		size_t e = text.find('\n', pos);
		if (e == std::string::npos) e = text.size();
		Station s;
		if (parseLine(text.substr(pos, e - pos), s)) {
			bool dup = false;
			for (const Station& x : list) if (radioplaylist::lowerCase(x.url) == radioplaylist::lowerCase(s.url)) { dup = true; break; }
			if (!dup) list.push_back(s);
		}
		pos = e + 1;
	}
	return list;
}

inline std::string serialize(const std::vector<Station>& list) {
	std::string s = "# ShaderFun internet radio stations. One per line:  Name | address\n"
	                "# The address is a stream (MP3) or a playlist (.pls / .m3u) that names one. Lines starting with # are ignored.\n";
	for (const Station& st : list) s += st.name + " | " + st.url + "\n";
	return s;
}

inline bool load(const std::string& path, std::vector<Station>& out) {
	std::ifstream f(path, std::ios::binary);
	if (!f.is_open()) { out.clear(); return false; }
	std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	out = parse(text.size() > 1000000 ? text.substr(0, 1000000) : text);
	return true;
}

inline bool save(const std::string& path, const std::vector<Station>& list) {
	const std::string tmp = path + ".tmp";
	{
		std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
		if (!f.is_open()) return false;
		const std::string s = serialize(list);
		f.write(s.data(), (std::streamsize)s.size());
		f.flush();
		if (!f) return false;
	}
	::remove(path.c_str());
	return ::rename(tmp.c_str(), path.c_str()) == 0;
}

inline int indexOfUrl(const std::vector<Station>& list, const std::string& url) {
	const std::string u = radioplaylist::lowerCase(url);
	for (size_t i = 0; i < list.size(); i++) if (radioplaylist::lowerCase(list[i].url) == u) return (int)i;
	return -1;
}

// ---- editing (the message is for the person who typed it)
inline bool add(std::vector<Station>& list, const std::string& name, const std::string& typedUrl, std::string& error) {
	std::string url;
	if (!normalizeUrl(typedUrl, url, error)) return false;
	if (list.size() >= MAX_STATIONS) { error = "The list is full (" + std::to_string(MAX_STATIONS) + " stations)"; return false; }
	const int dup = indexOfUrl(list, url);
	if (dup >= 0) { error = "Already in the list as " + list[(size_t)dup].name; return false; }
	list.push_back({ cleanName(name, url), url });
	return true;
}

inline bool removeAt(std::vector<Station>& list, size_t index) {
	if (index >= list.size()) return false;
	list.erase(list.begin() + (long)index);
	return true;
}

inline bool renameAt(std::vector<Station>& list, size_t index, const std::string& name, std::string& error) {
	if (index >= list.size()) { error = "No such station"; return false; }
	const std::string n = cleanName(name, list[index].url);
	if (n.empty()) { error = "The name is empty"; return false; }
	list[index].name = n;
	return true;
}

} // namespace radiostations
