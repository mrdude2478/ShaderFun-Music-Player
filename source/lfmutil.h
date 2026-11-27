#pragma once
// Small helpers for the Last.fm client (lastfm.cpp): MD5 (needed to sign every request), form encoding, text clean-up and
// a tiny reader for the few JSON fields Last.fm's answers are needed for. No other dependencies, so they can be tested on a PC.

#include <math.h>
#include <stdint.h>
#include <map>
#include <string>

namespace lfmutil {

// MD5 (RFC 1321), lower case hex
inline std::string md5Hex(const std::string& data) {
	static uint32_t K[64];
	static bool ready = false;
	static const int R[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
		5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
		4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
		6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
	if (!ready) {
		for (int i = 0; i < 64; i++) K[i] = (uint32_t)(4294967296.0 * fabs(sin((double)(i + 1))));
		ready = true;
	}
	uint32_t a0 = 0x67452301u, b0 = 0xefcdab89u, c0 = 0x98badcfeu, d0 = 0x10325476u;
	std::string msg = data;
	msg.push_back((char)0x80);
	while (msg.size() % 64 != 56) msg.push_back((char)0);
	const uint64_t bits = (uint64_t)data.size() * 8u;
	for (int i = 0; i < 8; i++) msg.push_back((char)((bits >> (8 * i)) & 0xff));
	for (size_t off = 0; off < msg.size(); off += 64) {
		uint32_t M[16];
		for (int i = 0; i < 16; i++) {
			const unsigned char* p = (const unsigned char*)msg.data() + off + (size_t)i * 4;
			M[i] = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
		}
		uint32_t A = a0, B = b0, C = c0, D = d0;
		for (int i = 0; i < 64; i++) {
			uint32_t F;
			int g;
			if (i < 16) { F = (B & C) | (~B & D); g = i; }
			else if (i < 32) { F = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
			else if (i < 48) { F = B ^ C ^ D; g = (3 * i + 5) % 16; }
			else { F = C ^ (B | ~D); g = (7 * i) % 16; }
			F = F + A + K[i] + M[g];
			A = D; D = C; C = B;
			B = B + ((F << R[i]) | (F >> (32 - R[i])));
		}
		a0 += A; b0 += B; c0 += C; d0 += D;
	}
	static const char* const HEX = "0123456789abcdef";
	std::string out;
	const uint32_t parts[4] = { a0, b0, c0, d0 };
	for (int w = 0; w < 4; w++)
		for (int i = 0; i < 4; i++) {
			const unsigned char byte = (unsigned char)((parts[w] >> (8 * i)) & 0xff);
			out.push_back(HEX[byte >> 4]);
			out.push_back(HEX[byte & 15]);
		}
	return out;
}

// valid UTF-8 only (a broken character becomes '?'): Last.fm refuses a request with bad text, and the signature is made from the same text
inline std::string cleanUtf8(const std::string& s) {
	std::string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size();) {
		const unsigned char c = (unsigned char)s[i];
		if (c < 0x80) { out += (c < 0x20 && c != '\t') ? ' ' : (char)c; i++; continue; }
		int len = (c >= 0xF0 && c < 0xF8) ? 4 : (c >= 0xE0 && c < 0xF0) ? 3 : (c >= 0xC2 && c < 0xE0) ? 2 : 0;
		bool ok = len > 0 && i + (size_t)len <= s.size();
		for (int k = 1; ok && k < len; k++) if (((unsigned char)s[i + (size_t)k] & 0xC0) != 0x80) ok = false;
		if (ok) { out.append(s, i, (size_t)len); i += (size_t)len; }
		else { out += '?'; i++; }
	}
	return out;
}

inline std::string urlEncode(const std::string& s) {
	static const char* const HEX = "0123456789ABCDEF";
	std::string out;
	for (size_t i = 0; i < s.size(); i++) {
		const unsigned char c = (unsigned char)s[i];
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
		else { out += '%'; out += HEX[c >> 4]; out += HEX[c & 15]; }
	}
	return out;
}

// api_sig: every parameter (except format and callback) as name + value, in name order, then the secret; MD5 of that
inline std::string sign(const std::map<std::string, std::string>& params, const std::string& secret) {
	std::string s;
	for (const auto& kv : params) {
		if (kv.first == "format" || kv.first == "callback" || kv.first == "api_sig") continue;
		s += kv.first;
		s += kv.second;
	}
	s += secret;
	return md5Hex(s);
}

inline std::string formBody(const std::map<std::string, std::string>& params) {
	std::string b;
	for (const auto& kv : params) {
		if (!b.empty()) b += '&';
		b += urlEncode(kv.first) + "=" + urlEncode(kv.second);
	}
	return b;
}

// ---- the few JSON fields we need: {"error":9,"message":"..."}  {"session":{"name":"x","key":"y"}}
inline bool jsonInt(const std::string& body, const char* name, int& out) {
	const std::string pat = std::string("\"") + name + "\":";
	const size_t p = body.find(pat);
	if (p == std::string::npos) return false;
	size_t i = p + pat.size();
	while (i < body.size() && body[i] == ' ') i++;
	bool neg = false;
	if (i < body.size() && body[i] == '-') { neg = true; i++; }
	if (i >= body.size() || body[i] < '0' || body[i] > '9') return false;
	long v = 0;
	while (i < body.size() && body[i] >= '0' && body[i] <= '9' && v < 100000000) { v = v * 10 + (body[i] - '0'); i++; }
	out = (int)(neg ? -v : v);
	return true;
}

inline bool jsonStr(const std::string& body, const char* name, std::string& out) {
	const std::string pat = std::string("\"") + name + "\":";
	const size_t p = body.find(pat);
	if (p == std::string::npos) return false;
	size_t i = p + pat.size();
	while (i < body.size() && body[i] == ' ') i++;
	if (i >= body.size() || body[i] != '"') return false;
	i++;
	out.clear();
	while (i < body.size() && body[i] != '"') {
		if (body[i] == '\\' && i + 1 < body.size()) {
			i++;
			if (body[i] == 'n' || body[i] == 't') out += ' ';
			else if (body[i] == 'u') { out += '?'; i += 4; }   // (a \uXXXX escape: not needed for what is read here)
			else out += body[i];
		}
		else out += body[i];
		i++;
	}
	return true;
}

} // namespace lfmutil
