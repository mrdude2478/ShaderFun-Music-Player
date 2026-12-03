#pragma once
// Internet radio (SHOUTcast / Icecast) sends the song title INSIDE the audio stream: when the request has "Icy-MetaData: 1" the
// server answers with "icy-metaint: N" and then, after every N bytes of audio, one length byte (x16) followed by that many bytes of
// text like  StreamTitle='Artist - Title';StreamUrl='';  . This takes such a stream apart: audio comes out, the title is kept.
// It works on whatever pieces the network delivers (a block may be cut anywhere) and never trusts the data: every length is checked.

#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

namespace icy {

// ---- text helpers (the title comes from a stranger's server)
inline bool validUtf8(const std::string& s) {
	size_t i = 0;
	while (i < s.size()) {
		const unsigned char c = (unsigned char)s[i];
		int n = 0;
		if (c < 0x80) n = 0;
		else if (c >= 0xC2 && c <= 0xDF) n = 1;
		else if (c >= 0xE0 && c <= 0xEF) n = 2;
		else if (c >= 0xF0 && c <= 0xF4) n = 3;
		else return false;
		for (int k = 1; k <= n; k++) {
			if (i + (size_t)k >= s.size() || ((unsigned char)s[i + (size_t)k] & 0xC0) != 0x80) return false;
		}
		i += (size_t)n + 1;
	}
	return true;
}

inline std::string latin1ToUtf8(const std::string& s) {
	std::string out;
	out.reserve(s.size() + s.size() / 4);
	for (unsigned char c : s) {
		if (c < 0x80) out += (char)c;
		else { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
	}
	return out;
}

// cuts to at most 'maxBytes' without breaking a UTF-8 character
inline std::string cutUtf8(const std::string& s, size_t maxBytes) {
	if (s.size() <= maxBytes) return s;
	size_t n = maxBytes;
	while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
	return s.substr(0, n);
}

// control characters out, runs of spaces become one, trimmed, UTF-8 (a title that is not valid UTF-8 is taken as Latin-1)
inline std::string cleanTitle(const std::string& raw) {
	std::string s = validUtf8(raw) ? raw : latin1ToUtf8(raw);
	std::string out;
	bool space = true; // (so there is no space at the start)
	for (unsigned char c : s) {
		if (c < 0x20 || c == 0x7F) c = ' ';
		if (c == ' ') { if (!space) out += ' '; space = true; }
		else { out += (char)c; space = false; }
	}
	while (!out.empty() && out.back() == ' ') out.pop_back();
	return cutUtf8(out, 200);
}

// StreamTitle='...'; out of a metadata block. false when the block has no StreamTitle at all.
inline bool parseStreamTitle(const std::string& block, std::string& title) {
	const std::string key = "StreamTitle='";
	const size_t a = block.find(key);
	if (a == std::string::npos) return false;
	const size_t start = a + key.size();
	size_t end = block.find("';", start); // an apostrophe inside the title (Don't) is not followed by a semicolon
	if (end == std::string::npos) {        // sloppy servers: no closing quote
		end = block.find(';', start);
		if (end == std::string::npos) end = block.size();
		while (end > start && (block[end - 1] == '\0' || block[end - 1] == '\'')) end--;
	}
	title = cleanTitle(block.substr(start, end - start));
	return true;
}

class Demux {
public:
	explicit Demux(int metaint = 0) { reset(metaint); }

	void reset(int metaint) {
		metaint_ = (metaint > 0 && metaint <= 65536) ? metaint : 0; // (no sane server uses more)
		untilMeta_ = metaint_;
		metaLeft_ = 0;
		meta_.clear();
		changed_ = false;
	}

	// Takes the next piece of the stream. The audio in it is appended to 'audio'.
	void feed(const uint8_t* data, size_t n, std::vector<uint8_t>& audio) {
		if (metaint_ == 0) { audio.insert(audio.end(), data, data + n); return; }
		size_t i = 0;
		while (i < n) {
			if (metaLeft_ > 0) { // inside a metadata block
				const size_t take = (size_t)metaLeft_ < n - i ? (size_t)metaLeft_ : n - i;
				meta_.append((const char*)data + i, take);
				i += take;
				metaLeft_ -= (int)take;
				if (metaLeft_ == 0) finishBlock();
			}
			else if (untilMeta_ == 0) { // the length byte
				const int len = data[i++] * 16;
				if (len == 0) untilMeta_ = metaint_;
				else { metaLeft_ = len; meta_.clear(); }
			}
			else { // audio
				const size_t take = (size_t)untilMeta_ < n - i ? (size_t)untilMeta_ : n - i;
				audio.insert(audio.end(), data + i, data + i + take);
				i += take;
				untilMeta_ -= (int)take;
			}
		}
	}

	// true once after the title changed (also to "" when the station clears it)
	bool takeChanged() { const bool c = changed_; changed_ = false; return c; }
	const std::string& title() const { return title_; }
	int metaint() const { return metaint_; }

private:
	void finishBlock() {
		std::string t;
		if (parseStreamTitle(meta_, t) && t != title_) { title_ = t; changed_ = true; }
		meta_.clear();
		untilMeta_ = metaint_;
	}

	int metaint_ = 0, untilMeta_ = 0, metaLeft_ = 0;
	std::string meta_, title_;
	bool changed_ = false;
};

} // namespace icy
