#include "ui.h"
#include "player.h"
#include "tags.h"
#include "library.h"
#include "lyrics.h"
#include "lrclib.h"
#include "equalizer.h"
#include "smbnet.h"
#include "usbdrive.h"
#include "shaderpick.h"
#include "shaderupdate.h"
#include <switch.h> // software keyboard (swkbd)
#include "ftp.h"       // FTP port / user name / password (edited from Settings)
#include "smbscan.h"  // scanning the SMB share into the database (Network settings)
#include "smblib.h"   // the network library (loaded from the database)
#include "netstatus.h" // is Wi-Fi on?
#include "smbprobe.h"  // is the network share reachable?
#include "usbscan.h"   // scanning a USB drive into the database (USB page)
#include "usblib.h"    // the USB libraries (loaded from the database)
#include "alllib.h"    // the main menu library: SD card + connected network share + connected USB drives
#include "history.h"   // the play history (recently / most played)
#include "trackindex.h" // find a song in the libraries (go to its album / artist)
#include "scrobble.h"   // sending plays to ListenBrainz (Settings)
#include "lastfm.h"     // ... and to Last.fm (Settings)
#include "remote.h"     // the phone remote (Settings)
#include "updatecheck.h" // "Check for updates" (Settings)
#include "qrdisplay.h"   // the QR code of the web remote (Settings)
#include "radio.h"       // internet radio (a station is a radio:// queue entry)
#include "radiolist.h"   // the list of stations
#include "recent.h"     // the newest songs of the library (main menu + Settings)

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <SDL2/SDL_image.h>
#include <GLES2/gl2.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <memory>
#include <unordered_map>
#include <time.h>
#include <sys/stat.h>
#include <algorithm>

#ifndef SDL_TTF_VERSION_ATLEAST
#define SDL_TTF_VERSION_ATLEAST(X, Y, Z) 0
#endif
#if SDL_TTF_VERSION_ATLEAST(2, 0, 18)
#define UI_TTF32 1
#endif

namespace ui {

namespace {

// ============================================================================ look & layout
struct Color { float r, g, b, a; };
const Color C_ACCENT = { 0.00f, 0.67f, 1.00f, 1.0f };
const Color C_WHITE = { 1.00f, 1.00f, 1.00f, 1.0f };
const Color C_DIM = { 0.68f, 0.74f, 0.80f, 1.0f };
const Color C_PANEL_TOP = { 0.02f, 0.03f, 0.06f, 0.90f };
const Color C_PANEL_BOT = { 0.00f, 0.00f, 0.00f, 0.94f };

const float HUD_SECONDS = 5.0f;   // overlay stays visible this long after the last input
const float HUD_TOP = 480.0f;     // touches below this line belong to the overlay (when visible)
const float BAR_X0 = 140.0f, BAR_X1 = 1140.0f, BAR_Y = 618.0f;
const float ROW_BTN_Y = 676.0f;
const float LIB_W = 700.0f, LIB_HEAD = 100.0f, LIB_FOOT = 56.0f, ROW_H = 54.0f;

enum { SZ_SMALL, SZ_NORMAL, SZ_TITLE, SZ_LYRIC, SZ_COUNT };
const int FONT_PT[SZ_COUNT] = { 20, 26, 40, 34 }; // SZ_LYRIC: the line being sung in the lyrics box (a little smaller than SZ_TITLE so more text fits)

int g_w = 1280, g_h = 720;
bool g_ready = false;

// ============================================================================ fonts
struct FontSource {
	std::string path;
	const void* data = nullptr;
	size_t size = 0;
};
std::vector<FontSource> g_sources;
std::vector<TTF_Font*> g_faces[SZ_COUNT]; // same source order in every size
int g_fontH[SZ_COUNT] = { 24, 31, 47, 40 };

// ============================================================================ glyph / icon atlas
const int ATLAS = 2048;
GLuint g_atlasTex = 0;

struct Shelf { int y, h, x; };
std::vector<Shelf> g_shelves;
int g_nextY = 0;

struct Glyph {
	bool has = false;
	float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
	int w = 0, h = 0, xoff = 0, adv = 0;
};
std::unordered_map<uint64_t, Glyph> g_glyphs;

enum Icon {
	IC_PLAY, IC_PAUSE, IC_NEXT, IC_PREV, IC_REW, IC_FFW, IC_FOLDER, IC_NOTE, IC_UP, IC_STAR,
	IC_SPEAKER, IC_SHUFFLE, IC_REPEAT, IC_REPEAT1, IC_ONCE, IC_CLOSE, IC_ALBUM, IC_ARTIST, IC_GENRE, IC_PLAYLIST, IC_BACK, IC_VIZ, IC_EQ, IC_COUNT
};
const int ICON_PX = 64;
struct IconTex {
	float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
	int ax = 0, ay = 0;               // atlas position (for re-upload after an atlas reset)
	std::vector<uint8_t> bits;        // ICON_PX*ICON_PX alpha
};
IconTex g_icons[IC_COUNT];

bool allocRect(int w, int h, int& ox, int& oy) {
	if (w > ATLAS || h > ATLAS) return false;
	int best = -1;
	for (size_t i = 0; i < g_shelves.size(); i++) {
		const Shelf& s = g_shelves[i];
		if (s.h >= h && s.h <= h + h / 2 + 4 && s.x + w <= ATLAS) {
			if (best < 0 || s.h < g_shelves[best].h) best = (int)i;
		}
	}
	if (best < 0) {
		if (g_nextY + h > ATLAS) return false;
		g_shelves.push_back({ g_nextY, h, 0 });
		g_nextY += h;
		best = (int)g_shelves.size() - 1;
	}
	Shelf& s = g_shelves[best];
	ox = s.x;
	oy = s.y;
	s.x += w;
	return true;
}

void uploadAlpha(int x, int y, int w, int h, const uint8_t* px) {
	glBindTexture(GL_TEXTURE_2D, g_atlasTex);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_ALPHA, GL_UNSIGNED_BYTE, px);
}

// ---- polygon icons, rasterised once with 4x4 supersampling
struct Pt { float x, y; };
typedef std::vector<Pt> Poly;

bool inPoly(const Poly& p, float x, float y) {
	bool in = false;
	for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
		if (((p[i].y > y) != (p[j].y > y)) &&
			(x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x))
			in = !in;
	}
	return in;
}

void addRect(std::vector<Poly>& s, float x0, float y0, float x1, float y1) {
	s.push_back({ {x0,y0}, {x1,y0}, {x1,y1}, {x0,y1} });
}
void addTri(std::vector<Poly>& s, float ax, float ay, float bx, float by, float cx, float cy) {
	s.push_back({ {ax,ay}, {bx,by}, {cx,cy} });
}
void addLine(std::vector<Poly>& s, float x0, float y0, float x1, float y1, float t) {
	float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
	float nx = -dy / len * t * 0.5f, ny = dx / len * t * 0.5f;
	s.push_back({ {x0 + nx,y0 + ny}, {x1 + nx,y1 + ny}, {x1 - nx,y1 - ny}, {x0 - nx,y0 - ny} });
}
void addRing(std::vector<Poly>& s, float cx, float cy, float rOut, float rIn) {
	const int n = 28;
	for (int i = 0; i < n; i++) {
		const float a0 = i * 6.2831853f / n, a1 = (i + 1) * 6.2831853f / n;
		s.push_back({ {cx + cosf(a0) * rOut, cy + sinf(a0) * rOut}, {cx + cosf(a1) * rOut, cy + sinf(a1) * rOut},
			{cx + cosf(a1) * rIn, cy + sinf(a1) * rIn}, {cx + cosf(a0) * rIn, cy + sinf(a0) * rIn} });
	}
}
void addCircle(std::vector<Poly>& s, float cx, float cy, float r) {
	Poly p;
	for (int i = 0; i < 24; i++) {
		float a = i * 6.2831853f / 24.0f;
		p.push_back({ cx + cosf(a) * r, cy + sinf(a) * r });
	}
	s.push_back(p);
}

std::vector<Poly> iconShapes(Icon ic) {
	std::vector<Poly> s;
	switch (ic) {
	case IC_PLAY: addTri(s, 0.28f, 0.14f, 0.86f, 0.50f, 0.28f, 0.86f); break;
	case IC_PAUSE: addRect(s, 0.20f, 0.16f, 0.42f, 0.84f); addRect(s, 0.58f, 0.16f, 0.80f, 0.84f); break;
	case IC_NEXT: addTri(s, 0.14f, 0.20f, 0.68f, 0.50f, 0.14f, 0.80f); addRect(s, 0.72f, 0.20f, 0.86f, 0.80f); break;
	case IC_PREV: addTri(s, 0.86f, 0.20f, 0.32f, 0.50f, 0.86f, 0.80f); addRect(s, 0.14f, 0.20f, 0.28f, 0.80f); break;
	case IC_REW: addTri(s, 0.52f, 0.22f, 0.06f, 0.50f, 0.52f, 0.78f); addTri(s, 0.94f, 0.22f, 0.48f, 0.50f, 0.94f, 0.78f); break;
	case IC_FFW: addTri(s, 0.06f, 0.22f, 0.52f, 0.50f, 0.06f, 0.78f); addTri(s, 0.48f, 0.22f, 0.94f, 0.50f, 0.48f, 0.78f); break;
	case IC_FOLDER:
		addRect(s, 0.07f, 0.30f, 0.93f, 0.84f);
		s.push_back({ {0.07f,0.16f}, {0.40f,0.16f}, {0.52f,0.30f}, {0.07f,0.30f} });
		break;
	case IC_NOTE:
		addCircle(s, 0.31f, 0.74f, 0.17f);
		addRect(s, 0.42f, 0.14f, 0.54f, 0.74f);
		s.push_back({ {0.54f,0.14f}, {0.86f,0.34f}, {0.86f,0.50f}, {0.54f,0.32f} });
		break;
	case IC_UP: addTri(s, 0.50f, 0.10f, 0.14f, 0.50f, 0.86f, 0.50f); addRect(s, 0.40f, 0.46f, 0.60f, 0.90f); break;
	case IC_STAR: {
		Poly p;
		for (int i = 0; i < 10; i++) {
			float a = -1.5707963f + i * 3.14159265f / 5.0f;
			float r = (i % 2 == 0) ? 0.44f : 0.19f;
			p.push_back({ 0.5f + cosf(a) * r, 0.54f + sinf(a) * r });
		}
		s.push_back(p);
		break;
	}
	case IC_SPEAKER:
		addRect(s, 0.08f, 0.38f, 0.26f, 0.62f);
		s.push_back({ {0.26f,0.38f}, {0.52f,0.16f}, {0.52f,0.84f}, {0.26f,0.62f} });
		addRect(s, 0.62f, 0.38f, 0.69f, 0.62f);
		addRect(s, 0.76f, 0.26f, 0.83f, 0.74f);
		break;
	case IC_SHUFFLE:
		addLine(s, 0.06f, 0.26f, 0.52f, 0.74f, 0.10f); addLine(s, 0.06f, 0.74f, 0.52f, 0.26f, 0.10f);
		addLine(s, 0.48f, 0.74f, 0.78f, 0.74f, 0.10f); addLine(s, 0.48f, 0.26f, 0.78f, 0.26f, 0.10f);
		addTri(s, 0.76f, 0.58f, 0.96f, 0.74f, 0.76f, 0.90f); addTri(s, 0.76f, 0.10f, 0.96f, 0.26f, 0.76f, 0.42f);
		break;
	case IC_REPEAT:
	case IC_REPEAT1:
		addLine(s, 0.18f, 0.30f, 0.70f, 0.30f, 0.10f); addLine(s, 0.82f, 0.36f, 0.82f, 0.62f, 0.10f);
		addLine(s, 0.30f, 0.70f, 0.82f, 0.70f, 0.10f); addLine(s, 0.18f, 0.38f, 0.18f, 0.64f, 0.10f);
		addTri(s, 0.66f, 0.12f, 0.94f, 0.30f, 0.66f, 0.48f); addTri(s, 0.34f, 0.52f, 0.06f, 0.70f, 0.34f, 0.88f);
		if (ic == IC_REPEAT1) {
			addRect(s, 0.47f, 0.38f, 0.55f, 0.64f);
			addTri(s, 0.38f, 0.46f, 0.47f, 0.38f, 0.47f, 0.50f);
		}
		break;
	case IC_ONCE:
		addLine(s, 0.08f, 0.50f, 0.58f, 0.50f, 0.12f);
		addTri(s, 0.52f, 0.26f, 0.84f, 0.50f, 0.52f, 0.74f);
		addRect(s, 0.88f, 0.26f, 0.96f, 0.74f);
		break;
	case IC_ALBUM: // a disc
		addRing(s, 0.5f, 0.5f, 0.44f, 0.15f);
		break;
	case IC_ARTIST: { // head and shoulders
		addCircle(s, 0.5f, 0.28f, 0.18f);
		Poly body;
		for (int i = 0; i <= 14; i++) {
			const float a = 3.14159265f + i * 3.14159265f / 14.0f; // upper half circle
			body.push_back({ 0.5f + cosf(a) * 0.38f, 0.92f + sinf(a) * 0.40f });
		}
		s.push_back(body);
		break;
	}
	case IC_GENRE: // a tag
		s.push_back({ {0.08f,0.50f}, {0.36f,0.18f}, {0.92f,0.18f}, {0.92f,0.82f}, {0.36f,0.82f} });
		break;
	case IC_PLAYLIST: // list lines with a small play arrow
		addRect(s, 0.08f, 0.18f, 0.62f, 0.30f); addRect(s, 0.08f, 0.44f, 0.62f, 0.56f); addRect(s, 0.08f, 0.70f, 0.46f, 0.82f);
		addTri(s, 0.70f, 0.40f, 0.94f, 0.64f, 0.70f, 0.88f);
		break;
	case IC_BACK: // arrow pointing left
		addTri(s, 0.10f, 0.50f, 0.46f, 0.14f, 0.46f, 0.86f); addRect(s, 0.40f, 0.42f, 0.92f, 0.58f);
		break;
	case IC_VIZ: // equaliser bars
		addRect(s, 0.12f, 0.48f, 0.30f, 0.88f); addRect(s, 0.41f, 0.14f, 0.59f, 0.88f); addRect(s, 0.70f, 0.58f, 0.88f, 0.88f);
		break;
	case IC_CLOSE:
		addLine(s, 0.20f, 0.20f, 0.80f, 0.80f, 0.14f); addLine(s, 0.80f, 0.20f, 0.20f, 0.80f, 0.14f);
		break;
	case IC_EQ: // five sliders at different heights
		addRect(s, 0.14f, 0.48f, 0.24f, 0.86f); addRect(s, 0.11f, 0.44f, 0.27f, 0.50f);
		addRect(s, 0.34f, 0.24f, 0.44f, 0.86f); addRect(s, 0.31f, 0.20f, 0.47f, 0.26f);
		addRect(s, 0.54f, 0.40f, 0.64f, 0.86f); addRect(s, 0.51f, 0.36f, 0.67f, 0.42f);
		addRect(s, 0.74f, 0.14f, 0.84f, 0.86f); addRect(s, 0.71f, 0.10f, 0.87f, 0.16f);
		break;
	default: break;
	}
	return s;
}

void rasterIcon(Icon ic) {
	IconTex& t = g_icons[ic];
	t.bits.assign(ICON_PX * ICON_PX, 0);
	std::vector<Poly> shapes = iconShapes(ic);
	const int SS = 4;
	for (int y = 0; y < ICON_PX; y++) {
		for (int x = 0; x < ICON_PX; x++) {
			int hits = 0;
			for (int sy = 0; sy < SS; sy++) {
				for (int sx = 0; sx < SS; sx++) {
					float fx = (x + (sx + 0.5f) / SS) / ICON_PX;
					float fy = (y + (sy + 0.5f) / SS) / ICON_PX;
					for (const Poly& p : shapes) {
						if (inPoly(p, fx, fy)) { hits++; break; }
					}
				}
			}
			t.bits[y * ICON_PX + x] = (uint8_t)(hits * 255 / (SS * SS));
		}
	}
}

void placeIcon(Icon ic) {
	IconTex& t = g_icons[ic];
	const int cell = ICON_PX + 2;
	int ox, oy;
	if (!allocRect(cell, cell, ox, oy)) return;
	std::vector<uint8_t> buf(cell * cell, 0);
	for (int y = 0; y < ICON_PX; y++) memcpy(&buf[(y + 1) * cell + 1], &t.bits[y * ICON_PX], ICON_PX);
	uploadAlpha(ox, oy, cell, cell, buf.data());
	t.ax = ox + 1;
	t.ay = oy + 1;
	t.u0 = (float)t.ax / ATLAS;
	t.v0 = (float)t.ay / ATLAS;
	t.u1 = (float)(t.ax + ICON_PX) / ATLAS;
	t.v1 = (float)(t.ay + ICON_PX) / ATLAS;
}

void resetAtlas() {
	printf("UI: glyph atlas full, resetting\n");
	g_glyphs.clear();
	g_shelves.clear();
	g_nextY = 0;
	std::vector<uint8_t> zero((size_t)ATLAS * ATLAS, 0);
	uploadAlpha(0, 0, ATLAS, ATLAS, zero.data());
	for (int i = 0; i < IC_COUNT; i++) placeIcon((Icon)i);
}

// ============================================================================ text
std::vector<uint32_t> decodeUtf8(const std::string& s) {
	std::vector<uint32_t> out;
	size_t i = 0, n = s.size();
	while (i < n) {
		unsigned char c = (unsigned char)s[i];
		uint32_t cp = c;
		int len = 1;
		if (c >= 0xF0 && c < 0xF8) { cp = c & 0x07; len = 4; }
		else if (c >= 0xE0) { cp = c & 0x0F; len = 3; }
		else if (c >= 0xC0) { cp = c & 0x1F; len = 2; }
		else if (c >= 0x80) { len = 1; } // stray continuation byte -> treat as Latin-1
		bool ok = (i + len <= n);
		if (ok && len > 1) {
			for (int k = 1; k < len; k++) {
				unsigned char cc = (unsigned char)s[i + k];
				if ((cc & 0xC0) != 0x80) { ok = false; break; }
				cp = (cp << 6) | (cc & 0x3F);
			}
		}
		if (!ok || (len > 1 && cp < 0x80)) { cp = c; len = 1; } // invalid: Latin-1 fallback
		out.push_back(cp);
		i += len;
	}
	return out;
}

bool glyphProvided(TTF_Font* f, uint32_t cp) {
#ifdef UI_TTF32
	return TTF_GlyphIsProvided32(f, cp) != 0;
#else
	return cp <= 0xFFFF && TTF_GlyphIsProvided(f, (Uint16)cp) != 0;
#endif
}

SDL_Surface* renderGlyph(TTF_Font* f, uint32_t cp) {
	const SDL_Color white = { 255, 255, 255, 255 };
#ifdef UI_TTF32
	return TTF_RenderGlyph32_Blended(f, cp, white);
#else
	return cp <= 0xFFFF ? TTF_RenderGlyph_Blended(f, (Uint16)cp, white) : nullptr;
#endif
}

void glyphMetrics(TTF_Font* f, uint32_t cp, int& minx, int& adv) {
	int maxx = 0, miny = 0, maxy = 0;
#ifdef UI_TTF32
	if (TTF_GlyphMetrics32(f, cp, &minx, &maxx, &miny, &maxy, &adv) != 0) { minx = 0; adv = FONT_PT[SZ_NORMAL] / 2; }
#else
	if (TTF_GlyphMetrics(f, (Uint16)cp, &minx, &maxx, &miny, &maxy, &adv) != 0) { minx = 0; adv = FONT_PT[SZ_NORMAL] / 2; }
#endif
}

Glyph& glyph(int sz, uint32_t cp) {
	const uint64_t key = ((uint64_t)sz << 32) | cp;
	auto it = g_glyphs.find(key);
	if (it != g_glyphs.end()) return it->second;

	Glyph g;
	TTF_Font* font = nullptr;
	for (TTF_Font* f : g_faces[sz]) {
		if (glyphProvided(f, cp)) { font = f; break; }
	}
	if (!font) {
		if (cp != '?') { // not in any font: show a question mark
			Glyph& q = glyph(sz, '?');
			return g_glyphs[key] = q;
		}
		font = g_faces[sz].empty() ? nullptr : g_faces[sz][0];
	}
	if (font) {
		int minx = 0, adv = 0;
		glyphMetrics(font, cp, minx, adv);
		g.adv = adv;
		SDL_Surface* raw = renderGlyph(font, cp);
		if (raw) {
			SDL_Surface* s = raw;
			if (raw->format->BytesPerPixel != 4) s = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ARGB8888, 0);
			if (s && s->w > 0 && s->h > 0) {
				const int cw = s->w + 2, ch = s->h + 2;
				int ox, oy;
				if (!allocRect(cw, ch, ox, oy)) {
					resetAtlas();
					if (!allocRect(cw, ch, ox, oy)) ox = oy = -1;
				}
				if (ox >= 0) {
					std::vector<uint8_t> buf((size_t)cw * ch, 0);
					for (int y = 0; y < s->h; y++) {
						const uint8_t* row = (const uint8_t*)s->pixels + (size_t)y * s->pitch;
						for (int x = 0; x < s->w; x++) {
							Uint32 px = *(const Uint32*)(row + x * 4);
							buf[(size_t)(y + 1) * cw + x + 1] = (uint8_t)((px & s->format->Amask) >> s->format->Ashift);
						}
					}
					uploadAlpha(ox, oy, cw, ch, buf.data());
					g.has = true;
					g.w = s->w;
					g.h = s->h;
					g.xoff = minx < 0 ? minx : 0;
					g.u0 = (float)(ox + 1) / ATLAS;
					g.v0 = (float)(oy + 1) / ATLAS;
					g.u1 = (float)(ox + 1 + s->w) / ATLAS;
					g.v1 = (float)(oy + 1 + s->h) / ATLAS;
				}
			}
			if (s != raw) SDL_FreeSurface(s);
			SDL_FreeSurface(raw);
		}
	}
	return g_glyphs[key] = g;
}

float cpsWidth(int sz, const std::vector<uint32_t>& cps, size_t from, size_t to) {
	float w = 0;
	for (size_t i = from; i < to; i++) w += glyph(sz, cps[i]).adv;
	return w;
}

float textWidth(int sz, const std::string& s) {
	std::vector<uint32_t> cps = decodeUtf8(s);
	return cpsWidth(sz, cps, 0, cps.size());
}

// ============================================================================ batching
// vertex: pos(2) uv(2) color(4) shape(4: local xy, half size xy) param(2: radius, kind)
// kind 0 = atlas (text, icons), 1 = rounded rect, 2 = rounded rect textured with the cover art
const int VERT_FLOATS = 14;
std::vector<float> g_v;
float g_alpha = 1.0f; // global fade multiplier
GLuint g_prog = 0, g_vbo = 0;
GLint g_uAtlas = -1, g_uCover = -1;
GLuint g_coverTex = 0; // cover art texture of the info panel (0 = none)

void pv(float x, float y, float u, float v, Color c,
	float lx, float ly, float hx, float hy, float rad, float kind) {
	g_v.push_back(x / g_w * 2.0f - 1.0f);
	g_v.push_back(1.0f - y / g_h * 2.0f);
	g_v.push_back(u); g_v.push_back(v);
	g_v.push_back(c.r); g_v.push_back(c.g); g_v.push_back(c.b); g_v.push_back(c.a * g_alpha);
	g_v.push_back(lx); g_v.push_back(ly); g_v.push_back(hx); g_v.push_back(hy);
	g_v.push_back(rad); g_v.push_back(kind);
}

void rrectGrad(float x, float y, float w, float h, float r, Color top, Color bot) {
	if (w <= 0 || h <= 0) return;
	const float hw = w * 0.5f, hh = h * 0.5f;
	r = fminf(r, fminf(hw, hh));
	const float p = 1.0f; // feather margin
	struct V { float x, y; Color c; };
	const V q[4] = {
		{ x - p,     y - p,     top }, { x + w + p, y - p,     top },
		{ x - p,     y + h + p, bot }, { x + w + p, y + h + p, bot } };
	const int order[6] = { 0, 1, 2, 1, 3, 2 };
	for (int k = 0; k < 6; k++) {
		const V& v = q[order[k]];
		pv(v.x, v.y, 0, 0, v.c, (v.x - (x + hw)), (v.y - (y + hh)), hw, hh, r, 1.0f);
	}
}
void rrect(float x, float y, float w, float h, float r, Color c) { rrectGrad(x, y, w, h, r, c, c); }
void coverQuad(float x, float y, float w, float h, float r) {
	const float hw = w * 0.5f, hh = h * 0.5f;
	r = fminf(r, fminf(hw, hh));
	const float p = 1.0f;
	const float xs[4] = { x - p, x + w + p, x - p, x + w + p }, ys[4] = { y - p, y - p, y + h + p, y + h + p };
	const int order[6] = { 0, 1, 2, 1, 3, 2 };
	for (int k = 0; k < 6; k++) {
		const float vx = xs[order[k]], vy = ys[order[k]];
		pv(vx, vy, (vx - x) / w, (vy - y) / h, { 1, 1, 1, 1 }, vx - (x + hw), vy - (y + hh), hw, hh, r, 2.0f);
	}
}
void circle(float cx, float cy, float rad, Color c) { rrect(cx - rad, cy - rad, rad * 2, rad * 2, rad, c); }

void quadTex(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c) {
	const float xs[4] = { x, x + w, x, x + w }, ys[4] = { y, y, y + h, y + h };
	const float us[4] = { u0, u1, u0, u1 }, vs[4] = { v0, v0, v1, v1 };
	const int order[6] = { 0, 1, 2, 1, 3, 2 };
	for (int k = 0; k < 6; k++) pv(xs[order[k]], ys[order[k]], us[order[k]], vs[order[k]], c, 0, 0, 0, 0, 0, 0.0f);
}

void drawIcon(Icon ic, float cx, float cy, float size, Color c) {
	const IconTex& t = g_icons[ic];
	quadTex(cx - size * 0.5f, cy - size * 0.5f, size, size, t.u0, t.v0, t.u1, t.v1, c);
}

enum Align { LEFT, CENTER, RIGHT };

// Draws text; if maxW > 0 the text is cut with "..." (keepTail: keep the end, e.g. for paths). Returns drawn width.
float drawText(int sz, float x, float y, const std::string& s, Color c, float maxW = 0, Align al = LEFT, bool keepTail = false) {
	if (s.empty() || g_faces[sz].empty()) return 0;
	std::vector<uint32_t> cps = decodeUtf8(s);
	float total = cpsWidth(sz, cps, 0, cps.size());
	std::vector<uint32_t> use;
	if (maxW > 0 && total > maxW) {
		const float dots = 3 * glyph(sz, '.').adv;
		size_t keep = 0;
		float w = 0;
		if (!keepTail) {
			while (keep < cps.size() && w + glyph(sz, cps[keep]).adv + dots <= maxW) w += glyph(sz, cps[keep++]).adv;
			use.assign(cps.begin(), cps.begin() + keep);
			use.insert(use.end(), 3, (uint32_t)'.');
		}
		else {
			while (keep < cps.size() && w + glyph(sz, cps[cps.size() - 1 - keep]).adv + dots <= maxW) w += glyph(sz, cps[cps.size() - 1 - keep++]).adv;
			use.assign(3, (uint32_t)'.');
			use.insert(use.end(), cps.end() - keep, cps.end());
		}
		total = w + dots;
	}
	else {
		use = cps;
	}
	if (al == CENTER) x -= total * 0.5f;
	else if (al == RIGHT) x -= total;
	float pen = roundf(x);
	const float ty = roundf(y);
	for (uint32_t cp : use) {
		const Glyph& g = glyph(sz, cp);
		if (g.has) quadTex(pen + g.xoff, ty, (float)g.w, (float)g.h, g.u0, g.v0, g.u1, g.v1, c);
		pen += g.adv;
	}
	return total;
}

Color withA(Color c, float a) { c.a *= a; return c; }

std::string fmtTime(double t) {
	if (t < 0) t = 0;
	int s = (int)t, h = s / 3600, m = (s / 60) % 60, sec = s % 60;
	char buf[32];
	if (h > 0) snprintf(buf, sizeof(buf), "%d:%02d:%02d", h, m, sec);
	else snprintf(buf, sizeof(buf), "%d:%02d", m, sec);
	return buf;
}

const char* VS = R"(
attribute vec2 aPos;
attribute vec2 aUV;
attribute vec4 aCol;
attribute vec4 aShape;
attribute vec2 aParam;
varying vec2 vUV;
varying vec4 vCol;
varying vec4 vShape;
varying vec2 vParam;
void main() {
    vUV = aUV; vCol = aCol; vShape = aShape; vParam = aParam;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

const char* FS = R"(
precision mediump float;
uniform sampler2D uAtlas;
uniform sampler2D uCover;
varying vec2 vUV;
varying vec4 vCol;
varying vec4 vShape;
varying vec2 vParam;
void main() {
    vec3 rgb = vCol.rgb;
    float a;
    if (vParam.y < 0.5) {
        a = texture2D(uAtlas, vUV).a;
    } else {
        vec2 q = abs(vShape.xy) - (vShape.zw - vParam.x);
        float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - vParam.x;
        a = clamp(0.5 - d, 0.0, 1.0);
        if (vParam.y > 1.5) rgb = texture2D(uCover, vUV).rgb;
    }
    a *= vCol.a;
    gl_FragColor = vec4(rgb * a, a);
}
)";

GLuint compile(GLenum type, const char* src) {
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &src, NULL);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[1024];
		glGetShaderInfoLog(s, sizeof(log), NULL, log);
		printf("UI shader compile error: %s\n", log);
		glDeleteShader(s);
		return 0;
	}
	return s;
}

void flush() {
	if (g_v.empty()) return;
	const GLsizei stride = VERT_FLOATS * sizeof(float);
	glUseProgram(g_prog);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // premultiplied alpha
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, g_atlasTex);
	glUniform1i(g_uAtlas, 0);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, g_coverTex ? g_coverTex : g_atlasTex); // always a valid texture
	glUniform1i(g_uCover, 1);
	glActiveTexture(GL_TEXTURE0);
	glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
	glBufferData(GL_ARRAY_BUFFER, g_v.size() * sizeof(float), g_v.data(), GL_STREAM_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, (void*)(0 * sizeof(float)));
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, (void*)(2 * sizeof(float)));
	glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (void*)(4 * sizeof(float)));
	glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, (void*)(8 * sizeof(float)));
	glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, (void*)(12 * sizeof(float)));
	for (int a = 0; a < 5; a++) glEnableVertexAttribArray(a);
	glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(g_v.size() / VERT_FLOATS));
	for (int a = 1; a < 5; a++) glDisableVertexAttribArray(a); // attribute 0 stays enabled for the shader quad
	glDisable(GL_BLEND);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	g_v.clear();
}

// ============================================================================ interaction state
enum Target {
	T_NONE = 0, T_PREV, T_REW, T_PLAY, T_FFW, T_NEXT, T_LIB, T_MODE, T_SEEK, T_VOL, T_INFO, T_AUTO,
	T_LIST, T_CLOSE, T_HOME, T_MENU, T_OUTSIDE, T_EQSLIDER
};

struct HitBox { Target id; float x0, y0, x1, y1; };
const HitBox HUD_BOXES[] = {
	{ T_SEEK, BAR_X0 - 24, BAR_Y - 26, BAR_X1 + 24, BAR_Y + 26 },
	{ T_VOL,  1010, ROW_BTN_Y - 26, 1240, ROW_BTN_Y + 26 },
	{ T_MODE, 1150, 500, 1235, 565 },
	{ T_INFO, 40, 488, 1060, 585 },     // tap the title for track info
	{ T_INFO, 1160, 568, 1235, 606 },   // the (i) chip
	{ T_AUTO, 1100, 566, 1156, 592 },   // auto-change visualisation chip
	{ T_LIB,  50, ROW_BTN_Y - 36, 260, ROW_BTN_Y + 36 },
	{ T_PREV, 470 - 40, ROW_BTN_Y - 40, 470 + 40, ROW_BTN_Y + 40 },
	{ T_REW,  560 - 40, ROW_BTN_Y - 40, 560 + 40, ROW_BTN_Y + 40 },
	{ T_PLAY, 650 - 48, ROW_BTN_Y - 44, 650 + 48, ROW_BTN_Y + 44 },
	{ T_FFW,  740 - 40, ROW_BTN_Y - 40, 740 + 40, ROW_BTN_Y + 40 },
	{ T_NEXT, 830 - 40, ROW_BTN_Y - 40, 830 + 40, ROW_BTN_Y + 40 },
};
const float VOL_X0 = 1075, VOL_X1 = 1220;

bool inBox(const HitBox& b, float x, float y) { return x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1; }

Target hudTargetAt(float x, float y) {
	for (const HitBox& b : HUD_BOXES) if (inBox(b, x, y)) return b.id;
	return T_NONE;
}

float g_hudTimer = 0.0f, g_hudAlpha = 0.0f;
uint32_t g_lastTrackChange = 0;

// touch gesture state
bool g_prevTouching = false;
bool g_touchOwned = false;       // the current touch belongs to the UI
Target g_touchTarget = T_NONE;
float g_touchSX = 0, g_touchSY = 0, g_touchLX = 0, g_touchLY = 0;
bool g_touchMoved = false;
float g_seekFrac = 0.0f;         // while dragging the progress bar

// toast
std::string g_toast;
float g_toastTimer = 0.0f;

// key repeat
struct Repeater {
	float t = 0.0f;
	bool fire(bool down, bool held, float dt, float first = 0.35f, float rep = 0.075f) {
		if (down) { t = first; return true; }
		if (!held) { t = 0; return false; }
		t -= dt;
		if (t <= 0) { t = rep; return true; }
		return false;
	}
};
Repeater g_repUp, g_repDown, g_repVol, g_repPgUp, g_repPgDown, g_repRsUp, g_repRsDown;
Repeater g_eqLeft, g_eqRight;
int g_eqBand = -1;                                  // the band a finger is dragging
// where the slider track sits inside a band row, in panel coordinates (shared by drawing and touch)
const float EQ_TRACK_X0 = 190.0f, EQ_TRACK_X1 = 560.0f, EQ_VALUE_X = 575.0f; // touching the value (right of the track) resets the band

// ============================================================================ library
enum RowKind {
	R_UP, R_PLAYDIR, R_SETDIR, R_DIR, R_FILE,                                   // folder browser
	R_BACK, R_PLAYALL, R_QUEUEALL, R_QUEUEDIR, R_TRACK, R_HOME_RADIO, R_RADIO_ADD, R_RADIO_STATION, R_RADIO_RENAME, R_RADIO_REMOVE, R_ALBUM, R_ARTIST, R_GENRE, R_PLAYLIST, R_SAVEQUEUE, R_DELPLAYLIST, R_NEWPLAYLIST, R_PICKPLAYLIST, R_RENAMEPLAYLIST, R_NETDIR, R_NETSETTINGS, R_NETFIELD, R_NETCONNECT, R_NETKEEP, R_NETSCAN, R_USBSCAN, R_USBLIB_DRIVE, R_USB_SEARCH, R_USB_ALBUMS, R_USB_ARTISTS, R_USB_GENRES, R_USB_ALL, R_USB_PLAYLISTS, R_USB_FORGET, R_QUEUE_ITEM, R_QUEUE_NOW, R_SONG_LOVE, R_QUEUE_LYRICS, R_SONG_ALBUM, R_SONG_ARTIST, R_SONG_FOLDER, R_SONG_SCAN, R_SONG_PLAYNEXT, R_SONG_REMOVE, R_QUEUE_SAVE, R_QUEUE_CLEAR, R_HIST_CLEAR, R_SMB_SEARCH, R_SMB_ALBUMS, R_SMB_ARTISTS, R_SMB_GENRES, R_SMB_ALL, R_SMB_PLAYLISTS, R_FTPSETTINGS, R_FTPFIELD, R_USBDRIVE, R_USBEJECT, R_SHADER, R_SEARCHAGAIN, // library views
	R_HOME_FOLDERS, R_HOME_ALBUMS, R_HOME_ARTISTS, R_HOME_GENRES, R_HOME_PLAYLISTS, R_HOME_NETWORK, R_HOME_SMB, R_HOME_USBLIB, R_HOME_USB, R_HOME_RECENT, R_HOME_MOST, R_HOME_ALL, R_HOME_AUTO, R_HOME_RESCAN, R_HOME_RESUME, R_HOME_SLEEP, R_HOME_SLEEPACT, R_HOME_SHADERS, R_HOME_SHORDER, R_HOME_SHSCOPE, R_HOME_SEARCH, R_HOME_ONLINELYR, R_HOME_SETTINGS, R_HOME_SHTOAST, R_HOME_SHFADE, R_HOME_HUDTRACK, R_HOME_HIDENET, R_HOME_RSMODE, R_HOME_LOGPLAYS, R_HOME_DOCKRES, R_HOME_IDLE, R_HOME_IDLEBL, R_HOME_LBON, R_HOME_LBTOKEN, R_HOME_LBNOW, R_HOME_LBALL, R_HOME_RECENTADD, R_HOME_RECENTN, R_HOME_LFMON, R_HOME_LFMKEY, R_HOME_LFMSECRET, R_HOME_LFMLOGIN, R_HOME_LFMNOW, R_HOME_REMOTEON, R_HOME_REMOTEPORT, R_HOME_REMOTEQR, R_HOME_USBAUTO, R_HOME_UPDATECHK, R_HOME_UPDATEGET, R_HOME_SHUPCHK, R_HOME_SHUPGET,
	R_HOME_EQ, R_EQ_BYPASS, R_EQ_PRESET, R_EQ_BAND0, R_EQ_BAND1, R_EQ_BAND2, R_EQ_BAND3, R_EQ_BAND4, R_EQ_BAND5, R_EQ_BAND6, R_EQ_BAND7, R_EQ_BAND8, R_EQ_BAND9, R_SEPARATOR
};
enum PageKind { PG_FOLDERS, PG_HOME, PG_ALBUMS, PG_ARTISTS, PG_GENRES, PG_PLAYLISTS, PG_ALL, PG_ALBUM, PG_ARTIST, PG_GENRE, PG_PLAYLIST, PG_PICKLIST, PG_NETWORK, PG_SMBHOME, PG_USBLIBS, PG_USBHOME, PG_QUEUE, PG_SONGMENU, PG_HISTORY, PG_NETSETTINGS, PG_FTPSETTINGS, PG_USB, PG_SHADERS, PG_SEARCH, PG_SETTINGS, PG_EQUALIZER, PG_RECENT, PG_RADIO, PG_RADIOMENU };

struct Row {
	RowKind kind;
	std::string label;
	std::string path;
	std::string sub;   // dim text on the right (counts, artist...)
	int ref = -1;      // R_TRACK: index in View::trackPaths, R_ALBUM/R_ARTIST/R_GENRE: index in View::groups
};

struct View {
	PageKind kind = PG_HOME;
	std::string title, subtitle, emptyMsg;
	std::vector<Row> rows;
	int sel = 0;
	float scroll = 0.0f, scrollDisp = 0.0f;
	bool empty = false;
	bool merged = false;                             // built from the main menu library (it changes when a source comes or goes)
	std::string driveId;                             // pages of one scanned USB drive (the id, see usbdrive.h)
	bool network = false;                            // a search page: it searched the network library (so "Search again" does too)
	std::vector<std::string> trackPaths;             // what R_TRACK / R_PLAYALL play
	std::vector<library::Group> groups;              // what R_ALBUM / R_ARTIST / R_GENRE open
	std::shared_ptr<const library::Snapshot> snap;   // keeps the data behind 'groups' alive
	uint32_t builtVersion = 0;                       // home page: refresh when the library changes
	int builtDone = -1;
	bool dirty = false;                              // home page: rebuild on the next frame
	bool builtScanning = false;
	int plCount = 0;
	std::string playlistPath;                        // playlist page: the .m3u file (for deleting it)
	bool confirmDelete = false;                      // playlist page: 'delete' was pressed once
	std::string netPath;                             // network page: folder inside the share ("" = top)
	uint32_t usbStamp = 0;                           // USB page: which drive list it was built from
};

enum LibMode { M_MENU, M_FOLDERS, M_PICK }; // M_PICK: the 'add to playlist' page, shown over either of the others
struct Library {
	bool open = false;
	float slide = 0.0f;
	LibMode mode = M_MENU;
	View pick;                        // 'add to playlist' page
	LibMode pickReturn = M_MENU;      // where to go back to afterwards
	std::string dir;                  // folder browser: current folder
	View folder;                      // folder browser: its rows
	std::vector<View> stack;          // menu pages; stack[0] is the home page
	std::unordered_map<std::string, std::pair<int, float>> memo; // folder browser: selection per folder
} g_lib;

View& cur() {
	if (g_lib.mode == M_PICK) return g_lib.pick;
	if (g_lib.mode == M_FOLDERS) return g_lib.folder;
	if (g_lib.stack.empty()) { static View none; return none; }
	return g_lib.stack.back();
}

float listTop() { return LIB_HEAD; }
float listBottom() { return (float)g_h - LIB_FOOT; }
float listHeight() { return listBottom() - listTop(); }
float maxScroll(const View& v) { return fmaxf(0.0f, v.rows.size() * ROW_H - listHeight()); }

void clampScroll(View& v) { v.scroll = fminf(fmaxf(v.scroll, 0.0f), maxScroll(v)); }

void ensureVisible(View& v) {
	const float top = v.sel * ROW_H, bot = top + ROW_H;
	if (top < v.scroll) v.scroll = top;
	else if (bot > v.scroll + listHeight()) v.scroll = bot - listHeight();
	clampScroll(v);
}

void openQr(); // (below: the QR code of the web remote's address)
void libQueueRow(int idx, bool playNext); // (below: adds a row's songs to the queue)
void libOpenRadioFor(const std::string& path); // (below: the station page, with this station selected)

void showToast(const std::string& t) {
	g_toast = t;
	g_toastTimer = 2.4f + (t.size() > 50 ? fminf(3.0f, 0.03f * (float)(t.size() - 50)) : 0.0f); // long messages need longer to read
}

// ---- auto-change visualisation: Off -> 30 s -> 45 s -> 60 s -> 2 min -> Off
const int AUTO_STEPS[] = { 0, 30, 45, 60, 120 };
int g_autoSecs = 0;
const std::vector<std::string>* g_shList = nullptr; // the shaders that can play right now (owned by main.cpp)
const int* g_shCur = nullptr;                       // index of the shader showing now
std::string g_lastSearch;                           // the last thing searched for
std::string g_shaderRequest;                        // a shader chosen on the Shaders page, waiting for main.cpp
bool g_shaderRequestPreview = false;                // ...just a preview (no toast, not remembered as your choice)
struct ShaderPreview {                              // the Shaders page plays the highlighted shader
	bool active = false;
	bool keep = false;          // X was pressed: the shader on screen stays
	std::string origin;         // what was showing when the page opened (it returns when the page is left)
	std::string lastAsked;
	int lastSel = -1;
	float timer = 0.0f;
} g_prev;

std::string autoLabel() {
	if (g_autoSecs == 0) return "off";
	if (g_autoSecs >= 120) return "every " + std::to_string(g_autoSecs / 60) + " min";
	return "every " + std::to_string(g_autoSecs) + " s";
}

// ---- sleep timer: Off -> 15 -> 30 -> 45 -> 60 -> 90 min -> after this track -> Off
const int SLEEP_STEPS[] = { 0, 15, 30, 45, 60, 90, player::SLEEP_END_OF_TRACK };
int g_sleepStep = 0;             // the option picked last (minutes), for cycling
float g_quitCountdown = 0.0f;      // > 0: the app is about to close because the sleep timer ended
bool g_mediaStateReleased = false; // true while we have told the system it may go to sleep

std::string sleepLabel() {
	if (!player::sleepActive()) return "off";
	if (player::sleepAtTrackEnd()) return "pauses after this track";
	if (player::sleepFading()) return "fading out...";
	const int mins = (player::sleepSecondsLeft() + 59) / 60;
	return std::to_string(mins) + (mins == 1 ? " minute left" : " minutes left");
}

void cycleSleep() {
	int idx = 0;
	if (player::sleepActive())
		for (int i = 0; i < (int)(sizeof(SLEEP_STEPS) / sizeof(SLEEP_STEPS[0])); i++) if (SLEEP_STEPS[i] == g_sleepStep) idx = i;
	idx = (idx + 1) % (int)(sizeof(SLEEP_STEPS) / sizeof(SLEEP_STEPS[0]));
	g_sleepStep = SLEEP_STEPS[idx];
	player::setSleepTimer(g_sleepStep);
	if (g_sleepStep == 0) showToast("Sleep timer: off");
	else if (g_sleepStep < 0) showToast("Sleep timer: the music pauses after this track");
	else showToast("Sleep timer: " + std::to_string(g_sleepStep) + " minutes");
}

void cycleAuto() {
	int idx = 0;
	for (int i = 0; i < (int)(sizeof(AUTO_STEPS) / sizeof(AUTO_STEPS[0])); i++) if (AUTO_STEPS[i] == g_autoSecs) idx = i;
	idx = (idx + 1) % (int)(sizeof(AUTO_STEPS) / sizeof(AUTO_STEPS[0]));
	g_autoSecs = AUTO_STEPS[idx];
	player::setConfigInt("auto_cycle", g_autoSecs);
	showToast("Auto-change visualisation: " + autoLabel());
}

// ---- folder browser
void buildRows(const std::string& selectPath) {
	View& f = g_lib.folder;
	f.kind = PG_FOLDERS;
	f.title = "Folders";
	f.emptyMsg = "No folders or music files here";
	f.rows.clear();
	const std::string par = player::parentPath(g_lib.dir);
	if (!par.empty()) f.rows.push_back({ R_UP, "Up one folder", par, "" });
	f.rows.push_back({ R_PLAYDIR, "Play this folder", g_lib.dir, "" });
	f.rows.push_back({ R_QUEUEDIR, "Add this folder to the queue", g_lib.dir, "" });
	const bool isMusicFolder = (g_lib.dir == player::musicFolder());
	if (!usbdrive::isUsbPath(g_lib.dir)) // a USB drive may not be connected next time, so it cannot be the music folder
		f.rows.push_back({ R_SETDIR, isMusicFolder ? "This is your music folder" : "Set as music folder", g_lib.dir, "" });
	const size_t firstEntry = f.rows.size();
	std::vector<player::DirEntry> entries = player::listDirectory(g_lib.dir);
	for (const player::DirEntry& e : entries) f.rows.push_back({ e.isDir ? R_DIR : R_FILE, e.name, e.path, "" });
	f.empty = entries.empty();

	auto it = g_lib.memo.find(g_lib.dir);
	if (it != g_lib.memo.end()) {
		f.sel = std::min(it->second.first, (int)f.rows.size() - 1);
		f.scroll = it->second.second;
	}
	else {
		f.sel = (int)(firstEntry < f.rows.size() ? firstEntry : (f.rows.size() - 1));
		f.scroll = 0;
	}
	if (!selectPath.empty()) {
		for (size_t i = 0; i < f.rows.size(); i++) {
			if (f.rows[i].path == selectPath && f.rows[i].kind != R_UP) { f.sel = (int)i; break; }
		}
	}
	clampScroll(f);
	ensureVisible(f);
	f.scrollDisp = f.scroll;
}

void libEnter(const std::string& dir, const std::string& selectPath = "") {
	if (!g_lib.dir.empty()) g_lib.memo[g_lib.dir] = { g_lib.folder.sel, g_lib.folder.scroll };
	g_lib.dir = dir;
	buildRows(selectPath);
}

// ---- library views (albums, artists, genres, playlists...)
std::string plural(size_t n, const char* one, const char* many) {
	return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string pad2(int n) {
	char b[16];
	snprintf(b, sizeof(b), "%02d", n);
	return b;
}

struct Item {
	std::string path, label, sub;
};

std::string lowerStr(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
	return s;
}

// style 0: "03  Title"   style 1: title + album   style 2: title + artist
std::vector<Item> itemsFromTracks(const library::Snapshot& s, const std::vector<int>& idx, int style) {
	std::vector<Item> out;
	out.reserve(idx.size());
	for (int i : idx) {
		const library::Track& t = s.tracks[i];
		Item it;
		it.path = t.path;
		const std::string title = library::displayTitle(t);
		it.label = (style == 0 && t.trackNo > 0) ? pad2(t.trackNo) + "  " + title : title;
		if (style == 1) it.sub = library::albumDisplayName(t);
		else if (style == 2) it.sub = t.artist.empty() ? t.albumArtist : t.artist;
		out.push_back(std::move(it));
	}
	return out;
}

View makeTrackView(PageKind kind, const std::string& title, const std::string& subtitle,
	const std::vector<Item>& items, const std::string& playLabel, std::shared_ptr<const library::Snapshot> snap) {
	View v;
	v.kind = kind;
	v.title = title;
	v.subtitle = subtitle;
	v.snap = snap;
	v.empty = items.empty();
	v.emptyMsg = "No playable tracks here";
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_PLAYALL, playLabel, "", "" });
	if (!items.empty()) v.rows.push_back({ R_QUEUEALL, "Add to queue", "", "" }); // keeps the queue, adds these songs at the end
	for (size_t i = 0; i < items.size(); i++) {
		v.rows.push_back({ R_TRACK, items[i].label, items[i].path, items[i].sub, (int)i });
		v.trackPaths.push_back(items[i].path);
	}
	v.sel = items.empty() ? 1 : 3; // on the first song (after Back, Play all, Add to queue)
	return v;
}

std::string usbSummary(); // defined with the USB page below

// what the home page says about the network library
// what the home page says about the scanned USB drives
std::string usbLibSummary() {
	const std::vector<usblib::DriveInfo> ds = usblib::drives();
	int here = 0;
	for (const usblib::DriveInfo& d : ds) if (usblib::connected(d.id)) here++;
	std::string s = std::to_string(ds.size()) + (ds.size() == 1 ? " drive" : " drives");
	if (here == 0) s += " - not connected, browse only";
	else if (here < (int)ds.size()) s += " - " + std::to_string(here) + " connected";
	return s;
}

std::string smbSummary() {
	const size_t n = smblib::snapshot()->tracks.size();
	std::string s = n == 0 ? std::string(smbscan::running() ? "scanning..." : "loading...") : std::to_string(n) + " songs";
	if (!wifiConnected()) s += " - Wi-Fi off, browse only";
	else if (!smbprobe::reachable()) s += " - share not reachable, browse only";
	return s;
}

// Is the network library worth showing on the home page? Not when no share is set up or nothing has been scanned yet,
// and (only if switched on in Settings) not while Wi-Fi is off.
bool showNetworkLibrary() {
	const smbnet::Config c = smbnet::getConfig();
	if (c.server.empty() || c.share.empty()) return false;
	if (smblib::snapshot()->tracks.empty() && !smbscan::running()) return false;
	if (player::configInt("hide_net_offline", 0) != 0 && !wifiConnected()) return false;
	return true;
}

View makeHome(int plCount) {
	View v;
	v.kind = PG_HOME;
	v.title = "Library";
	v.snap = alllib::snapshot();
	v.builtVersion = library::version() + smblib::version() + usblib::version() + alllib::version() + history::version() + radiolist::version();
	v.builtDone = library::scanDone();
	v.builtScanning = library::scanning();
	v.plCount = plCount;
	const library::Snapshot& s = *v.snap;
	const bool scan = library::scanning();
	v.rows.push_back({ R_HOME_SEARCH, "Search", "", g_lastSearch.empty() ? std::string("songs, albums, artists") : "\"" + g_lastSearch + "\"" });
	v.rows.push_back({ R_HOME_FOLDERS, "Folders", "", "browse the SD card" });
	v.rows.push_back({ R_HOME_ALBUMS, "Albums", "", std::to_string(s.albums.size()) });
	v.rows.push_back({ R_HOME_ARTISTS, "Artists", "", std::to_string(s.artists.size()) });
	v.rows.push_back({ R_HOME_GENRES, "Genres", "", std::to_string(s.genres.size()) });
	v.rows.push_back({ R_HOME_PLAYLISTS, "Playlists", "", std::to_string(plCount) });
	if (!s.tracks.empty()) v.rows.push_back({ R_HOME_RECENTADD, "Recently added", "", "the newest " + std::to_string(recent::count()) + " songs" });
	v.rows.push_back({ R_HOME_ALL, "All songs", "", std::to_string(s.tracks.size()) });	
	v.rows.push_back({ R_HOME_RESCAN, "Rescan library", "",
		scan ? "scanning " + std::to_string(library::scanDone()) + " / " + std::to_string(library::scanTotal()) : "look for new music" });
	v.subtitle = scan ? "Scanning... " + std::to_string(library::scanDone()) + " / " + std::to_string(library::scanTotal())
		: plural(s.tracks.size(), "track", "tracks");
	
	v.rows.push_back({ R_SEPARATOR, "SMB share", "", "" });
	v.rows.push_back({ R_HOME_NETWORK, "Network", "", smbnet::label() });
	if (showNetworkLibrary()) v.rows.push_back({ R_HOME_SMB, "Network library", "", smbSummary() });
	
	v.rows.push_back({ R_SEPARATOR, "USB", "", "" });
	if (!usblib::drives().empty()) v.rows.push_back({ R_HOME_USBLIB, "USB library", "", usbLibSummary() });
	v.rows.push_back({ R_HOME_USB, "USB drive", "", usbSummary() });
	
	if (wifiConnected()) { // internet radio: hidden while there is no connection (the row comes back by itself when Wi-Fi does)
		v.rows.push_back({ R_SEPARATOR, "Internet radio", "", "" });
		v.rows.push_back({ R_HOME_RADIO, "Radio", "", radiolist::count() > 0 ? plural((size_t)radiolist::count(), "station", "stations") : std::string("add your first station") });
	}

	if (history::totalPlays() > 0) {
		v.rows.push_back({ R_SEPARATOR, "History", "", "" });
		v.rows.push_back({ R_HOME_RECENT, "Recently played", "", plural(history::recent().size(), "song", "songs") });
		v.rows.push_back({ R_HOME_MOST, "Most played", "", plural(history::totalPlays(), "play", "plays") + " logged" });
	}
	v.rows.push_back({ R_SEPARATOR, "Settings", "", "" });
	v.rows.push_back({ R_HOME_SETTINGS, "Settings", "", "sleep timer, lyrics, shaders..." });
	return v;
}

// ---- internet radio: the list of stations, and the options of one of them
View makeRadioView() {
	View v;
	v.kind = PG_RADIO;
	v.title = "Internet radio";
	v.builtVersion = radiolist::version();
	const std::vector<radiostations::Station>& list = radiolist::stations();
	v.subtitle = list.empty() ? std::string("No stations yet") : plural(list.size(), "station", "stations");
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_RADIO_ADD, "Add a station", "", "address and name" });
	for (size_t i = 0; i < list.size(); i++) {
		// the row's path is the radio:// path: that is what marks the station that is playing, as for a song
		v.rows.push_back({ R_RADIO_STATION, list[i].name, radio::pathFor(list[i].url), radiostations::hostOf(list[i].url), (int)i });
		v.trackPaths.push_back(radio::pathFor(list[i].url));
	}
	v.empty = list.empty();
	v.emptyMsg = "No stations yet: add one above, in the web remote (Radio tab), or in radio.txt";
	v.sel = list.empty() ? 1 : 2;
	return v;
}

View makeRadioMenu(int idx) {
	View v;
	v.kind = PG_RADIOMENU;
	v.builtVersion = radiolist::version();
	const std::vector<radiostations::Station>& list = radiolist::stations();
	if (idx < 0 || idx >= (int)list.size()) idx = 0;
	if (!list.empty()) {
		v.title = list[(size_t)idx].name;
		v.subtitle = list[(size_t)idx].url;
		v.trackPaths.push_back(radio::pathFor(list[(size_t)idx].url));
	}
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_QUEUEALL, "Add to queue", "", "" });
	v.rows.push_back({ R_RADIO_RENAME, "Rename", "", "", idx });
	v.rows.push_back({ R_RADIO_REMOVE, "Remove from the list", "", "", idx });
	v.sel = 1;
	return v;
}

View makeGroupList(PageKind kind, std::shared_ptr<const library::Snapshot> useSnap = nullptr) {
	const bool network = (useSnap != nullptr); // the network library instead of the SD card
	View v;
	v.kind = kind;
	v.snap = network ? useSnap : alllib::snapshot(); // (the main menu: SD card + whatever is connected)
	v.merged = !network;
	const library::Snapshot& s = *v.snap;
	const std::vector<library::Group>& src = (kind == PG_ALBUMS) ? s.albums : (kind == PG_ARTISTS) ? s.artists : s.genres;
	v.groups = src;
	v.title = (kind == PG_ALBUMS) ? "Albums" : (kind == PG_ARTISTS) ? "Artists" : "Genres";
	v.subtitle = plural(src.size(), kind == PG_ALBUMS ? "album" : kind == PG_ARTISTS ? "artist" : "genre",
		kind == PG_ALBUMS ? "albums" : kind == PG_ARTISTS ? "artists" : "genres");
	v.empty = src.empty();
	v.emptyMsg = network ? std::string("Nothing here yet - scan the share in Network settings") : library::scanning() ? "Scanning your music..." : "No tracks in the library yet";
	v.rows.push_back({ R_BACK, "Back", "", "" });
	const RowKind rk = (kind == PG_ALBUMS) ? R_ALBUM : (kind == PG_ARTISTS) ? R_ARTIST : R_GENRE;
	for (size_t i = 0; i < src.size(); i++) {
		const library::Group& g = src[i];
		const std::string sub = (kind == PG_ALBUMS) ? g.sub : plural(g.tracks.size(), "track", "tracks");
		v.rows.push_back({ rk, g.name, "", sub, (int)i });
	}
	v.sel = src.empty() ? 0 : 1;
	return v;
}

void sortByTitle(const library::Snapshot& s, std::vector<int>& idx);

View makeAlbumView(std::shared_ptr<const library::Snapshot> snap, const library::Group& g) {
	const bool various = lowerStr(g.sub).find("various") != std::string::npos;
	return makeTrackView(PG_ALBUM, g.name, (g.sub.empty() ? "" : g.sub + "  -  ") + plural(g.tracks.size(), "track", "tracks"),
		itemsFromTracks(*snap, g.tracks, various ? 2 : 0), "Play album", snap);
}

View makeGenreView(std::shared_ptr<const library::Snapshot> snap, const library::Group& g) {
	std::vector<int> sorted = g.tracks;
	sortByTitle(*snap, sorted);
	return makeTrackView(PG_GENRE, g.name, plural(g.tracks.size(), "track", "tracks"),
		itemsFromTracks(*snap, sorted, 2), "Play all", snap);
}

View makeArtistView(std::shared_ptr<const library::Snapshot> snap, const library::Group& g) {
	View v;
	v.kind = PG_ARTIST;
	v.snap = snap;
	v.title = g.name;
	v.groups = library::groupAlbums(*snap, g.tracks);
	v.subtitle = plural(v.groups.size(), "album", "albums") + "  -  " + plural(g.tracks.size(), "track", "tracks");
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_PLAYALL, "Play all by " + g.name, "", "" });
	if (!g.tracks.empty()) v.rows.push_back({ R_QUEUEALL, "Add to queue", "", "" });
	for (int i : g.tracks) v.trackPaths.push_back(snap->tracks[i].path);
	for (size_t i = 0; i < v.groups.size(); i++) {
		v.rows.push_back({ R_ALBUM, v.groups[i].name, "", plural(v.groups[i].tracks.size(), "track", "tracks"), (int)i });
	}
	v.sel = v.groups.empty() ? (g.tracks.empty() ? 1 : 2) : 3; // on the first album (after Back, Play all, Add to queue)
	return v;
}

// alphabetical by title (case-insensitive) so the letter jump lands on the right songs
void sortByTitle(const library::Snapshot& s, std::vector<int>& idx) {
	std::vector<std::pair<std::string, int>> keyed;
	keyed.reserve(idx.size());
	for (int i : idx) keyed.push_back({ lowerStr(library::displayTitle(s.tracks[i])), i });
	std::stable_sort(keyed.begin(), keyed.end(), [](const std::pair<std::string, int>& a, const std::pair<std::string, int>& b) {
		return a.first < b.first;
	});
	for (size_t k = 0; k < keyed.size(); k++) idx[k] = keyed[k].second;
}

View makeAllSongs(std::shared_ptr<const library::Snapshot> useSnap = nullptr) {
	const bool network = (useSnap != nullptr);
	auto snap = network ? useSnap : alllib::snapshot();
	std::vector<int> all(snap->tracks.size());
	for (size_t i = 0; i < all.size(); i++) all[i] = (int)i;
	sortByTitle(*snap, all);
	View v = makeTrackView(PG_ALL, "All songs", plural(all.size(), "track", "tracks"), itemsFromTracks(*snap, all, 2), "Play all", snap);
	v.emptyMsg = network ? std::string("Nothing here yet - scan the share in Network settings") : library::scanning() ? "Scanning your music..." : "No tracks in the library yet";
	v.merged = !network;
	return v;
}

// the scanned USB drives (plugged in or not)
View makeUsbLibsView() {
	View v;
	v.kind = PG_USBLIBS;
	v.title = "USB library";
	v.rows.push_back({ R_BACK, "Back", "", "" });
	const std::vector<usblib::DriveInfo> ds = usblib::drives();
	for (const usblib::DriveInfo& d : ds)
		v.rows.push_back({ R_USBLIB_DRIVE, d.label, d.id, std::to_string(d.songs) + " songs   " + (usblib::connected(d.id) ? "connected" : "not connected") });
	v.subtitle = plural(ds.size(), "drive", "drives");
	v.empty = ds.empty();
	v.emptyMsg = "No drive scanned yet - use \"Scan ... into the database\" on the USB drive page";
	v.sel = ds.empty() ? 0 : 1;
	return v;
}

// one scanned USB drive: search, albums, artists, genres, all songs and playlists
View makeUsbHome(const std::string& id) {
	View v;
	v.kind = PG_USBHOME;
	v.driveId = id;
	v.title = usblib::label(id);
	v.snap = usblib::snapshot(id);
	const library::Snapshot& s = *v.snap;
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_USB_SEARCH, "Search", "", g_lastSearch.empty() ? std::string("songs, albums, artists") : "\"" + g_lastSearch + "\"" });
	v.rows.push_back({ R_USB_ALBUMS, "Albums", "", std::to_string(s.albums.size()) });
	v.rows.push_back({ R_USB_ARTISTS, "Artists", "", std::to_string(s.artists.size()) });
	v.rows.push_back({ R_USB_GENRES, "Genres", "", std::to_string(s.genres.size()) });
	v.rows.push_back({ R_USB_ALL, "All songs", "", std::to_string(s.tracks.size()) });
	v.rows.push_back({ R_USB_PLAYLISTS, "Playlists", "", "" });
	v.rows.push_back({ R_USB_FORGET, "Forget this drive", "", "removes it from the database" });
	v.subtitle = plural(s.tracks.size(), "song", "songs") + (usblib::connected(id) ? std::string("  -  connected") : std::string("  -  not connected (browse only)"));
	v.sel = 1;
	return v;
}

// the network library page: albums, artists, genres and all songs of the scanned share
View makeSmbHome() {
	View v;
	v.kind = PG_SMBHOME;
	v.title = "Network library";
	v.snap = smblib::snapshot();
	const library::Snapshot& s = *v.snap;
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_SMB_SEARCH, "Search", "", g_lastSearch.empty() ? std::string("songs, albums, artists") : "\"" + g_lastSearch + "\"" });
	v.rows.push_back({ R_SMB_ALBUMS, "Albums", "", std::to_string(s.albums.size()) });
	v.rows.push_back({ R_SMB_ARTISTS, "Artists", "", std::to_string(s.artists.size()) });
	v.rows.push_back({ R_SMB_GENRES, "Genres", "", std::to_string(s.genres.size()) });
	v.rows.push_back({ R_SMB_ALL, "All songs", "", std::to_string(s.tracks.size()) });
	v.rows.push_back({ R_SMB_PLAYLISTS, "Playlists", "", "" });
	v.subtitle = s.tracks.empty() ? std::string(smblib::loading() ? "Loading..." : "Not scanned yet - use Network settings") : plural(s.tracks.size(), "song", "songs");
	v.sel = 1;
	return v;
}

// ---- the song menu: from a song to its album or artist page
View makeSongMenu(const std::string& path, int queuePos = -1) { // queuePos: its position in the playing queue (adds "play next" and "remove")
	View v;
	v.kind = PG_SONGMENU;
	const trackindex::Hit hit = trackindex::find(path);
	std::string title = player::baseName(path);
	v.rows.push_back({ R_BACK, "Back", "", "" });
	if (hit.snap) {
		title = library::displayTitle(hit.snap->tracks[hit.track]);
		const int ai = trackindex::albumGroup(hit), ci = trackindex::artistGroup(hit);
		if (ai >= 0) v.rows.push_back({ R_SONG_ALBUM, "Go to the album", path, hit.snap->albums[ai].name });
		if (ci >= 0) v.rows.push_back({ R_SONG_ARTIST, "Go to the artist", path, hit.snap->artists[ci].name });
	}
	const bool found = v.rows.size() > 1;
	if (queuePos >= 0) {
		v.rows.push_back({ R_SONG_PLAYNEXT, "Play it next", path, "", queuePos });
		v.rows.push_back({ R_SONG_REMOVE, "Remove it from the queue", path, "", queuePos });
	}
	if (lastfm::signedIn()) v.rows.push_back({ R_SONG_LOVE, "Love on Last.fm", path, "send a heart" });
	if (!hit.snap) { // not in any scanned library: offer to scan where it lives
		if (path.compare(0, 6, "smb://") == 0) v.rows.push_back({ R_SONG_SCAN, "Scan the network share into the database", path, "adds new songs, takes a few minutes" });
		else if (usbdrive::isUsbPath(path) || usbdrive::isStablePath(path)) v.rows.push_back({ R_SONG_SCAN, "Scan its USB drive into the database", path, "only new songs are read" });
	}
	if (path.compare(0, 6, "smb://") != 0) { // a file on the SD card or a USB drive: its folder can always be opened in the folder browser
		std::string real = usbdrive::isStablePath(path) ? usbdrive::resolvePath(path) : path;
		const size_t s = real.rfind('/');
		if (!real.empty() && s != std::string::npos) v.rows.push_back({ R_SONG_FOLDER, "Open its folder", path, real.substr(0, s) });
	}
	v.title = title;
	if (found) v.subtitle = "Where do you want to go?";
	else if (hit.snap) v.subtitle = "It is in the library, but has no album or artist page";
	else { // say which path was looked for, so a mismatch can be seen
		const std::string shown = path.size() > 70 ? "..." + path.substr(path.size() - 67) : path;
		v.subtitle = "Not found in the library: " + shown;
	}
	v.sel = v.rows.size() > 1 ? 1 : 0;
	return v;
}

// ---- the play history pages
std::string agoText(int64_t t) {
	const int64_t d = (int64_t)time(NULL) - t;
	if (t <= 0) return "";
	if (d < 90) return "just now";
	if (d < 3600) return std::to_string(d / 60) + " min ago";
	if (d < 86400) return std::to_string(d / 3600) + (d / 3600 == 1 ? " hour ago" : " hours ago");
	if (d < 86400 * 30) return std::to_string(d / 86400) + (d / 86400 == 1 ? " day ago" : " days ago");
	char buf[24] = "";
	time_t tt = (time_t)t;
	struct tm* p = localtime(&tt);
	if (p) { struct tm tmv = *p; strftime(buf, sizeof(buf), "%Y-%m-%d", &tmv); }
	return buf;
}

View makeHistoryView(bool most) {
	const std::vector<history::Entry> es = most ? history::mostPlayed() : history::recent();
	std::vector<Item> items;
	for (const history::Entry& e : es) {
		Item it;
		it.path = e.path;
		it.label = e.title.empty() ? player::baseName(e.path) : e.title;
		std::string who = e.artist;
		if (!e.album.empty()) who += (who.empty() ? "" : "  -  ") + e.album;
		it.sub = who + (who.empty() ? "" : "     ") + plural(e.plays, "play", "plays") + (e.lastPlayed > 0 ? "  -  " + agoText(e.lastPlayed) : std::string());
		items.push_back(std::move(it));
	}
	View v = makeTrackView(PG_HISTORY, most ? "Most played" : "Recently played",
		plural(items.size(), "song", "songs") + "  -  " + plural(history::totalPlays(), "play", "plays") + " logged",
		items, "Play all", std::make_shared<library::Snapshot>());
	v.emptyMsg = "Nothing played yet";
	if (!items.empty()) {
		v.rows.insert(v.rows.begin() + 3, Row{ R_HIST_CLEAR, "Clear the play history", "", "", 0 });
		v.sel = 4;
	}
	return v;
}

// The newest songs of the library (see recent.h); how many is a setting.
View makeRecentAddedView() {
	const std::vector<recent::Entry> es = recent::list();
	std::vector<Item> items;
	for (const recent::Entry& e : es) {
		Item it;
		it.path = e.path;
		it.label = e.title;
		std::string who = e.artist;
		if (!e.album.empty()) who += (who.empty() ? "" : "  -  ") + e.album;
		const std::string when = e.added > 0 ? "added " + agoText(e.added) : std::string();
		it.sub = who + (who.empty() || when.empty() ? "" : "     ") + when;
		items.push_back(std::move(it));
	}
	View v = makeTrackView(PG_RECENT, "Recently added",
		plural(items.size(), "song", "songs") + "  -  the newest first  -  change how many in Settings",
		items, "Play all", std::make_shared<library::Snapshot>());
	v.emptyMsg = "Nothing in the library yet";
	return v;
}

// The playing queue: every song in the order it will be played, the one playing now highlighted. A plays the highlighted song.
View makeQueueView() {
	View v;
	v.kind = PG_QUEUE;
	v.title = "Playing queue";
	const std::vector<std::string> order = player::playOrderPaths();
	const int now = player::queueIndex();

	// titles: from whichever library knows the song (the SD card, the network share, the USB drives)
	const std::shared_ptr<const library::Snapshot> sd = library::snapshot();
	const std::shared_ptr<const library::Snapshot> smb = smblib::snapshot();
	std::vector<std::shared_ptr<const library::Snapshot>> usb;
	for (const usblib::DriveInfo& d : usblib::drives()) usb.push_back(usblib::snapshot(d.id));
	std::unordered_map<std::string, const library::Track*> index;
	index.reserve(sd->tracks.size() + smb->tracks.size());
	for (const library::Track& t : sd->tracks) index[t.path] = &t;
	for (const library::Track& t : smb->tracks) index[t.path] = &t;
	for (const auto& s : usb) for (const library::Track& t : s->tracks) index[t.path] = &t;

	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_QUEUE_LYRICS, "Lyrics", "", "show or hide" });
	v.rows.push_back({ R_QUEUE_SAVE, "Save the queue as a playlist", "", "" });
	v.rows.push_back({ R_QUEUE_CLEAR, "Clear the queue", "", "the song that is playing stays" });
	int nowRow = 4;
	for (size_t i = 0; i < order.size(); i++) {
		std::string key = order[i];
		if (usbdrive::isUsbPath(key)) { const std::string st = usbdrive::stablePath(key); if (!st.empty()) key = st; } // (the database knows USB songs by drive id)
		auto f = index.find(key);
		std::string label, sub;
		if (f != index.end()) { label = library::displayTitle(*f->second); sub = f->second->artist.empty() ? f->second->albumArtist : f->second->artist; }
		else if (radio::isRadioPath(order[i])) { label = radiolist::nameFor(radio::urlOf(order[i])); sub = "internet radio"; }
		else label = player::baseName(order[i]);
		const bool isNow = (int)i == now;
		if (isNow) nowRow = (int)v.rows.size();
		v.rows.push_back({ isNow ? R_QUEUE_NOW : R_QUEUE_ITEM, std::to_string(i + 1) + ". " + label, order[i], sub, (int)i });
	}
	v.subtitle = order.empty() ? std::string("Nothing queued yet")
		: (now >= 0 ? "Playing " + std::to_string(now + 1) + " of " + std::to_string(order.size()) : std::to_string(order.size()) + " songs") + "  -  " + player::modeName(player::mode()) + "  -  X: song menu";
	v.sel = std::min(nowRow, (int)v.rows.size() - 1);
	return v;
}

View makePlaylistView(const std::string& path, const std::string& name) {
	auto snap = library::snapshot();
	auto netSnap = smblib::snapshot(); // titles of network songs come from the network library
	std::unordered_map<std::string, const library::Track*> index;
	for (const library::Track& t : snap->tracks) index[t.path] = &t;
	for (const library::Track& t : netSnap->tracks) index[t.path] = &t;
	std::vector<std::shared_ptr<const library::Snapshot>> usbSnaps; // (kept alive while the labels are built)
	for (const usblib::DriveInfo& d : usblib::drives()) {
		usbSnaps.push_back(usblib::snapshot(d.id));
		for (const library::Track& t : usbSnaps.back()->tracks) index[t.path] = &t;
	}
	std::vector<Item> items;
	for (const std::string& p : library::loadPlaylist(path)) {
		Item it;
		it.path = p;
		auto f = index.find(p);
		if (f != index.end()) {
			const library::Track& t = *f->second;
			it.label = library::displayTitle(t);
			it.sub = t.artist.empty() ? t.albumArtist : t.artist;
		}
		else {
			it.label = player::baseName(p);
		}
		items.push_back(std::move(it));
	}
	View v = makeTrackView(PG_PLAYLIST, name, plural(items.size(), "track", "tracks"), items, "Play playlist", snap);
	v.emptyMsg = "This playlist has no playable files";
	v.playlistPath = path;
	v.rows.push_back({ R_RENAMEPLAYLIST, "Rename this playlist", "", "" });
	v.rows.push_back({ R_DELPLAYLIST, "Delete this playlist", "", "" });
	return v;
}

View makePlaylistsView(bool network = false, const std::string& driveId = "") { // network / driveId: only the playlists that contain songs from the network share / that USB drive
	View v;
	v.kind = PG_PLAYLISTS;
	v.network = network;
	v.driveId = driveId;
	v.title = network ? "Network playlists" : !driveId.empty() ? usblib::label(driveId) + " playlists" : "Playlists";
	v.rows.push_back({ R_BACK, "Back", "", "" });
	if (!player::chosenQueuePaths().empty()) v.rows.push_back({ R_SAVEQUEUE, "Save my queued songs as a playlist", "", "" });
	const size_t firstList = v.rows.size();
	std::vector<library::Playlist> pls = library::listPlaylists(player::musicFolder());
	if (network || !driveId.empty()) {
		const std::string prefix = network ? std::string("smb://") : "usb://" + driveId + "/";
		std::vector<library::Playlist> keep;
		for (const library::Playlist& p : pls) if (library::playlistHasPrefix(p.path, prefix)) keep.push_back(p);
		pls.swap(keep);
	}
	for (const library::Playlist& p : pls) v.rows.push_back({ R_PLAYLIST, p.name, p.path, "" });
	v.subtitle = plural(pls.size(), "playlist", "playlists");
	v.empty = pls.empty();
	v.emptyMsg = network ? "No network playlists yet - highlight a network song, album or artist and add it to a playlist" : !driveId.empty() ? "No playlists with songs from this drive yet - highlight a song, album or artist and add it to a playlist" : "No playlists yet - add .m3u files to switch/shaderfun/playlists";
	v.sel = (int)(firstList < v.rows.size() ? firstList : v.rows.size() - 1);
	return v;
}

// 'Add to playlist' page: pick a target for the tracks of the highlighted item (kept in trackPaths)
View makePickPlaylistView(const std::vector<std::string>& paths, const std::string& what) {
	View v;
	v.kind = PG_PICKLIST;
	v.title = "Add to playlist";
	v.subtitle = what + "  -  " + plural(paths.size(), "track", "tracks");
	v.trackPaths = paths;
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_NEWPLAYLIST, "New playlist", "", "" });
	for (const library::Playlist& p : library::listPlaylists(player::musicFolder()))
		v.rows.push_back({ R_PICKPLAYLIST, p.name, p.path, "" });
	v.sel = 1;
	return v;
}

// keeps the "Playlists" count on the home page in step with the .m3u files on the card
void libUpdatePlaylistCount() {
	if (g_lib.stack.empty()) return;
	g_lib.stack[0].plCount = (int)library::listPlaylists(player::musicFolder()).size();
	g_lib.stack[0].dirty = true;
}

// ---- navigation
void libPush(View v) {
	g_lib.stack.push_back(std::move(v));
	View& t = g_lib.stack.back();
	clampScroll(t);
	ensureVisible(t);
	t.scrollDisp = t.scroll;
}

void libShowMenu() {
	g_lib.mode = M_MENU;
	if (g_lib.stack.empty()) g_lib.stack.push_back(makeHome(library::listPlaylists(player::musicFolder()).size()));
	else { g_lib.stack.resize(1); libUpdatePlaylistCount(); }
}

void libOpenFolders() {
	g_lib.mode = M_FOLDERS;
	if (g_lib.dir.empty()) {
		std::string start = player::musicFolder();
		if (player::listDirectory(start).empty() && player::parentPath(start).empty()) start = "sdmc:/";
		g_lib.dir = start;
	}
	buildRows("");
}

void libJumpMusicFolder() {
	g_lib.mode = M_FOLDERS;
	libEnter(player::musicFolder());
}

void libOpenNow() {
	if (g_lib.open) return;
	g_lib.open = true;
	if (g_lib.mode == M_FOLDERS) buildRows("");
	else if (g_lib.stack.empty()) libShowMenu();
	else libUpdatePlaylistCount();
}

bool onQueuePage() { return g_lib.open && g_lib.mode == M_MENU && !g_lib.stack.empty() && g_lib.stack.back().kind == PG_QUEUE; }

void libClose() {
	if (g_lib.mode == M_PICK) g_lib.mode = g_lib.pickReturn;
	g_lib.open = false;
	g_touchOwned = false;
	while (g_lib.mode == M_MENU && g_lib.stack.size() > 1 && (g_lib.stack.back().kind == PG_QUEUE || g_lib.stack.back().kind == PG_SONGMENU)) g_lib.stack.pop_back(); // these pages are not kept for next time
}

// rebuilds the queue page (after songs were removed / moved), keeping the selection where it was
void refreshQueuePage() {
	if (!onQueuePage()) return;
	View& qv = g_lib.stack.back();
	const int sel = qv.sel;
	const float sc = qv.scroll;
	qv = makeQueueView();
	qv.sel = std::min(sel, (int)qv.rows.size() - 1);
	qv.scroll = sc;
	clampScroll(qv);
	qv.scrollDisp = qv.scroll;
}

// the song menu was opened on its own (from the player), so B closes the library instead of going back to the main menu
bool onSongMenuDirect() { return g_lib.open && g_lib.mode == M_MENU && g_lib.stack.size() == 2 && g_lib.stack.back().kind == PG_SONGMENU; }

// opens the library on the song menu of a song (from the track info page)
void libOpenSongMenu(const std::string& path) {
	if (radio::isRadioPath(path)) { libOpenRadioFor(path); return; } // (a station has no album or artist: its page instead)
	g_lib.open = true;
	libShowMenu(); // the main menu below, so Back leads somewhere sensible
	libPush(makeSongMenu(path));
}

// X on a song of the playing queue opens its song menu
bool openSongMenuFromRow() {
	if (!onQueuePage()) return false;
	View& v = cur();
	if (v.sel < 0 || v.sel >= (int)v.rows.size()) return false;
	const Row r = v.rows[v.sel];
	if (r.kind != R_QUEUE_ITEM && r.kind != R_QUEUE_NOW) return false;
	if (radio::isRadioPath(r.path)) { libOpenRadioFor(r.path); return true; }
	libPush(makeSongMenu(r.path, r.ref)); // r.ref = its position in the queue
	return true;
}

// opens the song's folder in the folder browser, with the song selected
void libOpenFolderOf(const std::string& path) {
	const std::string real = usbdrive::isStablePath(path) ? usbdrive::resolvePath(path) : path;
	if (real.empty()) { showToast("That USB drive is not connected"); return; }
	const size_t s = real.rfind('/');
	if (s == std::string::npos) return;
	std::string dir = real.substr(0, s);
	if (!dir.empty() && dir.back() == ':') dir += "/"; // "ums0:" -> "ums0:/"
	if (g_lib.stack.size() > 1) g_lib.stack.resize(1);
	g_lib.mode = M_FOLDERS;
	libEnter(dir, real);
}

// replaces the song menu by the album / artist page of the song, with the song selected
void libGoToGroup(const std::string& path, bool album) {
	const trackindex::Hit hit = trackindex::find(path);
	const int gi = hit.snap ? (album ? trackindex::albumGroup(hit) : trackindex::artistGroup(hit)) : -1;
	if (gi < 0) { showToast("That song is not in the library"); return; }
	const library::Group g = album ? hit.snap->albums[gi] : hit.snap->artists[gi];
	View nv = album ? makeAlbumView(hit.snap, g) : makeArtistView(hit.snap, g);
	const std::string want = hit.snap->tracks[hit.track].path;
	for (size_t i = 0; i < nv.rows.size(); i++) {
		if (album && nv.rows[i].kind == R_TRACK && nv.rows[i].path == want) { nv.sel = (int)i; break; }
		if (!album && nv.rows[i].kind == R_ALBUM) { // the album of the artist that has the song
			const std::vector<int>& tr = nv.groups[nv.rows[i].ref].tracks;
			if (std::find(tr.begin(), tr.end(), hit.track) != tr.end()) { nv.sel = (int)i; break; }
		}
	}
	if (!g_lib.stack.empty() && g_lib.stack.back().kind == PG_SONGMENU) g_lib.stack.pop_back();
	libPush(std::move(nv));
	View& t = cur();
	t.scroll = fmaxf(0.0f, t.sel * ROW_H - listHeight() * 0.4f);
	clampScroll(t);
	t.scrollDisp = t.scroll;
}

// B closes only at the very top; Left goes back but never closes
void libBack(bool allowClose) {
	if (g_lib.mode == M_PICK) { g_lib.mode = g_lib.pickReturn; return; }
	if (g_lib.mode == M_FOLDERS) {
		const std::string par = player::parentPath(g_lib.dir);
		if (!par.empty()) libEnter(par, g_lib.dir);
		else libShowMenu();
	}
	else if (g_lib.stack.size() > 1) { g_lib.stack.pop_back(); if (g_lib.stack.size() == 1) libUpdatePlaylistCount(); }
	else if (allowClose) libClose();
}

// keeps the home page's counts and the scan progress current
void libRefreshHome() {
	if (g_lib.stack.empty()) return;
	View& h = g_lib.stack[0];
	const bool scan = library::scanning();
	if (!h.dirty && h.builtVersion == library::version() + smblib::version() + usblib::version() + alllib::version() + history::version() + radiolist::version() && h.builtScanning == scan && (!scan || h.builtDone == library::scanDone())) return;
	View nv = makeHome(h.plCount);
	nv.sel = std::min(std::max(h.sel, 0), (int)nv.rows.size() - 1); // a row may have disappeared (sleep timer option)
	nv.scroll = h.scroll;
	nv.scrollDisp = h.scrollDisp;
	h = std::move(nv);
	clampScroll(g_lib.stack[0]);
}

std::vector<std::string> pathsOf(const library::Snapshot& s, const std::vector<int>& idx) {
	std::vector<std::string> out;
	out.reserve(idx.size());
	for (int i : idx) out.push_back(s.tracks[i].path);
	return out;
}

// ---- naming playlists with the Switch's on-screen keyboard
const char* const BAD_NAME_CHARS = "/\\:*?\"<>|"; // not allowed in file names on the SD card

// Called by the keyboard when the user presses OK: refuses names that cannot be a file name
SwkbdTextCheckResult checkPlaylistName(char* text, size_t size) {
	bool blank = true;
	for (const char* c = text; *c; c++) {
		if (strchr(BAD_NAME_CHARS, *c)) {
			snprintf(text, size, "A name can't contain  / \\ : * ? \" < > |");
			return SwkbdTextCheckResult_Bad;
		}
		if (*c != ' ') blank = false;
	}
	if (blank) {
		snprintf(text, size, "Please type a name.");
		return SwkbdTextCheckResult_Bad;
	}
	return SwkbdTextCheckResult_OK;
}

// Tidies a name for use as a file name (the keyboard check normally makes this a no-op)
std::string cleanPlaylistName(const std::string& in) {
	std::string out;
	for (char c : in) if (!strchr(BAD_NAME_CHARS, c) && (unsigned char)c >= 0x20) out += c;
	while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
	size_t a = 0;
	while (a < out.size() && out[a] == ' ') a++;
	return out.substr(a);
}

enum NameResult { NAME_OK, NAME_CANCELLED, NAME_UNAVAILABLE };

// Opens the keyboard. NAME_UNAVAILABLE means it could not be shown at all (e.g. the app was launched in a way
// that does not allow applets), so the caller can fall back to an automatic name.
NameResult askPlaylistName(const char* header, const std::string& initial, std::string& out) {
	SwkbdConfig kbd;
	if (R_FAILED(swkbdCreate(&kbd, 0))) return NAME_UNAVAILABLE;
	swkbdConfigMakePresetDefault(&kbd);
	swkbdConfigSetHeaderText(&kbd, header);
	swkbdConfigSetGuideText(&kbd, "Playlist name");
	swkbdConfigSetOkButtonText(&kbd, "Save");
	swkbdConfigSetInitialText(&kbd, initial.c_str());
	swkbdConfigSetStringLenMax(&kbd, 48);
	swkbdConfigSetTextCheckCallback(&kbd, checkPlaylistName);

	char buf[256] = { 0 };
	const u64 t0 = armGetSystemTick();
	const ::Result rc = swkbdShow(&kbd, buf, sizeof(buf));
	const double secs = (double)(armGetSystemTick() - t0) / (double)armGetSystemTickFreq();
	swkbdClose(&kbd);

	if (R_FAILED(rc)) return secs < 0.3 ? NAME_UNAVAILABLE : NAME_CANCELLED; // an instant failure = it never opened
	out = cleanPlaylistName(buf);
	return out.empty() ? NAME_CANCELLED : NAME_OK;
}

// A keyboard for any text (server address, user name, password...). NAME_OK with an empty text means "cleared".
NameResult askText(const char* header, const char* guide, const std::string& initial, int maxLen, bool password, std::string& out) {
	SwkbdConfig kbd;
	if (R_FAILED(swkbdCreate(&kbd, 0))) return NAME_UNAVAILABLE;
	if (password) swkbdConfigMakePresetPassword(&kbd);
	else swkbdConfigMakePresetDefault(&kbd);
	swkbdConfigSetHeaderText(&kbd, header);
	swkbdConfigSetGuideText(&kbd, guide);
	swkbdConfigSetOkButtonText(&kbd, "Save");
	if (!initial.empty()) swkbdConfigSetInitialText(&kbd, initial.c_str());
	swkbdConfigSetStringLenMax(&kbd, maxLen);

	char buf[256] = { 0 };
	const u64 t0 = armGetSystemTick();
	const ::Result rc = swkbdShow(&kbd, buf, sizeof(buf));
	const double secs = (double)(armGetSystemTick() - t0) / (double)armGetSystemTickFreq();
	swkbdClose(&kbd);
	if (R_FAILED(rc)) return secs < 0.3 ? NAME_UNAVAILABLE : NAME_CANCELLED;

	std::string t = buf;
	size_t a = 0, b = t.size();
	while (a < b && (t[a] == ' ' || t[a] == '\t')) a++;
	while (b > a && (t[b - 1] == ' ' || t[b - 1] == '\t')) b--;
	out = t.substr(a, b - a); // a single space therefore clears a field
	return NAME_OK;
}

// "<dir>/<name>.m3u", with " 2", " 3"... added if that file already exists
std::string uniquePlaylistPath(const std::string& name, std::string& finalName) {
	const std::string dir = library::playlistsDir();
	for (int i = 1; i < 10000; i++) {
		finalName = (i == 1) ? name : name + " " + std::to_string(i);
		const std::string path = dir + "/" + finalName + ".m3u";
		struct stat st;
		if (stat(path.c_str(), &st) != 0) return path;
	}
	finalName = name;
	return dir + "/" + name + ".m3u";
}

// First free "Playlist N" (the keyboard's suggestion, and the fallback name)
std::string suggestPlaylistName() {
	std::string n;
	uniquePlaylistPath("Playlist", n);
	return n == "Playlist" ? "Playlist 1" : n;
}

void saveQueueAsPlaylist(bool wholeQueue = false) { // wholeQueue: every song in the queue (the queue page), not only the ones you picked
	std::vector<std::string> q;
	int stationsLeftOut = 0;
	for (const std::string& p : wholeQueue ? player::queuePaths() : player::chosenQueuePaths()) { // not the tracks the player loaded by itself
		if (radio::isRadioPath(p)) { stationsLeftOut++; continue; } // (a playlist cannot hold an internet station)
		if (usbdrive::isUsbPath(p)) { const std::string st = usbdrive::stablePath(p); if (!st.empty()) q.push_back(st); } // (a USB song is saved by its drive id, not by the slot name)
		else q.push_back(p);
	}
	if (q.empty()) { showToast(stationsLeftOut > 0 ? "Internet radio stations cannot be saved in a playlist" : "You haven't queued anything yet"); return; }
	mkdir("sdmc:/switch/shaderfun", 0777);
	mkdir(library::playlistsDir().c_str(), 0777);
	char stamp[48];
	time_t now = time(nullptr);
	strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M", localtime(&now));
	const std::string stampName = std::string("Queue ") + stamp;
	std::string wanted;
	const NameResult nr = askPlaylistName("Name this playlist", stampName, wanted);
	if (nr == NAME_CANCELLED) { showToast("Cancelled - no playlist was made"); return; }
	if (nr == NAME_UNAVAILABLE) wanted = stampName;
	std::string name;
	const std::string savePath = uniquePlaylistPath(wanted, name);
	if (library::savePlaylist(savePath, q)) {
		showToast("Saved playlist: " + name + (stationsLeftOut > 0 ? " (the internet stations were left out)" : ""));
		if (!g_lib.stack.empty() && g_lib.stack.back().kind == PG_PLAYLISTS) g_lib.stack.back() = makePlaylistsView(g_lib.stack.back().network, g_lib.stack.back().driveId); // show it
		libUpdatePlaylistCount();
	}
	else {
		showToast("Could not save the playlist");
	}
}

void libDeletePlaylist(const std::string& path, const std::string& name) {
	if (!library::deletePlaylist(path)) { showToast("Could not delete the playlist"); return; }
	if (g_lib.stack.size() > 1) g_lib.stack.pop_back(); // leave the deleted playlist's page
	if (g_lib.stack.size() > 1 && g_lib.stack.back().kind == PG_PLAYLISTS) {
		const int oldSel = g_lib.stack.back().sel;
		View nv = makePlaylistsView(g_lib.stack.back().network, g_lib.stack.back().driveId);
		nv.sel = std::min(std::max(oldSel, 0), (int)nv.rows.size() - 1);
		g_lib.stack.back() = std::move(nv);
		ensureVisible(g_lib.stack.back());
		g_lib.stack.back().scrollDisp = g_lib.stack.back().scroll;
	}
	libUpdatePlaylistCount();
	showToast("Deleted playlist: " + name);
}

// ---- network browser (an SMB share): the folder is listed in the background and the page fills in when it arrives
std::string netJoin(const std::string& dir, const std::string& name) { return dir.empty() ? name : dir + "/" + name; }

// ---- Shaders page: every shader that can play right now; A stars / unstars one, X shows it
std::string shaderLabel(const std::string& path) {
	std::string n = player::baseName(path);
	const size_t dot = n.find_last_of('.');
	return dot == std::string::npos || dot == 0 ? n : n.substr(0, dot);
}

std::string shaderFolder(const std::string& path) { // the folder it is in (Docked, ...), "" for the top folder
	const size_t slash = path.find_last_of('/');
	if (slash == std::string::npos) return "";
	const std::string folder = player::baseName(path.substr(0, slash));
	const std::string low = lowerStr(folder);
	return (low == "shaders" || low == "test") ? std::string() : folder;
}

View makeShadersView() {
	View v;
	v.kind = PG_SHADERS;
	v.title = "Shaders";
	const int n = g_shList ? (int)g_shList->size() : 0;
	v.subtitle = std::to_string(n) + " available now  -  A: favourite on/off   L3: set as current   X: show it";
	v.rows.push_back({ R_BACK, "Back", "", "" });
	for (int i = 0; i < n; i++) {
		const std::string& p = (*g_shList)[i];
		v.rows.push_back({ R_SHADER, shaderLabel(p), p, shaderFolder(p), i });
	}
	v.empty = (n == 0);
	v.emptyMsg = "No shaders found";
	v.sel = (g_shCur && n > 0 && *g_shCur >= 0 && *g_shCur < n) ? *g_shCur + 1 : 0; // starts on the one that is showing
	ensureVisible(v);
	v.scrollDisp = v.scroll;
	return v;
}

// ---- USB drives (docked): the library mounts them as "ums0:" etc., and the folder browser handles them like any folder
std::string usbSummary() {
	if (!usbdrive::available()) return "not available";
	const std::vector<usbdrive::Drive> d = usbdrive::drives();
	if (d.empty()) return "not connected";
	return d.size() == 1 ? d[0].name : std::to_string(d.size()) + " drives";
}

std::string capacityText(uint64_t bytes) {
	char buf[32];
	const double gb = (double)bytes / (1000.0 * 1000.0 * 1000.0);
	if (gb >= 1000.0) snprintf(buf, sizeof(buf), "%.1f TB", gb / 1000.0);
	else snprintf(buf, sizeof(buf), "%.0f GB", gb);
	return buf;
}

View makeUsbView() {
	View v;
	v.kind = PG_USB;
	v.title = "USB drive";
	v.subtitle = "Connected to the dock";
	v.usbStamp = usbdrive::changeCounter();
	v.rows.push_back({ R_BACK, "Back", "", "" });
	const std::vector<usbdrive::Drive> drives = usbdrive::drives();
	for (const usbdrive::Drive& d : drives) {
		v.rows.push_back({ R_USBDRIVE, d.name, d.mount + "/", d.fsType + "   " + capacityText(d.capacity) });
		v.rows.push_back({ R_USBSCAN, "Scan " + d.name + " into the database", d.mount, usbscan::running() ? "scanning... (select to stop)" : "select to start" });
		v.rows.push_back({ R_USBEJECT, "Safely remove " + d.name, d.mount, "" });
	}
	v.empty = drives.empty();
	v.emptyMsg = usbdrive::available()
		? "No USB drive found. Connect one to the dock and wait a few seconds."
		: "USB drives are not available (" + usbdrive::lastError() + ")";
	v.sel = drives.empty() ? 0 : 1;
	return v;
}

// ---- Search: songs, albums and artists from the library (tags read by the scan), typed with the Switch keyboard
static const char* const kLatinFold[192] = {
	"a", "a", "a", "a", "a", "a", "ae", "c",
	"e", "e", "e", "e", "i", "i", "i", "i",
	"d", "n", "o", "o", "o", "o", "o", "x",
	"o", "u", "u", "u", "u", "y", "th", "ss",
	"a", "a", "a", "a", "a", "a", "ae", "c",
	"e", "e", "e", "e", "i", "i", "i", "i",
	"d", "n", "o", "o", "o", "o", "o", " ",
	"o", "u", "u", "u", "u", "y", "th", "y",
	"a", "a", "a", "a", "a", "a", "c", "c",
	"c", "c", "c", "c", "c", "c", "d", "d",
	"d", "d", "e", "e", "e", "e", "e", "e",
	"e", "e", "e", "e", "g", "g", "g", "g",
	"g", "g", "g", "g", "h", "h", "h", "h",
	"i", "i", "i", "i", "i", "i", "i", "i",
	"i", "i", "ij", "ij", "j", "j", "k", "k",
	"k", "l", "l", "l", "l", "l", "l", "ŀ",
	"ŀ", "l", "l", "n", "n", "n", "n", "n",
	"n", "n", "n", "n", "o", "o", "o", "o",
	"o", "o", "oe", "oe", "r", "r", "r", "r",
	"r", "r", "s", "s", "s", "s", "s", "s",
	"s", "s", "t", "t", "t", "t", "t", "t",
	"u", "u", "u", "u", "u", "u", "u", "u",
	"u", "u", "u", "u", "w", "w", "y", "y",
	"y", "z", "z", "z", "z", "z", "z", "s"
};

// lower case, and accented Latin letters become plain ones ("Beyoncé" -> "beyonce")
std::string foldText(const std::string& in) {
	std::string out;
	out.reserve(in.size());
	for (size_t i = 0; i < in.size();) {
		const unsigned char c = (unsigned char)in[i];
		uint32_t cp = c;
		size_t len = 1;
		if (c >= 0xF0 && i + 3 < in.size()) { cp = ((c & 0x07u) << 18) | (((unsigned char)in[i + 1] & 0x3Fu) << 12) | (((unsigned char)in[i + 2] & 0x3Fu) << 6) | ((unsigned char)in[i + 3] & 0x3Fu); len = 4; }
		else if (c >= 0xE0 && i + 2 < in.size()) { cp = ((c & 0x0Fu) << 12) | (((unsigned char)in[i + 1] & 0x3Fu) << 6) | ((unsigned char)in[i + 2] & 0x3Fu); len = 3; }
		else if (c >= 0xC0 && i + 1 < in.size()) { cp = ((c & 0x1Fu) << 6) | ((unsigned char)in[i + 1] & 0x3Fu); len = 2; }

		if (cp < 0x80) out += (char)tolower((int)cp);
		else if (cp >= 0xC0 && cp < 0xC0 + 192) out += kLatinFold[cp - 0xC0];
		else if (cp >= 0x410 && cp <= 0x42F) { cp += 0x20; out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); } // Cyrillic capitals
		else if (cp >= 0x400 && cp <= 0x40F) { cp += 0x50; out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
		else out.append(in, i, len);
		i += len;
	}
	return out;
}

// The tags of every track, folded once per library snapshot, so a search is only substring checks
struct SearchCache {
	std::shared_ptr<const library::Snapshot> snap; // kept so a new snapshot is recognised
	std::vector<std::string> title, artist, album, other, artistName, albumName;
} g_sc[4]; // the main menu library, the network library and USB drives: switching between them does not rebuild
int g_scNext = 0;

SearchCache& searchCacheFor(const std::shared_ptr<const library::Snapshot>& snap) {
	for (int k = 0; k < 4; k++) if (g_sc[k].snap == snap) return g_sc[k];
	SearchCache& c = g_sc[g_scNext];
	g_scNext = (g_scNext + 1) % 4;
	c = SearchCache();
	c.snap = snap;
	const library::Snapshot& s = *snap;
	const size_t n = s.tracks.size();
	c.title.resize(n); c.artist.resize(n); c.album.resize(n); c.other.resize(n);
	for (size_t i = 0; i < n; i++) {
		const library::Track& t = s.tracks[i];
		c.title[i] = foldText(library::displayTitle(t));
		c.artist[i] = foldText(t.artist);
		c.album[i] = foldText(library::albumDisplayName(t));
		c.other[i] = foldText(t.albumArtist + " " + t.genre + " " + t.year);
	}
	for (const library::Group& g : s.artists) c.artistName.push_back(foldText(g.name));
	for (const library::Group& g : s.albums) c.albumName.push_back(foldText(g.name + " " + g.sub));
	return c;
}

bool hasText(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

View makeSearchView(const std::string& query, std::shared_ptr<const library::Snapshot> useSnap = nullptr, const std::string& driveId = "", bool all = false) { // all: the main menu search (SD card + connected network share + connected USB drives)
	const bool network = (useSnap != nullptr); // searching the network library instead of the SD card
	View v;
	v.kind = PG_SEARCH;
	v.title = (!driveId.empty() ? usblib::label(driveId) + " search: " : (network && !all) ? "Network search: " : "Search: ") + query;
	v.snap = network ? useSnap : alllib::snapshot(); // (the main menu: SD card + whatever is connected)
	v.network = network && driveId.empty() && !all;
	v.driveId = driveId;
	const library::Snapshot& s = *v.snap;
	SearchCache& sc = searchCacheFor(v.snap);

	std::vector<std::string> words; // every word has to be found (anywhere, any order)
	{
		const std::string q = foldText(query);
		size_t p = 0;
		while (p < q.size()) {
			while (p < q.size() && q[p] == ' ') p++;
			size_t e = q.find(' ', p);
			if (e == std::string::npos) e = q.size();
			if (e > p) words.push_back(q.substr(p, e - p));
			p = e;
		}
	}

	const size_t MAX_SONGS = 1000, MAX_GROUPS = 100;
	std::vector<std::pair<int, int>> songs; // (score, track index): a title match ranks above an artist match, then album...
	for (size_t i = 0; i < s.tracks.size() && !words.empty(); i++) {
		int score = 0;
		bool all = true;
		for (const std::string& w : words) {
			if (hasText(sc.title[i], w)) continue;
			if (hasText(sc.artist[i], w)) { score += 1; continue; }
			if (hasText(sc.album[i], w)) { score += 2; continue; }
			if (hasText(sc.other[i], w)) { score += 3; continue; }
			all = false;
			break;
		}
		if (all) songs.push_back({ score, (int)i });
	}
	std::stable_sort(songs.begin(), songs.end(), [](const std::pair<int, int>& a, const std::pair<int, int>& b) { return a.first < b.first; });
	const size_t songTotal = songs.size();
	if (songs.size() > MAX_SONGS) songs.resize(MAX_SONGS);

	std::vector<library::Group> artistHits, albumHits;
	for (size_t i = 0; i < s.artists.size() && artistHits.size() < MAX_GROUPS && !words.empty(); i++) {
		bool all = true;
		for (const std::string& w : words) if (!hasText(sc.artistName[i], w)) { all = false; break; }
		if (all) artistHits.push_back(s.artists[i]);
	}
	for (size_t i = 0; i < s.albums.size() && albumHits.size() < MAX_GROUPS && !words.empty(); i++) {
		bool all = true;
		for (const std::string& w : words) if (!hasText(sc.albumName[i], w)) { all = false; break; }
		if (all) albumHits.push_back(s.albums[i]);
	}

	// artists and albums go in v.groups (R_ARTIST / R_ALBUM rows point into it, exactly as on the Artists and Albums pages)
	v.groups = artistHits;
	v.groups.insert(v.groups.end(), albumHits.begin(), albumHits.end());

	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_SEARCHAGAIN, "Search again", "", "" });
	for (size_t i = 0; i < artistHits.size(); i++)
		v.rows.push_back({ R_ARTIST, artistHits[i].name, "", plural(artistHits[i].tracks.size(), "track", "tracks"), (int)i });
	for (size_t i = 0; i < albumHits.size(); i++)
		v.rows.push_back({ R_ALBUM, albumHits[i].name, "", albumHits[i].sub, (int)(artistHits.size() + i) });
	if (songs.size() > 1) {
		v.rows.push_back({ R_PLAYALL, "Play all " + std::to_string(songs.size()) + " songs", "", "" });
		v.rows.push_back({ R_QUEUEALL, "Add all " + std::to_string(songs.size()) + " songs to the queue", "", "" });
	}
	for (size_t k = 0; k < songs.size(); k++) {
		const library::Track& t = s.tracks[songs[k].second];
		const std::string who = t.artist.empty() ? t.albumArtist : t.artist;
		const std::string alb = library::albumDisplayName(t);
		v.rows.push_back({ R_TRACK, library::displayTitle(t), t.path, who.empty() ? alb : who + " - " + alb, (int)k });
		v.trackPaths.push_back(t.path);
	}

	std::string sub = plural(songTotal, "song", "songs");
	if (!artistHits.empty()) sub += "  -  " + plural(artistHits.size(), "artist", "artists");
	if (!albumHits.empty()) sub += "  -  " + plural(albumHits.size(), "album", "albums");
	if (songTotal > songs.size()) sub += "  (first " + std::to_string(songs.size()) + " shown)";
	if ((!network || all) && library::scanning()) sub += "  -  library still scanning (" + std::to_string(library::scanDone()) + " of " + std::to_string(library::scanTotal()) + ")";
	if (network && !all && driveId.empty() && smblib::loading()) sub += "  -  network library still loading";
	v.subtitle = sub;
	v.empty = songs.empty() && artistHits.empty() && albumHits.empty();
	v.emptyMsg = ((!network || all) && library::scanning()) ? "Nothing found yet - the library is still being built" : "Nothing found";
	v.sel = v.empty ? 1 : 2; // on the first result
	return v;
}

// Asks for the text and shows the results. again = replace the results page we are on instead of opening a new one.
void libSearch(bool again, std::shared_ptr<const library::Snapshot> network = nullptr, const std::string& driveId = "", bool all = false) {
	const bool net = (network != nullptr); // a library other than the default one (the network library, a USB drive, or "all")
	const std::shared_ptr<const library::Snapshot> snap = net ? network : alllib::snapshot();
	if (!snap || snap->tracks.empty()) {
		if (!driveId.empty()) showToast("No songs from this drive are in the database yet - scan it first (USB drive page)");
		else if (all) showToast(library::scanning() ? "The library is still being built - try again in a moment" : "The library is empty - scan your music first");
		else if (net) showToast(smblib::loading() ? "The network library is still loading - try again in a moment" : "The network library is empty - scan the share first (Network settings)");
		else showToast(library::scanning() ? "The library is still being built - try again in a moment" : "The library is empty - scan your music first");
		return;
	}
	std::string text;
	const NameResult nr = askText("Search", "A song, an artist or an album", g_lastSearch, 60, false, text);
	if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); return; }
	if (nr == NAME_CANCELLED) return;
	if (text.empty()) { showToast("Type something to search for"); return; }
	g_lastSearch = text;
	View sv = makeSearchView(text, snap, driveId, all);
	if (again && !g_lib.stack.empty() && g_lib.stack.back().kind == PG_SEARCH) g_lib.stack.back() = std::move(sv);
	else libPush(std::move(sv));
	if (!g_lib.stack.empty()) g_lib.stack[0].dirty = true; // the menu row shows the last search
}

// ---- network settings: server, share and login are typed with the Switch keyboard (they are saved in smb.ini)
View makeNetSettingsView() {
	View v;
	v.kind = PG_NETSETTINGS;
	v.title = "Network settings";
	v.subtitle = "A shared folder on your network (SMB2 / SMB3)";
	const smbnet::Config c = smbnet::getConfig();
	auto val = [](const std::string& t, const char* none) { return t.empty() ? std::string(none) : t; };
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_NETFIELD, "Server address", "", val(c.server, "(not set)"), 0 });
	v.rows.push_back({ R_NETFIELD, "Share name", "", val(c.share, "(not set)"), 1 });
	v.rows.push_back({ R_NETFIELD, "User name", "", val(c.user, "(guest)"), 2 });
	v.rows.push_back({ R_NETFIELD, "Password", "", c.password.empty() ? std::string("(none)") : std::string(std::min<size_t>(c.password.size(), 10), '*'), 3 });
	v.rows.push_back({ R_NETFIELD, "Domain", "", val(c.domain, "(none)"), 4 });
	v.rows.push_back({ R_NETFIELD, "Start folder", "", val(c.folder, "(top of the share)"), 5 });
	v.rows.push_back({ R_NETKEEP, "Keep downloaded songs on exit", "", smbnet::keepCache() ? "yes" : "no" });
	v.rows.push_back({ R_NETSCAN, "Scan the share into the database", "", smbscan::running() ? "scanning... (select to stop)" : "select to start" });
	v.rows.push_back({ R_NETCONNECT, "Connect", "", "" });
	v.sel = (c.server.empty() || c.share.empty()) ? 1 : (int)v.rows.size() - 1;
	return v;
}

void libEditNetField(int field) {
	smbnet::Config c = smbnet::getConfig();
	std::string* target = nullptr;
	const char* header = "";
	const char* guide = "";
	int maxLen = 64;
	bool pw = false;
	switch (field) {
	case 0: target = &c.server; header = "Server address"; guide = "For example 192.168.0.1 (the router, NAS or PC)"; break;
	case 1: target = &c.share; header = "Share name"; guide = "The name of the shared folder or drive"; break;
	case 2: target = &c.user; header = "User name"; guide = "Leave empty to connect as a guest (a single space clears it)"; break;
	case 3: target = &c.password; header = "Password"; guide = "Leave empty if there is none (a single space clears it)"; pw = true; break;
	case 4: target = &c.domain; header = "Domain (optional)"; guide = "Only needed for some Windows domains"; break;
	case 5: target = &c.folder; header = "Start folder (optional)"; guide = "A folder inside the share, for example Music"; maxLen = 120; break;
	default: return;
	}
	std::string out;
	const NameResult nr = askText(header, guide, pw ? std::string() : *target, maxLen, pw, out);
	if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); return; }
	if (nr == NAME_CANCELLED) return;
	if (field == 0) { // "smb://server/share" or "\\server\share" typed in one go: split it
		std::string t = out;
		const char* prefixes[] = { "smb://", "SMB://", "\\\\", "//" };
		for (const char* pre : prefixes) if (t.compare(0, strlen(pre), pre) == 0) { t.erase(0, strlen(pre)); break; }
		const size_t sep = t.find_first_of("/\\");
		if (sep != std::string::npos) {
			const std::string rest = t.substr(sep + 1);
			t = t.substr(0, sep);
			const size_t sep2 = rest.find_first_of("/\\");
			if (!rest.empty() && c.share.empty()) c.share = rest.substr(0, sep2);
		}
		out = t;
	}
	*target = out;
	smbnet::saveConfig(c);

	View& cv = cur();
	if (cv.kind == PG_NETSETTINGS) { // redraw the page with the new value, keeping the selection
		const int sel = cv.sel;
		const float sc = cv.scroll;
		cv = makeNetSettingsView();
		cv.sel = sel;
		cv.scroll = sc;
		clampScroll(cv);
		cv.scrollDisp = cv.scroll;
	}
	showToast(pw ? "Password saved" : "Saved");
}

void settingsChanged(); // defined with the Settings page below

// ---- FTP settings: port, user name and password are typed with the Switch keyboard (saved in ftp_config.txt)
View makeFtpSettingsView() {
	View v;
	v.kind = PG_FTPSETTINGS;
	v.title = "FTP settings";
	v.subtitle = ftp_is_running() ? "The server is running: a new port is used after you stop and start it (Minus)" : "Used when you start the FTP server with the Minus button";
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_FTPFIELD, "Port", "", std::to_string(ftp_get_port()), 0 });
	v.rows.push_back({ R_FTPFIELD, "User name", "", ftp_get_username(), 1 });
	v.rows.push_back({ R_FTPFIELD, "Password", "", std::string(std::min<size_t>(strlen(ftp_get_password()), 10), '*'), 2 });
	v.sel = 1;
	return v;
}

void libEditFtpField(int field) {
	const char* header = "";
	const char* guide = "";
	std::string initial;
	int maxLen = 31;
	bool pw = false;
	switch (field) {
	case 0: header = "FTP port"; guide = "A number from 1 to 65535 (default 5000)"; initial = std::to_string(ftp_get_port()); maxLen = 5; break;
	case 1: header = "FTP user name"; guide = "No spaces (default: switch)"; initial = ftp_get_username(); break;
	case 2: header = "FTP password"; guide = "No spaces (default: ftp123)"; pw = true; break;
	default: return;
	}
	std::string out;
	const NameResult nr = askText(header, guide, initial, maxLen, pw, out);
	if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); return; }
	if (nr == NAME_CANCELLED) return;

	bool ok = false;
	if (field == 0) {
		bool digits = !out.empty();
		for (char ch : out) if (ch < '0' || ch > '9') digits = false;
		ok = digits && ftp_set_port(atoi(out.c_str()));
		if (!ok) { showToast("The port must be a number from 1 to 65535"); return; }
	}
	else if (field == 1) {
		ok = ftp_set_username(out.c_str());
		if (!ok) { showToast("The user name can't be empty or contain spaces (max 31 characters)"); return; }
	}
	else {
		ok = ftp_set_password(out.c_str());
		if (!ok) { showToast("The password can't be empty or contain spaces (max 31 characters)"); return; }
	}

	View& cv = cur();
	if (cv.kind == PG_FTPSETTINGS) { // redraw the page with the new value, keeping the selection
		const int sel = cv.sel;
		const float sc = cv.scroll;
		cv = makeFtpSettingsView();
		cv.sel = sel;
		cv.scroll = sc;
		clampScroll(cv);
		cv.scrollDisp = cv.scroll;
	}
	settingsChanged(); // the Settings page shows the user name and port in its FTP row
	if (field == 0 && ftp_is_running()) showToast("Saved. The new port is used after the FTP server is restarted (Minus twice)");
	else showToast(pw ? "Password saved" : "Saved");
}

View makeNetworkView(const std::string& dir) {
	View v;
	v.kind = PG_NETWORK;
	v.netPath = dir;
	const size_t slash = dir.find_last_of('/');
	v.title = dir.empty() ? "Network" : (slash == std::string::npos ? dir : dir.substr(slash + 1));
	v.subtitle = smbnet::label() + (dir.empty() ? std::string() : "/" + dir);
	v.rows.push_back({ R_BACK, "Back", "", "" });
	if (dir == smbnet::startFolder()) v.rows.push_back({ R_NETSETTINGS, "Network settings", "", "" }); // only on the top page
	v.empty = true;
	v.emptyMsg = "Loading...";
	return v;
}

void libOpenNetwork() {
	smbnet::loadSettings(); // reads smb.ini (a missing file is created)
	if (!smbnet::configured()) { // nothing to connect to yet: set it up first
		libPush(makeNetSettingsView());
		showToast("Enter the server address and the share name, then choose Connect");
		return;
	}
	const std::string dir = smbnet::startFolder();
	libPush(makeNetworkView(dir));
	smbnet::requestList(dir);
}

// "Connect" on the settings page: use the saved details and (re)load the share
void libNetConnect() {
	smbnet::reload(); // reads smb.ini again
	if (!smbnet::configured()) { showToast("The server address and the share name are needed"); return; }
	if (g_lib.stack.size() > 1) g_lib.stack.pop_back(); // leave the settings page
	const std::string dir = smbnet::startFolder();
	if (!g_lib.stack.empty() && g_lib.stack.back().kind == PG_NETWORK) { // it was opened from the browser: reload that page
		g_lib.stack.back() = makeNetworkView(dir);
		smbnet::requestList(dir);
	}
	else {
		libOpenNetwork();
	}
}

std::string sizeText(uint64_t bytes) {
	char buf[32];
	if (bytes >= 1024ull * 1024ull) snprintf(buf, sizeof(buf), "%.1f MB", (double)bytes / (1024.0 * 1024.0));
	else snprintf(buf, sizeof(buf), "%u KB", (unsigned)(bytes / 1024ull));
	return buf;
}

// a folder listing arrived: fill the page that asked for it
void netApplyList(const std::string& dir, bool ok, std::vector<smbnet::Entry>& entries, const std::string& err) {
	View* v = nullptr;
	for (size_t i = g_lib.stack.size(); i-- > 0;)
		if (g_lib.stack[i].kind == PG_NETWORK && g_lib.stack[i].netPath == dir) { v = &g_lib.stack[i]; break; }
	if (!v) return; // the page is gone (the user went back)

	const size_t fixedRows = (dir == smbnet::startFolder()) ? 2 : 1; // Back (+ Network settings on the top page)
	v->rows.resize(std::min(v->rows.size(), fixedRows));
	v->trackPaths.clear();
	if (!ok) {
		v->empty = true;
		v->emptyMsg = err.empty() ? "Could not read this folder" : err;
		return;
	}
	std::vector<smbnet::Entry> dirs, files;
	for (const smbnet::Entry& e : entries) {
		if (e.isDir) dirs.push_back(e);
		else if (player::isMusicFile(e.name)) files.push_back(e);
	}
	auto byName = [](const smbnet::Entry& a, const smbnet::Entry& b) { return lowerStr(a.name) < lowerStr(b.name); };
	std::sort(dirs.begin(), dirs.end(), byName);
	std::sort(files.begin(), files.end(), byName);

	if (!files.empty()) {
		v->rows.push_back({ R_PLAYALL, "Play all songs in this folder", "", "" });
		v->rows.push_back({ R_QUEUEALL, "Add to queue", "", "" });
	}
	for (const smbnet::Entry& e : dirs) v->rows.push_back({ R_NETDIR, e.name, "", "" });
	for (size_t i = 0; i < files.size(); i++) {
		const std::string remote = "smb://" + netJoin(dir, files[i].name);
		const size_t dot = files[i].name.find_last_of('.');
		const std::string label = dot == std::string::npos ? files[i].name : files[i].name.substr(0, dot);
		v->rows.push_back({ R_TRACK, label, remote, sizeText(files[i].size), (int)i });
		v->trackPaths.push_back(remote);
	}
	v->empty = v->rows.size() <= fixedRows;
	v->emptyMsg = "No folders or songs here";
	v->sel = v->rows.size() > fixedRows ? (int)fixedRows : 0;
	clampScroll(*v);
	v->scroll = 0.0f;
	v->scrollDisp = 0.0f;
}

// target empty = make a new playlist ("Playlist 1", "Playlist 2"...). paths is a copy on purpose: the picker page goes away here.
void libCompleteAdd(const std::string& targetPath, const std::string& targetName, std::vector<std::string> paths) {
	std::string path = targetPath, name = targetName;
	int added;
	if (path.empty()) {
		mkdir("sdmc:/switch/shaderfun", 0777);
		mkdir(library::playlistsDir().c_str(), 0777);
		std::string wanted;
		const NameResult nr = askPlaylistName("Name your new playlist", suggestPlaylistName(), wanted);
		if (nr == NAME_CANCELLED) { showToast("Cancelled - no playlist was made"); return; }
		if (nr == NAME_UNAVAILABLE) wanted = suggestPlaylistName(); // keyboard could not open: automatic name
		path = uniquePlaylistPath(wanted, name);
		added = library::savePlaylist(path, paths) ? (int)paths.size() : -1;
	}
	else {
		added = library::appendToPlaylist(path, paths);
	}
	if (added < 0) { showToast("Could not write the playlist"); return; }

	g_lib.mode = g_lib.pickReturn; // back to the page we came from
	if (g_lib.mode == M_MENU && !g_lib.stack.empty()) {
		View& u = g_lib.stack.back(); // refresh it if it shows the playlist (or the list of playlists) we just changed
		const int sel = u.sel;
		const float sc = u.scroll;
		bool rebuilt = false;
		if (u.kind == PG_PLAYLIST && u.playlistPath == path) { const std::string t = u.title; u = makePlaylistView(path, t); rebuilt = true; }
		else if (u.kind == PG_PLAYLISTS) { u = makePlaylistsView(u.network, u.driveId); rebuilt = true; }
		if (rebuilt) {
			u.sel = std::min(std::max(sel, 0), (int)u.rows.size() - 1);
			u.scroll = sc;
			ensureVisible(u);
			u.scrollDisp = u.scroll;
		}
	}
	libUpdatePlaylistCount();
	showToast(added == 0 ? "Already in " + name
		: "Added " + (added == 1 ? std::string("1 track") : std::to_string(added) + " tracks") + " to " + name);
}

void libRenamePlaylist() {
	View& v = cur();
	std::string wanted;
	const NameResult nr = askPlaylistName("Rename playlist", v.title, wanted);
	if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); return; }
	if (nr == NAME_CANCELLED || wanted == v.title) return;
	struct stat st;
	// keep the file where it is: same folder, new name
	const std::string dir = player::parentPath(v.playlistPath);
	const std::string target = dir + "/" + wanted + ".m3u";
	if (stat(target.c_str(), &st) == 0) { showToast("A playlist called \"" + wanted + "\" already exists"); return; }
	if (!library::renamePlaylist(v.playlistPath, target)) { showToast("Could not rename the playlist"); return; }
	v.title = wanted;
	v.playlistPath = target;
	if (g_lib.stack.size() >= 2) { // update the list of playlists underneath
		View& u = g_lib.stack[g_lib.stack.size() - 2];
		if (u.kind == PG_PLAYLISTS) {
			const int sel = u.sel;
			const float sc = u.scroll;
			u = makePlaylistsView(u.network, u.driveId);
			u.sel = std::min(std::max(sel, 0), (int)u.rows.size() - 1);
			u.scroll = sc;
			ensureVisible(u);
			u.scrollDisp = u.scroll;
		}
	}
	showToast("Renamed to: " + wanted);
}

// ---- Settings page: the switches that used to crowd the main menu
// "Screen off when idle": the choices (seconds, 0 = never)
const int IDLE_CHOICES[] = { 0, 30, 60, 120, 300, 600, 1800 };
std::string idleText(int secs) {
	if (secs <= 0) return "off";
	if (secs < 60) return std::to_string(secs) + " seconds";
	return std::to_string(secs / 60) + (secs == 60 ? " minute" : " minutes");
}

View makeSettingsView() {
	View v;
	v.kind = PG_SETTINGS;
	v.title = "Settings";
	v.subtitle = "Changes are saved straight away";
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_HOME_HIDENET, "Hide network library when Wi-Fi is off", "", player::configInt("hide_net_offline", 0) ? "on" : "off" });
	v.rows.push_back({ R_HOME_USBAUTO, "Scan USB drives when connected", "", usbscan::autoEnabled() ? "on" : "off" });
	v.rows.push_back({ R_HOME_ONLINELYR, "Online lyrics", "", player::configInt("online_lyrics", 0) ? "on (lrclib.net)" : "off" });
	v.rows.push_back({ R_HOME_RSMODE, "Right stick left / right", "", player::configInt("rs_queue", 0) ? "playing queue" : "lyrics" });
	v.rows.push_back({ R_HOME_EQ, "Equalizer", "", equalizer::bypass() ? std::string("off") : std::string(equalizer::presetName(equalizer::currentPreset())) });
	v.rows.push_back({ R_HOME_LOGPLAYS, "Remember what I play", "", player::configInt("log_plays", 1) ? "on" : "off" });
	v.rows.push_back({ R_HOME_RECENTN, "Songs in Recently added", "", std::to_string(recent::count()) + " songs" });
	v.rows.push_back({ R_HOME_HUDTRACK, "Show player when a new track starts", "", player::configInt("hud_on_track", 1) ? "on" : "off" });
	v.rows.push_back({ R_HOME_RESUME, "Resume on launch", "", player::configInt("resume_play", 0) ? "keeps playing" : "starts paused" });
	
	// Power
	v.rows.push_back({ R_SEPARATOR, "Power", "", "" });
	v.rows.push_back({ R_HOME_SLEEP, "Sleep timer", "", sleepLabel() });
	if (player::sleepActive()) // only relevant while a sleep timer is running
		v.rows.push_back({ R_HOME_SLEEPACT, "When the sleep timer ends", "", player::configInt("sleep_quit", 1) ? "close the app" : "pause only" });
	v.rows.push_back({ R_HOME_IDLE, "Screen black when idle", "", idleText(player::configInt("idle_secs", 0)) });
	v.rows.push_back({ R_HOME_IDLEBL, "Backlight off too (handheld)", "", player::configInt("idle_backlight", 0) ? "on" : "off" });
	
	// Servers
	v.rows.push_back({ R_SEPARATOR, "Server", "", "" });
	v.rows.push_back({ R_FTPSETTINGS, "FTP server", "", std::string(ftp_get_username()) + " @ port " + std::to_string(ftp_get_port()) });
	v.rows.push_back({ R_HOME_REMOTEON, "Web remote", "", remote::status() });
	v.rows.push_back({ R_HOME_REMOTEPORT, "Web remote port", "", std::to_string(remote::port()) });
	if (remote::enabled()) v.rows.push_back({ R_HOME_REMOTEQR, "Web remote QR code", "", remote::address().empty() ? std::string("server not running") : std::string("scan with your phone") });
	
	// Shaders
	v.rows.push_back({ R_SEPARATOR, "Shaders", "", "" });
	v.rows.push_back({ R_HOME_DOCKRES, "Resolution when docked", "", player::configInt("docked_1080", 0) ? "1080p" : "720p" });
	v.rows.push_back({ R_HOME_AUTO, "Auto-change Shader", "", autoLabel() });
	v.rows.push_back({ R_HOME_SHADERS, "Shader list", "", std::to_string(shaderpick::favouriteCount()) + (shaderpick::favouriteCount() == 1 ? " favourite" : " favourites") });
	v.rows.push_back({ R_HOME_SHSCOPE, "Shader list select", "", shaderpick::scope() == shaderpick::SCOPE_FAVOURITES ? "favourites only" : "all shaders" });
	v.rows.push_back({ R_HOME_SHORDER, "Shader order", "", shaderpick::order() == shaderpick::ORDER_RANDOM ? "random" : "in order" });
	v.rows.push_back({ R_HOME_SHTOAST, "Show shader name when it changes", "", player::configInt("shader_toast", 1) ? "on" : "off" });
	v.rows.push_back({ R_HOME_SHFADE, "Smooth shader changes", "", player::configInt("shader_fade", 1) ? "on" : "off" });
	
	// Scrobbling
	v.rows.push_back({ R_SEPARATOR, "Scrobbling", "", "" });
	if (scrobble::serviceOn() && scrobble::earlierPlays() > 0) v.rows.push_back({ R_HOME_LBALL, "Send the plays already in the history", "", plural(scrobble::earlierPlays(), "play", "plays") });
	v.rows.push_back({ R_HOME_LBON, "ListenBrainz scrobbling", "", scrobble::status() });
	v.rows.push_back({ R_HOME_LBTOKEN, "ListenBrainz token", "", scrobble::token().empty() ? std::string("not set") : scrobble::token().substr(0, 4) + "...  (set)" });
	v.rows.push_back({ R_HOME_LBNOW, "Tell what is playing now", "", player::configInt("lb_now", 1) ? "on" : "off" });
	v.rows.push_back({ R_HOME_LFMON, "Last.fm scrobbling", "", lastfm::status() });
	v.rows.push_back({ R_HOME_LFMKEY, "Last.fm API key", "", lastfm::apiKey().empty() ? std::string("not set (last.fm/api/account/create)") : lastfm::apiKey().substr(0, 4) + "...  (set)" });
	v.rows.push_back({ R_HOME_LFMSECRET, "Last.fm API secret", "", lastfm::apiSecret().empty() ? std::string("not set") : std::string("(set)") });
	v.rows.push_back({ R_HOME_LFMLOGIN, "Last.fm account", "", lastfm::signingIn() ? std::string("signing in...") : lastfm::signedIn() ? "signed in" + (lastfm::userName().empty() ? std::string() : " as " + lastfm::userName()) + "  (A: sign out)" : std::string("not signed in  (A: sign in)") });
	v.rows.push_back({ R_HOME_LFMNOW, "Tell Last.fm what is playing now", "", player::configInt("lfm_now", 1) ? "on" : "off" });
	
	// Updates
	v.rows.push_back({ R_SEPARATOR, "Updates", "", "" });
	v.rows.push_back({ R_HOME_UPDATECHK, "Check for updates (GitHub)", "", updatecheck::status() });
	if (updatecheck::installVisible()) {
		const std::string tag = updatecheck::latestVersion();
		v.rows.push_back({ R_HOME_UPDATEGET, tag.empty() ? std::string("Download and install the update") : "Download and install " + tag, "", updatecheck::installStatus() });
	}
	v.rows.push_back({ R_HOME_SHUPCHK, "Check for new shaders (GitHub)", "", shaderupdate::status() });
	if (shaderupdate::installVisible()) {
		const std::string stag = shaderupdate::latestVersion();
		v.rows.push_back({ R_HOME_SHUPGET, stag.empty() ? std::string("Download and install the shaders") : "Download and install shaders " + stag, "", shaderupdate::installStatus() });
	}
	
	v.sel = 1;
	return v;
}

std::string eqGainText(int g) {
	char buf[16];
	if (g == 0) snprintf(buf, sizeof(buf), "0 dB");
	else snprintf(buf, sizeof(buf), "%+d dB", g);
	return buf;
}

std::string eqSubtitle() {
	std::string s = "D-pad: left/right   -   touch: drag a bar";
	const int cut = equalizer::levelReductionDb();
	if (cut < 0) s += "   -   level " + std::to_string(cut) + " dB (stops clipping)";
	return s;
}

// the gains are kept as one setting, "eq_gains" = ten numbers. The setting is changed on every nudge, but config.ini is
// only written 1 second after the last change (see update()), so dragging a slider does not write the file again and again,
// and the settings are on the SD card even if the app is closed in an unusual way.
float g_eqSaveDelay = 0.0f;
std::string g_eqGainsText;
void eqSaveGains() {
	std::string t;
	for (int b = 0; b < equalizer::BAND_COUNT; b++) t += std::to_string(equalizer::gain(b)) + (b + 1 < equalizer::BAND_COUNT ? "," : "");
	player::setConfigString("eq_gains", t, false);
	g_eqGainsText = t;
	g_eqSaveDelay = 1.0f;
}

// the Equalizer page is showing: update its texts in place (no rebuild, so a finger drag is not interrupted)
void eqRefreshPage() {
	if (g_lib.stack.empty() || g_lib.stack.back().kind != PG_EQUALIZER) return;
	View& v = g_lib.stack.back();
	for (Row& r : v.rows) {
		if (r.kind >= R_EQ_BAND0 && r.kind < (RowKind)(R_EQ_BAND0 + equalizer::BAND_COUNT)) r.sub = eqGainText(equalizer::gain(r.kind - R_EQ_BAND0));
		else if (r.kind == R_EQ_PRESET) r.sub = equalizer::presetName(equalizer::currentPreset());
		else if (r.kind == R_EQ_BYPASS) r.sub = equalizer::bypass() ? "off (bypassed)" : "on";
	}
	v.subtitle = eqSubtitle();
}

View makeEqView() {
	View v;
	v.kind = PG_EQUALIZER;
	v.title = "Equalizer";
	v.subtitle = eqSubtitle();
	v.rows.push_back({ R_BACK, "Back", "", "" });
	v.rows.push_back({ R_EQ_BYPASS, "Equalizer", "", equalizer::bypass() ? "off (bypassed)" : "on" });
	v.rows.push_back({ R_EQ_PRESET, "Preset", "", equalizer::presetName(equalizer::currentPreset()) });
	for (int b = 0; b < equalizer::BAND_COUNT; b++)
		v.rows.push_back({ (RowKind)(R_EQ_BAND0 + b), equalizer::bandName(b), "", eqGainText(equalizer::gain(b)), b });
	v.sel = equalizer::bypass() ? 1 : 3; // start on the on/off row while off, otherwise on the first band
	return v;
}

// a setting changed: refresh the main menu and, when it is showing, the Settings page (keeping the selection)
// a setting changed: refresh the main menu and any Settings page that is in the stack (keeping the selection)
void settingsChanged() {
	if (g_lib.stack.empty()) return;
	g_lib.stack[0].dirty = true;
	for (View& cv : g_lib.stack) {
		if (cv.kind != PG_SETTINGS) continue;
		const int sel = cv.sel;
		const float sc = cv.scroll;
		cv = makeSettingsView();
		cv.sel = std::min(std::max(sel, 0), (int)cv.rows.size() - 1);
		cv.scroll = sc;
		clampScroll(cv);
		cv.scrollDisp = cv.scroll;
	}
}

// the equalizer changed (a gain, a preset, on/off): remember it, redraw the page, and refresh the Settings row if the preset name changed
void eqAfterChange() {
	eqSaveGains();
	eqRefreshPage();
	static int lastPreset = -2;
	const int p = equalizer::currentPreset();
	if (p != lastPreset) { lastPreset = p; settingsChanged(); }
}

void eqCyclePreset(int dir) {
	int p = equalizer::currentPreset();
	if (p == equalizer::PRESET_CUSTOM) p = equalizer::PRESET_FLAT;
	else p = (p + dir + equalizer::PRESET_COUNT) % equalizer::PRESET_COUNT;
	equalizer::applyPreset(p);
	showToast(std::string("Equalizer preset: ") + equalizer::presetName(p));
	eqAfterChange();
}

// a finger on a band's slider: x -> gain (-12..+12 dB, whole dB)
void eqSetFromX(int band, float x) {
	float f = (x - EQ_TRACK_X0) / (EQ_TRACK_X1 - EQ_TRACK_X0);
	f = fminf(1.0f, fmaxf(0.0f, f));
	const int db = (int)lroundf((float)equalizer::MIN_DB + f * (float)(equalizer::MAX_DB - equalizer::MIN_DB));
	if (db != equalizer::gain(band)) { equalizer::setGain(band, db); eqAfterChange(); }
}

void lyricsAskAgain(); // defined with the lyrics code below

// ---- internet radio: what the station page does
// builds the station page again (after the list changed), keeping the cursor
void radioRefreshPage(int selectRow = -1) {
	if (g_lib.stack.empty() || g_lib.stack.back().kind != PG_RADIO) return;
	View& top = g_lib.stack.back();
	const int sel = top.sel;
	const float sc = top.scroll;
	top = makeRadioView();
	top.sel = selectRow >= 0 ? std::min(selectRow, (int)top.rows.size() - 1) : std::min(std::max(sel, 0), (int)top.rows.size() - 1);
	top.scroll = sc;
	ensureVisible(top);
	top.scrollDisp = top.scroll;
}

void radioAddStation() {
	std::string typed;
	NameResult r = askText("Station address", "An MP3 stream, or a .pls / .m3u that names one", "http://", 250, false, typed);
	if (r == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); return; }
	if (r == NAME_CANCELLED) return;
	std::string url, why;
	if (!radiostations::normalizeUrl(typed, url, why)) { showToast(why); return; }
	if (radiostations::indexOfUrl(radiolist::stations(), url) >= 0) { showToast("That station is already in the list"); return; }
	std::string name;
	r = askText("Station name", "A name for the list (empty: the address)", "", (int)radiostations::MAX_NAME, false, name);
	if (r == NAME_CANCELLED) { showToast("Cancelled - the station was not added"); return; }
	if (r == NAME_UNAVAILABLE) name.clear();
	std::string err;
	if (!radiolist::add(name, url, err)) { showToast(err); return; }
	radioRefreshPage(1 + radiolist::count()); // on the new station (the last row)
	showToast("Added: " + radiolist::nameFor(url));
}

void radioRenameStation(int idx) {
	const std::vector<radiostations::Station>& list = radiolist::stations();
	if (idx < 0 || idx >= (int)list.size()) return;
	std::string name;
	const NameResult r = askText("Rename station", "Station name", list[(size_t)idx].name, (int)radiostations::MAX_NAME, false, name);
	if (r == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); return; }
	if (r == NAME_CANCELLED) return;
	std::string err;
	if (!radiolist::rename(idx, name, err)) { showToast(err); return; }
	const std::string now = radiolist::stations()[(size_t)idx].name;
	cur().title = now; // (the options page)
	cur().builtVersion = radiolist::version();
	if (g_lib.stack.size() >= 2 && g_lib.stack[g_lib.stack.size() - 2].kind == PG_RADIO) { // and the list underneath
		View& u = g_lib.stack[g_lib.stack.size() - 2];
		const int sel = u.sel;
		const float sc = u.scroll;
		u = makeRadioView();
		u.sel = std::min(std::max(sel, 0), (int)u.rows.size() - 1);
		u.scroll = sc;
		ensureVisible(u);
		u.scrollDisp = u.scroll;
	}
	showToast("Renamed to: " + now);
}

void radioRemoveStation(int idx) {
	const std::vector<radiostations::Station>& list = radiolist::stations();
	if (idx < 0 || idx >= (int)list.size()) return;
	const std::string name = list[(size_t)idx].name;
	if (!radiolist::remove(idx)) { showToast("The list could not be saved (is the SD card write protected?)"); return; }
	libBack(false); // from the options page to the list
	radioRefreshPage();
	showToast("Removed: " + name);
}

// X on the info panel or on a queue entry that is a station: the station page, on that station
void libOpenRadioFor(const std::string& path) {
	if (!g_lib.open || g_lib.stack.empty()) { g_lib.open = true; libShowMenu(); }
	libPush(makeRadioView());
	View& v = cur();
	for (size_t i = 0; i < v.rows.size(); i++) {
		if (v.rows[i].kind == R_RADIO_STATION && v.rows[i].path == path) { v.sel = (int)i; break; }
	}
	ensureVisible(v);
	v.scrollDisp = v.scroll;
}

void libActivate(int idx) {
	View& v = cur();
	if (idx < 0 || idx >= (int)v.rows.size()) return;
	const Row row = v.rows[idx]; // copies: the views are rebuilt / pushed below
	switch (row.kind) {
	// ---- folder browser
	case R_UP: libEnter(row.path, g_lib.dir); break;
	case R_DIR: libEnter(row.path); break;
	case R_PLAYDIR:
		if (player::playFolder(g_lib.dir)) { showToast("Playing folder: " + player::baseName(g_lib.dir)); libClose(); }
		else showToast("No music files in this folder");
		break;
	case R_SETDIR:
		if (g_lib.dir == player::musicFolder()) { showToast("Already your music folder"); break; }
		player::setMusicFolder(g_lib.dir);
		library::startScan(g_lib.dir); // index the new folder in the background
		showToast("Music folder set: " + g_lib.dir);
		buildRows("");
		break;
	case R_FILE:
		if (player::playFile(row.path)) libClose();
		else showToast("Could not play that file");
		break;

	// ---- menu
	case R_BACK: libBack(false); break;
	case R_HOME_FOLDERS: libOpenFolders(); break;
	case R_HOME_ALBUMS: libPush(makeGroupList(PG_ALBUMS)); break;
	case R_HOME_ARTISTS: libPush(makeGroupList(PG_ARTISTS)); break;
	case R_HOME_GENRES: libPush(makeGroupList(PG_GENRES)); break;
	case R_HOME_PLAYLISTS: libUpdatePlaylistCount(); libPush(makePlaylistsView()); break;
	case R_HOME_NETWORK: libOpenNetwork(); break;
	case R_HOME_SMB: libPush(makeSmbHome()); break;
	case R_QUEUE_ITEM: case R_QUEUE_NOW:
		if (player::playOrderIndex(row.ref)) libClose();
		else showToast("Could not play that song");
		break;
	case R_QUEUE_LYRICS: {
		const bool show = !lyricsWantedNow();
		libClose();
		lyricsShow(show);
		break;
	}
	case R_HOME_RSMODE:
		player::setConfigInt("rs_queue", player::configInt("rs_queue", 0) ? 0 : 1);
		showToast(player::configInt("rs_queue", 0) ? "Right stick left / right now opens and closes the playing queue (lyrics: the Lyrics row on that page)" : "Right stick left / right shows and hides the lyrics");
		settingsChanged();
		break;
	case R_HOME_RECENT: libPush(makeHistoryView(false)); break;
	case R_HOME_RECENTADD: libPush(makeRecentAddedView()); break;
	case R_HOME_RECENTN: {
		const int next = recent::nextCount();
		recent::setCount(next);
		showToast("Recently added shows the newest " + std::to_string(next) + " songs");
		settingsChanged(); // the main menu row says the number too
		break;
	}
	case R_HOME_MOST: libPush(makeHistoryView(true)); break;
	case R_HIST_CLEAR:
		if (!v.confirmDelete) { // first press only asks; the second one clears it
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to clear it for good";
			showToast("Move away to cancel, or press A again to delete the whole play history");
		}
		else {
			history::clearAll();
			if (g_lib.stack.size() > 1) g_lib.stack.pop_back(); // v is gone after this
			if (!g_lib.stack.empty()) g_lib.stack[0].dirty = true;
			showToast("Play history cleared");
		}
		break;
	case R_SONG_LOVE: {
		std::string t, a, al;
		history::songDetails(row.path, t, a, al);
		if (a.empty() || t.empty()) { showToast("This song has no artist or title tag to send"); break; }
		if (!wifiConnected()) { showToast("Wi-Fi is off: Last.fm needs the internet"); break; }
		if (lastfm::love(a, t)) showToast("Sending to Last.fm...");   // the outcome is shown when Last.fm has answered
		else showToast("Could not send it: check Last.fm in Settings");
		break;
	}
	case R_SONG_PLAYNEXT:
		if (!g_lib.stack.empty() && g_lib.stack.back().kind == PG_SONGMENU) g_lib.stack.pop_back(); // v is gone after this
		showToast(player::queuePlayNext(row.ref) ? "It plays next" : "It is playing now");
		refreshQueuePage();
		break;
	case R_SONG_REMOVE:
		if (!g_lib.stack.empty() && g_lib.stack.back().kind == PG_SONGMENU) g_lib.stack.pop_back();
		player::queueRemove(row.ref);
		showToast("Removed from the queue");
		refreshQueuePage();
		break;
	case R_QUEUE_SAVE: saveQueueAsPlaylist(true); break;
	case R_QUEUE_CLEAR:
		if (!v.confirmDelete) { // first press only asks; the second one clears the queue
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to clear the queue";
			showToast("Move away to cancel, or press A again to clear the queue");
		}
		else {
			player::queueClear();
			showToast("Queue cleared (the song that is playing stays)");
			refreshQueuePage(); // v is replaced by this
		}
		break;
	case R_SONG_FOLDER: libOpenFolderOf(row.path); break;
	case R_SONG_SCAN: {
		if (row.path.compare(0, 6, "smb://") == 0) {
			if (smbscan::running() || smbscan::start()) showToast("Scanning the share in the background. A message appears when it is done");
		}
		else {
			const std::string real = usbdrive::isStablePath(row.path) ? usbdrive::resolvePath(row.path) : row.path;
			const size_t colon = real.find(':');
			if (real.empty() || colon == std::string::npos) showToast("That USB drive is not connected");
			else if (usbscan::running() || usbscan::start(real.substr(0, colon + 1))) showToast("Scanning the drive in the background. A message appears when it is done");
		}
		break;
	}
	case R_SONG_ALBUM: libGoToGroup(row.path, true); break;
	case R_SONG_ARTIST: libGoToGroup(row.path, false); break;
	case R_HOME_LBON:
		player::setConfigInt("lb_enabled", player::configInt("lb_enabled", 0) ? 0 : 1);
		if (!player::configInt("lb_enabled", 0)) showToast("Scrobbling is off. Nothing is sent");
		else if (scrobble::token().empty()) showToast("Scrobbling is on. Now enter your token (ListenBrainz token below)");
		else if (!player::configInt("log_plays", 1)) showToast("Scrobbling is on, but it needs \"Remember what I play\" to be on too");
		else showToast("Plays are sent to ListenBrainz from now on");
		scrobble::kick();
		settingsChanged();
		break;
	case R_HOME_LBTOKEN: {
		std::string out;
		const NameResult nr = askText("ListenBrainz token", "Copy it from listenbrainz.org/settings", scrobble::token(), 64, false, out);
		if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened. You can also set lb_token in config.ini"); break; }
		if (nr == NAME_CANCELLED) break;
		scrobble::setToken(out);
		showToast(scrobble::token().empty() ? "The token was cleared" : "Token saved");
		settingsChanged();
		break;
	}
	case R_HOME_LBNOW:
		player::setConfigInt("lb_now", player::configInt("lb_now", 1) ? 0 : 1);
		showToast(player::configInt("lb_now", 1) ? "ListenBrainz is also told which song is playing now" : "Only finished plays are sent");
		settingsChanged();
		break;
	case R_HOME_LFMON:
		player::setConfigInt("lfm_enabled", player::configInt("lfm_enabled", 0) ? 0 : 1);
		if (!player::configInt("lfm_enabled", 0)) showToast("Last.fm scrobbling is off. Nothing is sent");
		else if (lastfm::apiKey().empty() || lastfm::apiSecret().empty()) showToast("Last.fm scrobbling is on. Now enter your API key and secret (last.fm/api/account/create), then sign in");
		else if (!lastfm::signedIn()) showToast("Last.fm scrobbling is on. Now sign in (Last.fm account below)");
		else if (!player::configInt("log_plays", 1)) showToast("Last.fm scrobbling is on, but it needs \"Remember what I play\" to be on too");
		else showToast("Plays are sent to Last.fm from now on");
		lastfm::kick();
		settingsChanged();
		break;
	case R_HOME_LFMKEY: {
		std::string out;
		const NameResult nr = askText("Last.fm API key", "From last.fm/api/account/create (32 characters)", lastfm::apiKey(), 64, false, out);
		if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened. You can also set lfm_key in config.ini"); break; }
		if (nr == NAME_CANCELLED) break;
		lastfm::setApiKey(out);
		showToast(lastfm::apiKey().empty() ? "The API key was cleared" : "API key saved");
		settingsChanged();
		break;
	}
	case R_HOME_LFMSECRET: {
		std::string out;
		const NameResult nr = askText("Last.fm API secret", "The shared secret next to your API key (32 characters)", lastfm::apiSecret(), 64, false, out);
		if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened. You can also set lfm_secret in config.ini"); break; }
		if (nr == NAME_CANCELLED) break;
		lastfm::setApiSecret(out);
		showToast(lastfm::apiSecret().empty() ? "The API secret was cleared" : "API secret saved");
		settingsChanged();
		break;
	}
	case R_HOME_LFMLOGIN: {
		static uint32_t signOutAsked = 0;
		if (lastfm::signingIn()) { showToast("Signing in..."); break; }
		if (lastfm::signedIn()) { // a second press within a few seconds signs out
			const uint32_t t = SDL_GetTicks();
			if (signOutAsked != 0 && t - signOutAsked < 5000) {
				signOutAsked = 0;
				lastfm::signOut();
				showToast("Signed out of Last.fm. Nothing is sent until you sign in again");
				settingsChanged();
			}
			else { signOutAsked = t ? t : 1; showToast("Signed in as " + lastfm::userName() + ". Press A again to sign out"); }
			break;
		}
		if (lastfm::apiKey().empty() || lastfm::apiSecret().empty()) { showToast("Enter the Last.fm API key and secret first (last.fm/api/account/create)"); break; }
		if (!wifiConnected()) { showToast("Wi-Fi is off: signing in needs the internet"); break; }
		std::string user, pass;
		NameResult nr = askText("Last.fm user name", "Your Last.fm user name", lastfm::userName(), 64, false, user);
		if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); break; }
		if (nr == NAME_CANCELLED || user.empty()) break;
		nr = askText("Last.fm password", "Only used to sign in once. It is not saved", "", 100, true, pass);
		if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); break; }
		if (nr == NAME_CANCELLED || pass.empty()) break;
		if (lastfm::signIn(user, pass)) showToast("Signing in to Last.fm...");
		else showToast("Could not start signing in");
		pass.assign(pass.size(), '\0');
		settingsChanged();
		break;
	}
	case R_HOME_REMOTEON:
		remote::setEnabled(!remote::enabled());
		showToast(remote::enabled() ? "Web remote is on. Open the address shown here in your phone's browser (same Wi-Fi)" : "Web remote is off");
		settingsChanged();
		break;
	case R_HOME_REMOTEQR:
		openQr();
		break;
	case R_HOME_REMOTEPORT: {
		std::string out;
		const NameResult nr = askText("Web remote port", "A number from 1 to 65535 (default 8080)", std::to_string(remote::port()), 5, false, out);
		if (nr == NAME_UNAVAILABLE) { showToast("The keyboard could not be opened"); break; }
		if (nr == NAME_CANCELLED) break;
		bool digits = !out.empty();
		for (char ch : out) if (ch < '0' || ch > '9') digits = false;
		if (!digits || !remote::setPort(atoi(out.c_str()))) { showToast("The port must be a number from 1 to 65535"); break; }
		showToast("Port saved");
		settingsChanged();
		break;
	}
	case R_HOME_UPDATECHK: {
		const bool on = !updatecheck::enabled();
		updatecheck::setEnabled(on);
		showToast(on ? "Update check on: when the app runs it asks GitHub whether a newer release exists (nothing else is sent)"
		             : "Update check off");
		settingsChanged();
		break;
	}
	case R_HOME_UPDATEGET: {
		if (updatecheck::installBusy()) { showToast("The update is being downloaded, please wait"); break; }
		if (updatecheck::installReady()) { showToast("The update is ready: the app is closing"); break; }
		if (!v.confirmDelete) { // first press only asks
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to install " + updatecheck::latestVersion();
			showToast(updatecheck::relaunchEnabled()
				? "ShaderFun downloads the update, closes and starts again. Your settings, music and library are kept. Press A again to begin, or move away to cancel"
				: "ShaderFun downloads the update and closes to install it: start it again afterwards. Your settings, music and library are kept. Press A again to begin, or move away to cancel");
			break;
		}
		v.confirmDelete = false;
		std::string err;
		showToast(updatecheck::startInstall(err) ? std::string("Downloading the update...") : err);
		settingsChanged();
		break;
	}
	case R_HOME_SHUPCHK: {
		const bool on = !shaderupdate::enabled();
		shaderupdate::setEnabled(on);
		showToast(on ? "Shader update check on: when the app runs it asks GitHub whether new shaders, images or models exist (nothing else is sent)"
		             : "Shader update check off");
		settingsChanged();
		break;
	}
	case R_HOME_SHUPGET: {
		if (shaderupdate::installBusy()) { showToast("The shaders are being installed, please wait"); break; }
		if (!v.confirmDelete) { // first press only asks
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to install shaders " + shaderupdate::latestVersion();
			showToast("ShaderFun downloads the new shaders, images and models into switch/shaderfun and keeps running (files with the same name are replaced). Press A again to begin, or move away to cancel");
			break;
		}
		v.confirmDelete = false;
		std::string err;
		showToast(shaderupdate::startInstall(err) ? std::string("Downloading the shaders...") : err);
		settingsChanged();
		break;
	}
	case R_HOME_LFMNOW:
		player::setConfigInt("lfm_now", player::configInt("lfm_now", 1) ? 0 : 1);
		showToast(player::configInt("lfm_now", 1) ? "Last.fm is also told which song is playing now" : "Only finished plays are sent to Last.fm");
		settingsChanged();
		break;
	case R_HOME_LBALL:
		if (!v.confirmDelete) { // first press only asks
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to send them";
			showToast("This sends every play logged before scrobbling was on. Move away to cancel, or press A again");
		}
		else {
			scrobble::sendEarlier();
			showToast("The earlier plays will be sent in the background");
			settingsChanged();
		}
		break;
	case R_HOME_IDLE: {
		const int cur = player::configInt("idle_secs", 0);
		int next = IDLE_CHOICES[0];
		for (size_t i = 0; i < sizeof(IDLE_CHOICES) / sizeof(IDLE_CHOICES[0]); i++) if (IDLE_CHOICES[i] == cur) { next = IDLE_CHOICES[(i + 1) % (sizeof(IDLE_CHOICES) / sizeof(IDLE_CHOICES[0]))]; break; }
		player::setConfigInt("idle_secs", next);
		showToast(next > 0 ? "The screen goes black after " + idleText(next) + " without a button or touch. Any button or touch brings it back" : "The screen stays on");
		settingsChanged();
		break;
	}
	case R_HOME_IDLEBL:
		player::setConfigInt("idle_backlight", player::configInt("idle_backlight", 0) ? 0 : 1);
		showToast(player::configInt("idle_backlight", 0) ? "Handheld: the backlight goes off with the black screen (saves the most battery)" : "The screen only goes black (the backlight stays on)");
		settingsChanged();
		break;
	case R_HOME_DOCKRES:
		player::setConfigInt("docked_1080", player::configInt("docked_1080", 0) ? 0 : 1);
		showToast(player::configInt("docked_1080", 0) ? "Docked: shaders are drawn at 1080p (when the app was started docked). Shaders in a \"lowres\" folder at half of that, in a \"720p\" folder always at 720p" : "Docked: shaders are drawn at 720p. Shaders in a \"lowres\" folder at half of that");
		settingsChanged();
		break;
	case R_HOME_LOGPLAYS:
		player::setConfigInt("log_plays", player::configInt("log_plays", 1) ? 0 : 1);
		showToast(player::configInt("log_plays", 1) ? "Plays are logged (Recently played, Most played)" : "Plays are not logged (what is already logged is kept)");
		settingsChanged();
		break;
	case R_HOME_USBLIB: libPush(makeUsbLibsView()); break;
	case R_USBLIB_DRIVE: libPush(makeUsbHome(row.path)); break;
	case R_USB_SEARCH: { const std::string id = v.driveId; libSearch(false, usblib::snapshot(id), id); break; }
	case R_USB_ALBUMS: { const std::string id = v.driveId; View nv = makeGroupList(PG_ALBUMS, usblib::snapshot(id)); nv.title = usblib::label(id) + " albums"; nv.driveId = id; libPush(std::move(nv)); break; }
	case R_USB_ARTISTS: { const std::string id = v.driveId; View nv = makeGroupList(PG_ARTISTS, usblib::snapshot(id)); nv.title = usblib::label(id) + " artists"; nv.driveId = id; libPush(std::move(nv)); break; }
	case R_USB_GENRES: { const std::string id = v.driveId; View nv = makeGroupList(PG_GENRES, usblib::snapshot(id)); nv.title = usblib::label(id) + " genres"; nv.driveId = id; libPush(std::move(nv)); break; }
	case R_USB_ALL: { const std::string id = v.driveId; View nv = makeAllSongs(usblib::snapshot(id)); nv.title = usblib::label(id) + " songs"; nv.driveId = id; libPush(std::move(nv)); break; }
	case R_USB_PLAYLISTS: libPush(makePlaylistsView(false, v.driveId)); break;
	case R_USB_FORGET:
		if (!v.confirmDelete) { // first press only asks; the second one removes it
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to forget this drive";
			showToast("Move away to cancel, or press A again to remove it from the database");
		}
		else {
			const std::string id = v.driveId;
			const std::string name = usblib::label(id);
			usblib::forgetDrive(id);
			if (g_lib.stack.size() > 1) g_lib.stack.pop_back(); // v is gone after this
			if (!g_lib.stack.empty() && g_lib.stack.back().kind == PG_USBLIBS) { // the list of drives without it
				View& lv = g_lib.stack.back();
				lv = makeUsbLibsView();
				clampScroll(lv);
				lv.scrollDisp = lv.scroll;
			}
			if (!g_lib.stack.empty()) g_lib.stack[0].dirty = true;
			showToast("Forgot " + name + " (scan it again to bring it back)");
		}
		break;
	case R_SMB_SEARCH: libSearch(false, smblib::snapshot()); break;
	case R_SMB_PLAYLISTS: libPush(makePlaylistsView(true)); break;
	case R_SMB_ALBUMS: { View nv = makeGroupList(PG_ALBUMS, smblib::snapshot()); nv.title = "Network albums"; libPush(std::move(nv)); break; }
	case R_SMB_ARTISTS: { View nv = makeGroupList(PG_ARTISTS, smblib::snapshot()); nv.title = "Network artists"; libPush(std::move(nv)); break; }
	case R_SMB_GENRES: { View nv = makeGroupList(PG_GENRES, smblib::snapshot()); nv.title = "Network genres"; libPush(std::move(nv)); break; }
	case R_SMB_ALL: { View nv = makeAllSongs(smblib::snapshot()); nv.title = "Network songs"; libPush(std::move(nv)); break; }
	case R_HOME_SEARCH: libSearch(false, alllib::snapshot(), "", true); break;
	case R_HOME_HIDENET:
		player::setConfigInt("hide_net_offline", player::configInt("hide_net_offline", 0) ? 0 : 1);
		showToast(player::configInt("hide_net_offline", 0) ? "The network library is hidden while Wi-Fi is off" : "The network library stays in the menu when Wi-Fi is off (browse only)");
		settingsChanged();
		if (!g_lib.stack.empty()) g_lib.stack[0].dirty = true; // the menu row appears / disappears
		break;
	case R_HOME_USBAUTO:
		usbscan::setAutoEnabled(!usbscan::autoEnabled());
		showToast(usbscan::autoEnabled()
			? "A USB drive you have scanned before is scanned again when it is connected, to find new music. It waits while a song plays from that drive"
			: "USB drives are only scanned when you start it from the menu");
		settingsChanged();
		break;
	case R_HOME_HUDTRACK:
		player::setConfigInt("hud_on_track", player::configInt("hud_on_track", 1) ? 0 : 1);
		showToast(player::configInt("hud_on_track", 1) ? "The player is shown when the next track starts" : "The player stays hidden when the next track starts (pressing a button still shows it)");
		settingsChanged();
		break;
	case R_HOME_SHFADE:
		player::setConfigInt("shader_fade", player::configInt("shader_fade", 1) ? 0 : 1);
		showToast(player::configInt("shader_fade", 1) ? "The next and previous shaders are prepared early (L/R are quicker) and automatic changes fade in" : "Shaders load only when they are needed again");
		settingsChanged();
		break;
	case R_HOME_SHTOAST:
		player::setConfigInt("shader_toast", player::configInt("shader_toast", 1) ? 0 : 1);
		showToast(player::configInt("shader_toast", 1) ? "The shader name is shown when it changes" : "The shader name is no longer shown");
		settingsChanged();
		break;
	case R_HOME_SETTINGS: libPush(makeSettingsView()); break;
	case R_HOME_ONLINELYR: {
		const bool on = !player::configInt("online_lyrics", 0);
		player::setConfigInt("online_lyrics", on ? 1 : 0);
		showToast(on ? "Online lyrics on: a song's artist and title are sent to lrclib.net when it has no lyrics of its own"
		             : "Online lyrics off");
		lyricsAskAgain(); // look again for the song that is playing
		settingsChanged();
		break;
	}
	case R_SEARCHAGAIN: { // searches the same library again
		const std::string did = cur().driveId;
		const bool net = cur().network;
		if (!did.empty()) libSearch(true, usblib::snapshot(did), did);
		else if (net) libSearch(true, smblib::snapshot());
		else libSearch(true, alllib::snapshot(), "", true);
		break;
	}
	case R_HOME_SHADERS: libPush(makeShadersView()); break;
	case R_HOME_SHORDER:
		shaderpick::setOrder(shaderpick::order() == shaderpick::ORDER_RANDOM ? shaderpick::ORDER_LIST : shaderpick::ORDER_RANDOM);
		showToast(shaderpick::order() == shaderpick::ORDER_RANDOM ? "Shaders: random order (every shader once before any repeats)" : "Shaders: in list order");
		settingsChanged();
		break;
	case R_HOME_SHSCOPE:
		shaderpick::setScope(shaderpick::scope() == shaderpick::SCOPE_FAVOURITES ? shaderpick::SCOPE_ALL : shaderpick::SCOPE_FAVOURITES);
		showToast(shaderpick::scope() == shaderpick::SCOPE_FAVOURITES
			? (shaderpick::favouriteCount() > 0 ? "Shaders: favourites only" : "Shaders: favourites only (you have none yet - star some on the Shaders page)")
			: "Shaders: all of them");
		settingsChanged();
		break;
	case R_SHADER: {
		const bool now = shaderpick::toggleFavourite(row.path);
		showToast(std::string(now ? "\xE2\x98\x85 Added to favourites: " : "Removed from favourites: ") + row.label);
		View& cv = cur();
		if (cv.kind == PG_SHADERS) { // redraw the page, keeping the selection
			const int sel = cv.sel;
			const float sc = cv.scroll;
			cv = makeShadersView();
			cv.sel = sel;
			cv.scroll = sc;
			clampScroll(cv);
			cv.scrollDisp = cv.scroll;
		}
		if (!g_lib.stack.empty()) g_lib.stack[0].dirty = true; // the favourites count on the menu page
		break;
	}
	case R_HOME_USB: libPush(makeUsbView()); break;
	case R_USBDRIVE: g_lib.mode = M_FOLDERS; libEnter(row.path); break;
	case R_USBSCAN: {
		if (usbscan::running()) { usbscan::cancel(); showToast("Stopping the scan..."); }
		else if (usbscan::start(row.path)) showToast("Scanning the drive in the background. A message appears when it is done");
		View& cv = cur();
		if (cv.kind == PG_USB) { // redraw the page, keeping the selection
			const int sel = cv.sel;
			const float sc = cv.scroll;
			cv = makeUsbView();
			cv.sel = std::min(sel, (int)cv.rows.size() - 1);
			cv.scroll = sc;
			clampScroll(cv);
			cv.scrollDisp = cv.scroll;
		}
		break;
	}
	case R_USBEJECT: {
		const std::string mount = row.path;
		const std::string playing = player::currentPath();
		if (usbdrive::isUsbPath(playing) && playing.compare(0, mount.size(), mount) == 0) player::stop(); // do not play from a drive that is going away
		if (usbdrive::unmount(mount)) showToast("You can unplug the drive now");
		else showToast("Could not remove the drive");
		break;
	}
	case R_NETSETTINGS: libPush(makeNetSettingsView()); break;
	case R_FTPSETTINGS: libPush(makeFtpSettingsView()); break;
	case R_FTPFIELD: libEditFtpField(row.ref); break;
	case R_NETFIELD: libEditNetField(row.ref); break;
	case R_NETCONNECT: libNetConnect(); break;
	case R_NETSCAN: {
		if (smbscan::running()) { smbscan::cancel(); showToast("Stopping the scan..."); }
		else if (smbscan::start()) showToast("Scanning the share in the background. A message appears when it is done");
		View& cv = cur();
		if (cv.kind == PG_NETSETTINGS) { // redraw the page, keeping the selection
			const int sel = cv.sel;
			const float sc = cv.scroll;
			cv = makeNetSettingsView();
			cv.sel = sel;
			cv.scroll = sc;
			clampScroll(cv);
			cv.scrollDisp = cv.scroll;
		}
		break;
	}
	case R_NETKEEP: {
		const bool keep = !smbnet::keepCache();
		smbnet::setKeepCache(keep);
		player::setConfigInt("keep_cache", keep ? 1 : 0);
		showToast(keep ? "Downloaded songs stay on the SD card when you exit" : "Downloaded songs are deleted when you exit");
		View& cv = cur();
		if (cv.kind == PG_NETSETTINGS) { // redraw the page, keeping the selection
			const int sel = cv.sel;
			const float sc = cv.scroll;
			cv = makeNetSettingsView();
			cv.sel = sel;
			cv.scroll = sc;
			clampScroll(cv);
			cv.scrollDisp = cv.scroll;
		}
		break;
	}
	case R_NETDIR: {
		const std::string child = netJoin(v.netPath, row.label); // v.netPath is read before libPush moves things around
		libPush(makeNetworkView(child));
		smbnet::requestList(child);
		break;
	}
	case R_HOME_ALL: libPush(makeAllSongs()); break;
	case R_HOME_AUTO: cycleAuto(); settingsChanged(); break;
	case R_HOME_SLEEPACT:
		player::setConfigInt("sleep_quit", player::configInt("sleep_quit", 1) ? 0 : 1);
		showToast(player::configInt("sleep_quit", 1) ? "Sleep timer: pauses the music, then closes the app" : "Sleep timer: only pauses the music");
		settingsChanged();
		break;
	case R_HOME_SLEEP: cycleSleep(); settingsChanged(); break;
		case R_HOME_EQ: libPush(makeEqView()); break;
	case R_EQ_BYPASS: {
		const bool b = !equalizer::bypass();
		equalizer::setBypass(b);
		player::setConfigInt("eq_bypass", b ? 1 : 0);
		showToast(b ? "Equalizer off (audio straight through)" : "Equalizer on");
		eqAfterChange();
		settingsChanged(); // the Settings page shows on / off too
		break;
	}
	case R_EQ_PRESET: eqCyclePreset(+1); break;
	case R_EQ_BAND0: case R_EQ_BAND1: case R_EQ_BAND2: case R_EQ_BAND3: case R_EQ_BAND4:
	case R_EQ_BAND5: case R_EQ_BAND6: case R_EQ_BAND7: case R_EQ_BAND8: case R_EQ_BAND9: {
		// A on a band row resets that band to 0 dB
		const int b = row.ref;
		equalizer::setGain(b, 0);
		showToast(std::string("Reset ") + equalizer::bandName(b) + " to 0 dB");
		eqAfterChange();
		break;
	}
	case R_HOME_RESUME:
		player::setConfigInt("resume_play", player::configInt("resume_play", 0) ? 0 : 1);
		showToast(player::configInt("resume_play", 0) ? "On launch: music continues playing" : "On launch: music is ready but paused");
		settingsChanged();
		break;
	case R_HOME_RESCAN:
		library::startScan(player::musicFolder());
		showToast("Scanning the music folder...");
		break;
	case R_ALBUM: { const library::Group g = v.groups[row.ref]; auto snap = v.snap; libPush(makeAlbumView(snap, g)); break; }
	case R_ARTIST: { const library::Group g = v.groups[row.ref]; auto snap = v.snap; libPush(makeArtistView(snap, g)); break; }
	case R_GENRE: { const library::Group g = v.groups[row.ref]; auto snap = v.snap; libPush(makeGenreView(snap, g)); break; }
	case R_PLAYLIST: libPush(makePlaylistView(row.path, row.label)); break;
	case R_SAVEQUEUE: saveQueueAsPlaylist(); break;
	case R_NEWPLAYLIST: libCompleteAdd("", "", v.trackPaths); break;
	case R_PICKPLAYLIST: libCompleteAdd(row.path, row.label, v.trackPaths); break;
	case R_RENAMEPLAYLIST: libRenamePlaylist(); break;
	case R_DELPLAYLIST:
		if (!v.confirmDelete) { // first press only asks; the second one deletes
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to delete it for good";
			showToast("Move away to cancel, or press A again to delete");
		}
		else libDeletePlaylist(v.playlistPath, v.title); // v is gone after this
		break;
	case R_PLAYALL:
		if (player::playTracks(v.trackPaths, 0)) { showToast("Playing: " + v.title); libClose(); }
		else showToast(player::playProblem().empty() ? std::string("Nothing to play here") : player::playProblem());
		break;
	case R_QUEUEALL: case R_QUEUEDIR:
		libQueueRow(idx, false); // (the page stays open, so more can be added)
		break;
	case R_HOME_RADIO: libPush(makeRadioView()); break;
	case R_RADIO_ADD: radioAddStation(); break;
	case R_RADIO_STATION: // plays this station, with all the stations in the queue (next / previous move between them)
		if (!wifiConnected()) { showToast("Wi-Fi is off: internet radio needs a connection"); break; }
		if (player::playTracks(v.trackPaths, row.ref)) libClose();
		break;
	case R_RADIO_RENAME: radioRenameStation(row.ref); break;
	case R_RADIO_REMOVE:
		if (!v.confirmDelete) { // first press only asks
			v.confirmDelete = true;
			v.rows[idx].label = "Press A again to remove it";
			showToast("Press A again to remove \"" + v.title + "\" from the list, or move away to cancel");
			break;
		}
		v.confirmDelete = false;
		radioRemoveStation(row.ref);
		break;
	case R_TRACK:
		if (player::playTracks(v.trackPaths, row.ref)) libClose();
		else showToast(player::playProblem().empty() ? std::string("Could not play that track") : player::playProblem());
		break;
	case R_SEPARATOR: // Visual-only row; it cannot be activated.
		break;
	}
}

// ---- add to queue (L3): whatever is highlighted goes to the end of the current queue
bool rowTracks(const View& v, const Row& row, std::vector<std::string>& out, std::string& name) {
	name = row.label;
	switch (row.kind) {
	case R_DIR: out = player::tracksInFolder(row.path); break;
	case R_PLAYDIR: out = player::tracksInFolder(g_lib.dir); name = player::baseName(g_lib.dir); break;
	case R_FILE: out.push_back(row.path); break;
	case R_TRACK: if (row.ref >= 0 && row.ref < (int)v.trackPaths.size()) out.push_back(v.trackPaths[row.ref]); break;
	case R_PLAYALL: case R_QUEUEALL: out = v.trackPaths; name = v.title; break;
	case R_QUEUEDIR: out = player::tracksInFolder(g_lib.dir); name = player::baseName(g_lib.dir); break;
	case R_RADIO_STATION: out.push_back(row.path); break;
	case R_ALBUM: case R_ARTIST: case R_GENRE: out = pathsOf(*v.snap, v.groups[row.ref].tracks); break;
	case R_PLAYLIST: out = library::loadPlaylist(row.path); break;
	default: return false;
	}
	return true;
}

void libQueueRow(int idx, bool playNext) {
	View& v = cur();
	if (idx < 0 || idx >= (int)v.rows.size()) return;
	std::vector<std::string> paths;
	std::string name;
	if (!rowTracks(v, v.rows[idx], paths, name)) {
		showToast("Highlight a song, album, artist, genre, playlist or folder to queue it");
		return;
	}
	if (paths.empty()) { showToast("Nothing to queue there"); return; }
	const bool wasEmpty = !player::hasTracks();
	const int added = player::enqueue(paths, playNext);
	if (added <= 0) { showToast(player::playProblem().empty() ? std::string("Could not queue that") : player::playProblem()); return; }
	if (wasEmpty) { showToast("Playing: " + name); return; }
	showToast(std::string(playNext ? "Playing next: " : "Added to queue: ") + name +
		(added > 1 ? " (" + std::to_string(added) + " tracks)" : ""));
}

void libQueueSelected(bool playNext) { libQueueRow(cur().sel, playNext); }

// ---- add to playlist (R3): the highlighted song / album / artist / genre / folder goes into a playlist of your choice
void libAddToPlaylistPicker() {
	if (g_lib.mode == M_PICK) return;
	View& v = cur();
	if (v.sel < 0 || v.sel >= (int)v.rows.size()) return;
	std::vector<std::string> paths;
	std::string name;
	if (!rowTracks(v, v.rows[v.sel], paths, name)) {
		showToast("Highlight a song, album, artist, genre or folder to add it to a playlist");
		return;
	}
	if (paths.empty()) { showToast("Nothing to add there"); return; }
	std::vector<std::string> keep; // songs picked in the folder browser of a USB drive are saved by their drive id
	bool stationsOnly = false;
	for (const std::string& p : paths) {
		if (radio::isRadioPath(p)) { stationsOnly = true; continue; } // (a playlist cannot hold an internet station)
		if (usbdrive::isUsbPath(p)) { const std::string st = usbdrive::stablePath(p); if (!st.empty()) keep.push_back(st); }
		else keep.push_back(p);
	}
	if (keep.empty()) { showToast(stationsOnly ? "Internet radio stations cannot be added to a playlist" : "Nothing to add there"); return; }
	g_lib.pickReturn = g_lib.mode;
	g_lib.pick = makePickPlaylistView(keep, name);
	g_lib.mode = M_PICK;
	clampScroll(g_lib.pick);
	ensureVisible(g_lib.pick);
	g_lib.pick.scrollDisp = g_lib.pick.scroll;
}

// ---- jump by letter (right stick left/right): previous / next first letter in the list
char rowLetter(const Row& r) {
	switch (r.kind) {
	case R_DIR: case R_FILE: case R_TRACK: case R_ALBUM: case R_ARTIST: case R_GENRE: case R_PLAYLIST: case R_PICKPLAYLIST: case R_NETDIR: case R_SHADER: case R_RADIO_STATION: break;
	default: return 0; // Back / Play all / home rows etc. do not belong to a letter
	}
	if (r.label.empty()) return '#';
	const unsigned char c = (unsigned char)r.label[0];
	if (c < 0x80 && isalpha(c)) return (char)toupper(c);
	return '#';
}

void libJumpLetter(int dir) {
	View& v = cur();
	const int n = (int)v.rows.size();
	if (n == 0) return;
	auto L = [&](int i) { return rowLetter(v.rows[i]); };
	const int sel = std::min(std::max(v.sel, 0), n - 1);
	const char c = L(sel);
	int target = -1;
	if (dir > 0) {
		for (int i = sel + 1; i < n; i++) { const char l = L(i); if (l && l != c) { target = i; break; } }
	}
	else if (c) {
		int start = sel;
		while (start > 0 && L(start - 1) == c) start--;
		if (start < sel) target = start;            // first press: top of this letter
		else {                                      // already there: top of the previous letter
			int i = start - 1;
			while (i >= 0 && !L(i)) i--;
			if (i >= 0) {
				const char pc = L(i);
				while (i > 0 && L(i - 1) == pc) i--;
				target = i;
			}
		}
	}
	if (target < 0) return;
	v.sel = target;
	ensureVisible(v);
	const char l = L(target);
	showToast(l == '#' ? std::string("Jump to 0-9 / symbols") : std::string("Jump to ") + l);
}

// X: play whatever is highlighted (a folder, album, artist, genre or playlist) from its first track
void libPlaySelected() {
	View& v = cur();
	if (v.sel < 0 || v.sel >= (int)v.rows.size()) return;
	const Row row = v.rows[v.sel];
	std::vector<std::string> paths;
	std::string name = row.label;
	switch (row.kind) {
	case R_DIR: case R_UP: case R_PLAYDIR: case R_SETDIR: case R_FILE: {
		const std::string target = (row.kind == R_DIR) ? row.path : g_lib.dir;
		if (row.kind == R_FILE) { libActivate(v.sel); return; }
		if (player::playFolder(target)) { showToast("Playing folder: " + player::baseName(target)); libClose(); }
		else showToast("No music files in that folder");
		return;
	}
	case R_ALBUM: case R_ARTIST: case R_GENRE:
		paths = pathsOf(*v.snap, v.groups[row.ref].tracks);
		break;
	case R_PLAYLIST:
		paths = library::loadPlaylist(row.path);
		break;
	case R_TRACK: case R_PLAYALL: case R_QUEUEALL: case R_QUEUEDIR:
		libActivate(v.sel);
		return;
	case R_RADIO_STATION: // X = the menu of the item (as on a song of the queue): rename, remove, add to the queue
		libPush(makeRadioMenu(row.ref));
		return;
	case R_SHADER: // show this shader now and keep it (main.cpp picks the request up)
		g_shaderRequest = row.path;
		g_shaderRequestPreview = false;
		g_prev.keep = true;
		libClose();
		return;
	default:
		showToast("Highlight an album, artist, genre or playlist to play it");
		return;
	}
	if (player::playTracks(paths, 0)) { showToast("Playing: " + name); libClose(); }
	else showToast(player::playProblem().empty() ? std::string("Nothing to play there") : player::playProblem());
}

void libMove(int d) {
	View& v = cur();
	const int n = (int)v.rows.size();
	if (n == 0) return;
	const int step = (d > 0) ? 1 : -1;
	int remaining = (d > 0) ? d : -d;
	int next = v.sel;
	while (remaining > 0) {
		const int candidate = next + step;
		if (candidate < 0 || candidate >= n) break;
		next = candidate;
		if (v.rows[next].kind != R_SEPARATOR) --remaining;
	}
	v.sel = next;
	ensureVisible(v);
}

// Left stick: jump a page of rows, or straight to the start / end of the list
const int LIB_PAGE_ROWS = 10;

void libJumpTo(int index) {
	View& v = cur();
	const int n = (int)v.rows.size();
	if (n == 0) return;
	v.sel = std::min(std::max(index, 0), n - 1);
	if (v.rows[v.sel].kind == R_SEPARATOR) {
		int down = v.sel;
		while (down < n && v.rows[down].kind == R_SEPARATOR) ++down;
		if (down < n) v.sel = down;
		else {
			while (v.sel > 0 && v.rows[v.sel].kind == R_SEPARATOR) --v.sel;
		}
	}
	ensureVisible(v);
}

bool rowOpensSomething(RowKind k) {
	return k == R_DIR || k == R_ALBUM || k == R_ARTIST || k == R_GENRE || k == R_PLAYLIST ||
		k == R_NETDIR || k == R_NETSETTINGS || k == R_FTPSETTINGS || k == R_USBLIB_DRIVE || k == R_USB_SEARCH || k == R_USB_ALBUMS || k == R_USB_ARTISTS || k == R_USB_GENRES || k == R_USB_ALL || k == R_USB_PLAYLISTS || k == R_SMB_SEARCH || k == R_SMB_ALBUMS || k == R_SMB_ARTISTS || k == R_SMB_GENRES || k == R_SMB_ALL || k == R_SMB_PLAYLISTS || k == R_HOME_SHADERS || k == R_HOME_SEARCH || k == R_HOME_SETTINGS || (k >= R_HOME_FOLDERS && k <= R_HOME_ALL);
}

// ============================================================================ track info panel
const float INFO_W = 760.0f;

struct Info {
	bool open = false;
	float slide = 0.0f;
	std::string forPath;       // file the data below belongs to (for a network song: its copy in the cache folder)
	std::string shownPath;     // the path to show for it: for a network song its smb:// address, not the cache copy
	uint32_t radioStamp = 0;   // for a station: the title it was loaded for
	tags::TrackTags t;
	int coverW = 0, coverH = 0;
} g_info;

void infoFreeCover() {
	if (g_coverTex) glDeleteTextures(1, &g_coverTex);
	g_coverTex = 0;
	g_info.coverW = g_info.coverH = 0;
}

// Area-average downscale (RGBA8) so big album art stays small in video memory
void boxDownscale(const uint8_t* src, int sw, int sh, int srcPitch, std::vector<uint8_t>& dst, int dw, int dh) {
	dst.assign((size_t)dw * dh * 4, 0);
	for (int y = 0; y < dh; y++) {
		const int y0 = (int)((int64_t)y * sh / dh);
		const int y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * sh / dh));
		for (int x = 0; x < dw; x++) {
			const int x0 = (int)((int64_t)x * sw / dw);
			const int x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * sw / dw));
			uint32_t acc[4] = { 0, 0, 0, 0 };
			for (int yy = y0; yy < y1; yy++) {
				const uint8_t* row = src + (size_t)yy * srcPitch;
				for (int xx = x0; xx < x1; xx++) for (int c = 0; c < 4; c++) acc[c] += row[xx * 4 + c];
			}
			const uint32_t cnt = (uint32_t)((y1 - y0) * (x1 - x0));
			for (int c = 0; c < 4; c++) dst[((size_t)y * dw + x) * 4 + c] = (uint8_t)(acc[c] / cnt);
		}
	}
}

void infoUploadCover(const std::vector<uint8_t>& encoded) {
	infoFreeCover();
	if (encoded.empty()) return;
	SDL_Surface* raw = IMG_Load_RW(SDL_RWFromConstMem(encoded.data(), (int)encoded.size()), 1);
	if (!raw) return;
	SDL_Surface* s = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_ABGR8888, 0); // bytes R,G,B,A
	SDL_FreeSurface(raw);
	if (!s) return;

	const int MAXSIDE = 512;
	int w = s->w, h = s->h;
	std::vector<uint8_t> scaled;
	const uint8_t* pixels = (const uint8_t*)s->pixels;
	int pitch = s->pitch;
	if (w > MAXSIDE || h > MAXSIDE) {
		const float k = (float)MAXSIDE / (float)std::max(w, h);
		const int nw = std::max(1, (int)(w * k)), nh = std::max(1, (int)(h * k));
		boxDownscale(pixels, w, h, pitch, scaled, nw, nh);
		pixels = scaled.data();
		pitch = nw * 4;
		w = nw;
		h = nh;
	}
	GLint maxTex = 2048;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
	if (w <= maxTex && h <= maxTex) {
		std::vector<uint8_t> packed;
		if (pitch != w * 4) { // tightly pack the rows for GL
			packed.resize((size_t)w * h * 4);
			for (int y = 0; y < h; y++) memcpy(&packed[(size_t)y * w * 4], pixels + (size_t)y * pitch, (size_t)w * 4);
			pixels = packed.data();
		}
		glGenTextures(1, &g_coverTex);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, g_coverTex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
		g_info.coverW = w;
		g_info.coverH = h;
	}
	SDL_FreeSurface(s);
}

void infoLoad() {
	g_info.forPath = player::currentPath();
	g_info.shownPath = player::currentSourcePath(); // what the song was queued with
	if (g_info.shownPath.empty()) g_info.shownPath = g_info.forPath;
	g_info.t = tags::TrackTags();
	infoFreeCover();
	if (g_info.forPath.empty()) return;
	if (radio::isRadioPath(g_info.forPath)) { // a station: no file to read, so what the stream tells
		const std::string url = radio::urlOf(g_info.forPath);
		g_info.radioStamp = radio::titleCounter();
		g_info.shownPath = url;
		tags::TrackTags& t = g_info.t;
		t.found = true;
		t.title = radio::title().empty() ? player::title() : radio::title(); // the song that is on (the station name until the stream sends one)
		t.album = radiolist::nameFor(url);
		t.genre = "Internet radio";
		t.format = radio::formatText().empty() ? std::string("MP3 stream") : radio::formatText();
		t.tagType = "live stream";
		t.bitrateKbps = radio::bitrateKbps();
		t.channels = 2;
		return;
	}
	tags::read(g_info.forPath, g_info.t, player::duration());
	infoUploadCover(g_info.t.cover);
	g_info.t.cover.clear();
	g_info.t.cover.shrink_to_fit();
}

void closeInfo() { g_info.open = false; }

// ---- the QR code of the web remote's address (Settings: "Web remote QR code"): a panel over everything, closed with A, B, X, Y or a tap.
// While it is open the rest of the UI gets no buttons and no touch (see update() below), so nothing behind it reacts.
bool g_qrOpen = false;
float g_qrFade = 0.0f;       // 0..1, the panel fades in and out
std::string g_qrText;        // the address the code was made from
qrdisplay::Code g_qr;

void openQr() {
	const std::string url = remote::address();
	if (url.empty()) { showToast("The web remote is not running yet"); return; }
	if (!qrdisplay::encode(url, g_qr)) { showToast("The address is too long for a QR code"); return; }
	g_qrText = url;
	closeInfo();
	g_qrOpen = true;
}

// ---- lyrics: timed lyrics slide past over the visuals, plain lyrics open as a page you can scroll
struct LyricsState {
	std::string forPath;        // the song the loaded lyrics belong to
	lyrics::Lyrics data;
	bool wanted = false;        // switched on with the right stick
	float alpha = 0.0f;         // fade in / out
	float linePos = 0.0f;       // smoothed (fractional) index of the line being sung, for the sliding animation
	float scroll = 0.0f;        // page: scroll offset in pixels
	std::string onlineFor;      // the song an online lookup was already started for
} g_lyr;

void lyricsAskAgain() { g_lyr.onlineFor.clear(); }

const float LYR_AREA_TOP = 140.0f;
const Color LYR_CURRENT = { 1.00f, 0.92f, 0.35f, 1.0f }; // the line being sung (yellow)
const Color LYR_NEXT = { 0.62f, 1.00f, 0.50f, 1.0f };    // the line coming up next (light green)

bool lyricsTimedVisible() { return g_lyr.wanted && g_lyr.data.found && g_lyr.data.timed && !g_lib.open && !g_info.open && player::hasTracks(); }
bool lyricsPageVisible() { return g_lyr.wanted && g_lyr.data.found && !g_lyr.data.timed && !g_lib.open && !g_info.open && player::hasTracks(); }
float lyricsLineH() { return g_fontH[SZ_NORMAL] + 5.0f; }
float lyricsMaxScroll() {
	const float areaH = (float)g_h - 70.0f - LYR_AREA_TOP;
	return fmaxf(0.0f, (float)g_lyr.data.plain.size() * lyricsLineH() - areaH);
}

// (re)loads the lyrics when another song starts
void lyricsRefresh() {
	const std::string path = player::hasTracks() ? player::currentPath() : std::string();
	if (path == g_lyr.forPath) return;
	g_lyr.forPath = path;
	g_lyr.data = lyrics::Lyrics();
	g_lyr.linePos = 0.0f;
	g_lyr.scroll = 0.0f;
	g_lyr.onlineFor.clear();
	if (radio::isRadioPath(path)) g_lyr.onlineFor = path; // a radio station has no lyrics (and nothing to look up online)
	else if (!path.empty()) lyrics::load(path, g_lyr.data);
	if (g_lyr.data.found && !g_lyr.data.timed) g_lyr.wanted = false; // a page does not open by itself on the next song
}

// "Title  -  Artist" from the [ti:] / [ar:] tags of the .lrc file ("" when it has neither)
std::string lyricsHeader() {
	const lyrics::Lyrics& L = g_lyr.data;
	if (L.title.empty()) return L.artist;
	if (L.artist.empty()) return L.title;
	return L.title + "  -  " + L.artist;
}

// colours for lyrics that mark who sings: M: light blue, F: pink, D: violet
Color lyricsSingerColor(char singer) {
	switch (singer) {
	case 'F': return { 1.00f, 0.50f, 0.66f, 1.0f };
	case 'D': return { 0.80f, 0.58f, 1.00f, 1.0f };
	default:  return { 0.46f, 0.78f, 1.00f, 1.0f };
	}
}

void drawLyrics() {
	if (g_lyr.alpha < 0.01f) return;
	g_alpha = g_lyr.alpha;
	const lyrics::Lyrics& L = g_lyr.data;
	const Color shadow = { 0.0f, 0.0f, 0.0f, 0.85f };

	if (L.timed) {
		const float boxX = 110.0f, boxW = g_w - 220.0f, pad = 30.0f; // pad: about one letter of space on each side of the text
		const float cx = g_w * 0.5f, baseY = 318.0f, step = 56.0f, maxW = boxW - 2.0f * pad;
		// soft backing so any shader stays readable: tall enough for two lines above and two below the current one
		// (plus a header strip for the song and artist when the .lrc file has them)
		const std::string header = lyricsHeader();
		const float headerH = header.empty() ? 0.0f : 40.0f;
		rrect(boxX, baseY - 160 - headerH, boxW, 320 + headerH, 26, { 0.0f, 0.0f, 0.0f, 0.58f }); //lyrics box
		if (!header.empty()) {
			drawText(SZ_SMALL, cx, baseY - 160 - headerH + 10.0f, header, withA(C_ACCENT, 0.95f), maxW, CENTER);
			rrect(150, baseY - 160 + 2.0f, g_w - 300.0f, 1, 0, withA(C_WHITE, 0.12f));
		}
		const int curIdx = (int)floorf(g_lyr.linePos + 0.5f); // the line nearest the middle of the box
		const int first = (int)floorf(g_lyr.linePos) - 2;
		for (int i = first; i <= first + 6; i++) {
			if (i < 0 || i >= (int)L.lines.size() || L.lines[i].text.empty()) continue;
			const float rel = (float)i - g_lyr.linePos;
			const float dist = fabsf(rel);
			const float a = fminf(1.0f, fmaxf(0.0f, 1.0f - dist * 0.36f));
			const int sz = dist < 0.5f ? SZ_LYRIC : SZ_NORMAL;
			const float y = baseY + rel * step - g_fontH[sz] * 0.5f;
			const bool isNext = (i == curIdx + 1);
			Color col;
			if (L.hasSingers && L.lines[i].singer) { // marked M: / F: / D: -> the singer's colour; the line being sung is the bright, large one
				col = withA(lyricsSingerColor(L.lines[i].singer), dist < 0.5f ? a : (isNext ? fmaxf(a, 0.8f) : a) * 0.8f);
			}
			else {
				col = dist < 0.5f ? withA(LYR_CURRENT, a)
					: isNext ? withA(LYR_NEXT, fmaxf(a, 0.85f)) // the upcoming line stays clearly readable
					: withA(C_DIM, a);
			}
			drawText(sz, cx + 2, y + 2, L.lines[i].text, withA(shadow, a), maxW, CENTER);
			drawText(sz, cx, y, L.lines[i].text, col, maxW, CENTER);
		}
		return;
	}

	// plain lyrics: a page
	rrect(0, 0, (float)g_w, (float)g_h, 0, { 0.01f, 0.02f, 0.04f, 0.88f });
	drawText(SZ_TITLE, 60, 14, "Lyrics", C_WHITE);
	{
		const std::string hdr = lyricsHeader();
		drawText(SZ_SMALL, 62, 66, hdr.empty() ? player::title() : hdr, C_DIM, g_w - 400.0f);
	}
	drawText(SZ_SMALL, g_w - 60.0f, 66, "Up / Down: scroll     B: close", C_DIM, 0, RIGHT);
	rrect(60, 100, g_w - 120.0f, 1, 0, withA(C_WHITE, 0.12f));

	const float areaBottom = (float)g_h - 70.0f, lineH = lyricsLineH();
	g_lyr.scroll = fminf(fmaxf(g_lyr.scroll, 0.0f), lyricsMaxScroll());
	for (size_t i = 0; i < L.plain.size(); i++) {
		const float y = LYR_AREA_TOP + i * lineH - g_lyr.scroll;
		if (y < LYR_AREA_TOP - 2.0f || y + lineH > areaBottom + 2.0f) continue;
		drawText(SZ_NORMAL, 80, y, L.plain[i], C_WHITE, g_w - 160.0f);
	}
}


void toggleInfo() {
	if (g_info.open) { closeInfo(); return; }
	if (g_lib.open) return;
	if (!player::hasTracks()) { showToast("No track to show"); return; }
	g_info.open = true;
	infoLoad();
}

} // namespace

// ============================================================================ public API
namespace {

bool g_touching = false; // current touch state (for pressed-button highlight)

float seekFracAt(float x) { return fminf(1.0f, fmaxf(0.0f, (x - BAR_X0) / (BAR_X1 - BAR_X0))); }
float volFracAt(float x) { return fminf(1.0f, fmaxf(0.0f, (x - VOL_X0) / (VOL_X1 - VOL_X0))); }

const HitBox& boxFor(Target t) {
	for (const HitBox& b : HUD_BOXES) if (b.id == t) return b;
	return HUD_BOXES[0];
}

bool pressed(Target t) {
	return g_touching && g_touchOwned && !g_lib.open && g_touchTarget == t && inBox(boxFor(t), g_touchLX, g_touchLY);
}

void doAction(Target t) {
	switch (t) {
	case T_PREV: player::prev(); break;
	case T_REW: player::seekBy(-10); break;
	case T_PLAY:
		if (!player::hasTracks()) { showToast("No music found - choose a folder"); libOpenNow(); }
		else player::togglePause();
		break;
	case T_FFW: player::seekBy(10); break;
	case T_NEXT: player::next(); break;
	case T_AUTO: cycleAuto(); break;
	case T_LIB: closeInfo(); libOpenNow(); break;
	case T_INFO: toggleInfo(); break;
	case T_MODE: player::cycleMode(); showToast(player::modeName(player::mode())); break;
	default: break;
	}
}

} // namespace

void addFontFile(const char* path) {
	FontSource s;
	s.path = path;
	g_sources.push_back(s);
}

void addFontMemory(const void* data, size_t size) {
	FontSource s;
	s.data = data;
	s.size = size;
	g_sources.push_back(s);
}

bool ready() { return g_ready; }
bool libraryOpen() { return g_lib.open; }
bool infoOpen() { return g_info.open; }
bool lyricsAvailable() { return g_lyr.data.found; }
void lyricsShow(bool show) {
	if (!g_ready) return;
	if (show) {
		if (!g_lyr.data.found) {
			if (player::configInt("online_lyrics", 0) && player::hasTracks()) { // the lookup starts on the next frame
				g_lyr.wanted = true;
				return;
			}
			showToast("No lyrics found for this song (the menu's Online lyrics switch can look them up)");
			return;
		}
		g_lyr.wanted = true;
		showToast(g_lyr.data.timed ? "Lyrics on" : "Lyrics - Up / Down to scroll, B to close");
	}
	else if (g_lyr.wanted) {
		g_lyr.wanted = false;
		showToast("Lyrics off");
	}
}
bool lyricsWantedNow() { return g_lyr.wanted; }

void queueShow(bool show) {
	if (!g_ready) return;
	if (show) {
		if (g_lib.open) return;
		if (!player::hasTracks()) { showToast("Nothing in the queue yet"); return; }
		g_lib.open = true;
		if (g_lib.mode != M_MENU || g_lib.stack.empty()) libShowMenu();
		libPush(makeQueueView());
		View& t = cur();
		t.scroll = fmaxf(0.0f, t.sel * ROW_H - listHeight() * 0.4f); // the playing song a little above the middle
		clampScroll(t);
		t.scrollDisp = t.scroll;
	}
	else if (onQueuePage()) libClose();
}
int autoCycleSeconds() { return g_autoSecs; }
void bindShaders(const std::vector<std::string>* list, const int* current) { g_shList = list; g_shCur = current; }
bool takeShaderRequest(std::string& path, bool& preview) {
	if (g_shaderRequest.empty()) return false;
	path = g_shaderRequest;
	preview = g_shaderRequestPreview;
	g_shaderRequest.clear();
	g_shaderRequestPreview = false;
	return true;
}
bool shaderPreviewActive() { return g_prev.active; }
void toast(const std::string& text) { if (g_ready) showToast(text); }

bool init(int w, int h) {
	if (g_ready) return true;
	g_w = w;
	g_h = h;

	for (const FontSource& src : g_sources) {
		TTF_Font* faces[SZ_COUNT] = {};
		bool ok = true;
		for (int sz = 0; sz < SZ_COUNT && ok; sz++) {
			if (!src.path.empty()) faces[sz] = TTF_OpenFont(src.path.c_str(), FONT_PT[sz]);
			else faces[sz] = TTF_OpenFontRW(SDL_RWFromConstMem(src.data, (int)src.size), 1, FONT_PT[sz]);
			if (!faces[sz]) ok = false;
		}
		if (!ok) {
			for (int sz = 0; sz < SZ_COUNT; sz++) if (faces[sz]) TTF_CloseFont(faces[sz]);
			printf("UI: skipping font %s\n", src.path.empty() ? "(memory)" : src.path.c_str());
			continue;
		}
		for (int sz = 0; sz < SZ_COUNT; sz++) g_faces[sz].push_back(faces[sz]);
	}
	if (g_faces[0].empty()) {
		printf("UI disabled: no usable font\n");
		return false;
	}
	for (int sz = 0; sz < SZ_COUNT; sz++) g_fontH[sz] = TTF_FontHeight(g_faces[sz][0]);

	// atlas texture (alpha only), cleared to 0
	glGenTextures(1, &g_atlasTex);
	glBindTexture(GL_TEXTURE_2D, g_atlasTex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	{
		std::vector<uint8_t> zero((size_t)ATLAS * ATLAS, 0);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, ATLAS, ATLAS, 0, GL_ALPHA, GL_UNSIGNED_BYTE, zero.data());
	}

	GLuint vs = compile(GL_VERTEX_SHADER, VS);
	GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, FS) : 0;
	if (!vs || !fs) {
		if (vs) glDeleteShader(vs);
		if (fs) glDeleteShader(fs);
		return false;
	}
	g_prog = glCreateProgram();
	glAttachShader(g_prog, vs);
	glAttachShader(g_prog, fs);
	glBindAttribLocation(g_prog, 0, "aPos");
	glBindAttribLocation(g_prog, 1, "aUV");
	glBindAttribLocation(g_prog, 2, "aCol");
	glBindAttribLocation(g_prog, 3, "aShape");
	glBindAttribLocation(g_prog, 4, "aParam");
	glLinkProgram(g_prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	GLint linked = 0;
	glGetProgramiv(g_prog, GL_LINK_STATUS, &linked);
	if (!linked) {
		printf("UI: program link failed\n");
		glDeleteProgram(g_prog);
		g_prog = 0;
		return false;
	}
	g_uAtlas = glGetUniformLocation(g_prog, "uAtlas");
	g_uCover = glGetUniformLocation(g_prog, "uCover");
	glGenBuffers(1, &g_vbo);

	for (int i = 0; i < IC_COUNT; i++) { rasterIcon((Icon)i); placeIcon((Icon)i); }
	for (int sz = 0; sz < SZ_COUNT; sz++) {
		for (uint32_t c = 32; c < 127; c++) glyph(sz, c); // warm up the ASCII range
	}

	g_lastTrackChange = player::trackChangeCounter();
	g_hudTimer = HUD_SECONDS;
	{ // restore the saved auto-change interval (only the known presets are accepted)
		const int saved = player::configInt("auto_cycle", 0);
		g_autoSecs = 0;
		for (int v : AUTO_STEPS) if (v == saved) g_autoSecs = saved;
	}
	g_ready = true;
	printf("UI ready (%zu font(s))\n", g_faces[0].size());
	return true;
}

void shutdown() {
	infoFreeCover();
	if (g_vbo) glDeleteBuffers(1, &g_vbo);
	if (g_prog) glDeleteProgram(g_prog);
	if (g_atlasTex) glDeleteTextures(1, &g_atlasTex);
	g_vbo = g_prog = g_atlasTex = 0;
	for (int sz = 0; sz < SZ_COUNT; sz++) {
		for (TTF_Font* f : g_faces[sz]) TTF_CloseFont(f);
		g_faces[sz].clear();
	}
	g_glyphs.clear();
	g_shelves.clear();
	g_nextY = 0;
	g_ready = false;
}

static Result updateMain(const Input& in) {
	Result res;
	if (!g_ready) return res;
	const float dt = fminf(fmaxf(in.dt, 0.0f), 0.1f);
	const bool touchDown = in.touching && !g_prevTouching;
	const bool touchUp = !in.touching && g_prevTouching;
	g_touching = in.touching;

	// ---- activity / timers
	// Any press or touch shows the player overlay, except the buttons that do something else on the visualisation:
	// L / R (previous / next shader), B (the scroller) and R3 (play mode, which has its own message)
	const uint32_t NO_HUD = BTN_L | BTN_R | BTN_B | BTN_R3;
	if ((in.down & ~NO_HUD) != 0 || in.touching) g_hudTimer = HUD_SECONDS;
	else g_hudTimer = fmaxf(0.0f, g_hudTimer - dt);
	if (player::trackChangeCounter() != g_lastTrackChange) {
		g_lastTrackChange = player::trackChangeCounter();
		if (player::configInt("hud_on_track", 1)) g_hudTimer = HUD_SECONDS; // (Settings: "Show player when a new track starts")
		if (onQueuePage()) { // the playing queue is open: move the marker, keep where the user is looking
			View& qv = g_lib.stack.back();
			const int sel = qv.sel;
			const float sc = qv.scroll;
			qv = makeQueueView();
			qv.sel = std::min(sel, (int)qv.rows.size() - 1);
			qv.scroll = sc;
			clampScroll(qv);
			qv.scrollDisp = qv.scroll;
		}
	}
	g_toastTimer = fmaxf(0.0f, g_toastTimer - dt);
	{ // the main menu library changed (the share or a drive came or went, or a scan finished): a main menu page that is open follows it
		static uint32_t lastAll = 0;
		const uint32_t av = alllib::version();
		if (av != lastAll) {
			lastAll = av;
			if (!g_lib.stack.empty()) g_lib.stack[0].dirty = true;
			if (g_lib.mode == M_MENU && !g_lib.stack.empty()) {
				View& tv = g_lib.stack.back();
				if (tv.merged && (tv.kind == PG_ALBUMS || tv.kind == PG_ARTISTS || tv.kind == PG_GENRES || tv.kind == PG_ALL)) {
					const int oldSel = tv.sel;
					const float oldScroll = tv.scroll;
					const bool hadRow = oldSel >= 0 && oldSel < (int)tv.rows.size();
					const std::string selLabel = hadRow ? tv.rows[oldSel].label : std::string();
					const RowKind selKind = hadRow ? tv.rows[oldSel].kind : R_BACK;
					View nv = (tv.kind == PG_ALL) ? makeAllSongs() : makeGroupList(tv.kind);
					nv.sel = std::min(std::max(oldSel, 0), (int)nv.rows.size() - 1);
					if (hadRow) for (size_t i = 0; i < nv.rows.size(); i++) if (nv.rows[i].kind == selKind && nv.rows[i].label == selLabel) { nv.sel = (int)i; break; } // stay on the same item
					nv.scroll = oldScroll;
					tv = std::move(nv);
					clampScroll(tv);
					tv.scrollDisp = tv.scroll;
				}
			}
		}
	}
	{ // Last.fm: a sign-in finished or a problem appeared: say so, and refresh the Settings page
		static uint32_t lastLfm = 0;
		const uint32_t c = lastfm::changes();
		if (c != lastLfm) {
			lastLfm = c;
			const std::string m = lastfm::takeMessage();
			if (!m.empty()) showToast(m);
			settingsChanged();
		}
	}
	{ // a playlist was saved from the web page: the playlist count on the home page, and the playlists page if it is open
		static uint32_t lastPlaylistChanges = 0;
		const uint32_t pc = remote::playlistChanges();
		if (pc != lastPlaylistChanges) {
			lastPlaylistChanges = pc;
			libUpdatePlaylistCount();
			if (!g_lib.stack.empty() && g_lib.stack.back().kind == PG_PLAYLISTS) g_lib.stack.back() = makePlaylistsView(g_lib.stack.back().network, g_lib.stack.back().driveId);
		}
	}
	{ // the queue was changed from the web page: the queue page, if it is open, shows the new queue
		static uint32_t lastQueueChanges = 0;
		const uint32_t qc = remote::queueChanges();
		if (qc != lastQueueChanges) { lastQueueChanges = qc; refreshQueuePage(); }
	}
	{ // the phone remote: its address appears once the server listens (or a problem): refresh the Settings page when that changes
		static uint32_t lastCheck = 0;
		static std::string lastStatus;
		const uint32_t t = SDL_GetTicks();
		if (t - lastCheck > 1000) {
			lastCheck = t;
			const std::string st2 = remote::status();
			if (st2 != lastStatus) { lastStatus = st2; settingsChanged(); }
		}
	}
	{ // the update check runs in the background: its row on the Settings page changes from "checking..." to the result
		static uint32_t lastCheck = 0;
		static std::string lastStatus;
		const uint32_t t = SDL_GetTicks();
		if (t - lastCheck > 1000) {
			lastCheck = t;
			const std::string st = updatecheck::status() + "|" + (updatecheck::installVisible() ? updatecheck::installStatus() : std::string());
			const std::string st2 = st + "|" + shaderupdate::status() + "|" + (shaderupdate::installVisible() ? shaderupdate::installStatus() : std::string());
			if (st != lastStatus) { lastStatus = st; settingsChanged(); }
		}
	}
	{ // the menu shows whether Wi-Fi is on: look again every few seconds and refresh the home page when it changes
		static float wifiTimer = 0.0f;
		static int lastWifi = -1;
		wifiTimer += dt;
		if (wifiTimer >= 3.0f) {
			wifiTimer = 0.0f;
			const int now = wifiConnected() ? 1 : 0;
			if (lastWifi != -1 && now != lastWifi && !g_lib.stack.empty()) g_lib.stack[0].dirty = true;
			lastWifi = now;
		}
	}
	if (g_lib.open && !g_lib.stack.empty()) { // the station page follows radio.txt when it is changed from outside (FTP, the web remote)
		View& top = g_lib.stack.back();
		if (top.kind == PG_RADIO && top.builtVersion != radiolist::version()) radioRefreshPage();
		else if (top.kind == PG_RADIOMENU && top.builtVersion != radiolist::version()) { libBack(false); radioRefreshPage(); } // (the station it was about may be gone)
	}
	if (g_eqSaveDelay > 0.0f) { // the equalizer was changed: write config.ini once things have settled
		g_eqSaveDelay -= dt;
		if (g_eqSaveDelay <= 0.0f) { g_eqSaveDelay = 0.0f; player::setConfigString("eq_gains", g_eqGainsText, true); }
	}

	// ---- sleep timer
	{
		if (g_quitCountdown > 0.0f) { // about to close: any button, touch or playing music cancels it
			if (in.down || in.touching || player::isPlaying()) { g_quitCountdown = 0.0f; showToast("Staying open"); }
			else {
				g_quitCountdown -= dt;
				if (g_quitCountdown <= 0.0f) { g_quitCountdown = 0.0f; res.requestQuit = true; }
			}
		}
		if (player::consumeSleepFired()) {
			g_sleepStep = 0;
			if (player::configInt("sleep_quit", 1)) {
				showToast("Sleep timer: music paused. Closing in 5 s - press any button to stay");
				g_toastTimer = 5.0f;
				g_quitCountdown = 5.0f;
			}
			else showToast("Sleep timer: music paused. Good night!");
			appletSetMediaPlaybackState(false); // the Switch may now go to sleep on its own (main.cpp had blocked that)
			g_mediaStateReleased = true;
		}
		if (g_mediaStateReleased && player::isPlaying()) { // music is back: keep the console awake again
			appletSetMediaPlaybackState(true);
			g_mediaStateReleased = false;
		}
		if (g_lib.open && !g_lib.stack.empty()) { // keep the "minutes left" text on the home page up to date
			static std::string lastLabel;
			const std::string now = sleepLabel();
			if (now != lastLabel) { lastLabel = now; settingsChanged(); } // also redraws the Settings page
		}
	}

	// ---- touch: begin
	static float startScroll = 0.0f;
	if (touchDown) {
		g_touchSX = g_touchLX = in.touchX;
		g_touchSY = g_touchLY = in.touchY;
		g_touchMoved = false;
		g_touchTarget = T_NONE;
		g_touchOwned = false;
		startScroll = g_lib.open ? cur().scroll : 0.0f;
		if (g_lib.open) {
			g_touchOwned = true;
			const float x = in.touchX, y = in.touchY;
			auto near = [&](float cx, float cy) { return fabsf(x - cx) < 32 && fabsf(y - cy) < 32; };
			if (x > LIB_W) g_touchTarget = T_OUTSIDE;
			else if (near(LIB_W - 44, 50)) g_touchTarget = T_CLOSE;
			else if (near(LIB_W - 108, 50)) g_touchTarget = T_HOME;
			else if (near(LIB_W - 172, 50)) g_touchTarget = T_MENU;
			else if (y >= listTop() && y < listBottom()) {
				g_touchTarget = T_LIST;
				// a finger on an equalizer slider sets that band at once and keeps dragging it, instead of scrolling the list
				View& ev = cur();
				if (ev.kind == PG_EQUALIZER) {
					const int idx = (int)((y - listTop() + ev.scrollDisp) / ROW_H);
					if (idx >= 0 && idx < (int)ev.rows.size()) {
						const RowKind rk = ev.rows[idx].kind;
						if (rk >= R_EQ_BAND0 && rk < (RowKind)(R_EQ_BAND0 + equalizer::BAND_COUNT) && x >= EQ_TRACK_X0 - 22.0f && x <= EQ_TRACK_X1 + 22.0f) {
							g_touchTarget = T_EQSLIDER;
							g_eqBand = rk - R_EQ_BAND0;
							ev.sel = idx;
							eqSetFromX(g_eqBand, x);
						}
					}
				}
			}
		}
		else if (g_info.open) {
			g_touchOwned = true;
			if (in.touchX < g_w - INFO_W) g_touchTarget = T_OUTSIDE;
			else if (fabsf(in.touchX - (g_w - 44.0f)) < 32 && fabsf(in.touchY - 50.0f) < 32) g_touchTarget = T_CLOSE;
		}
		else if (g_hudAlpha > 0.5f && in.touchY >= HUD_TOP) {
			g_touchOwned = true;
			g_touchTarget = hudTargetAt(in.touchX, in.touchY);
			if (g_touchTarget == T_SEEK) g_seekFrac = seekFracAt(in.touchX);
			if (g_touchTarget == T_VOL) player::setVolume((int)(volFracAt(in.touchX) * 128.0f + 0.5f));
		}
	}

	// ---- touch: hold / move
	if (in.touching && !touchDown && g_touchOwned) {
		g_touchLX = in.touchX;
		g_touchLY = in.touchY;
		if (fabsf(in.touchX - g_touchSX) > 14 || fabsf(in.touchY - g_touchSY) > 14) g_touchMoved = true;
		if (g_lib.open) {
			if (g_touchTarget == T_EQSLIDER && g_eqBand >= 0) eqSetFromX(g_eqBand, in.touchX); // follow the finger
			if (g_touchTarget == T_LIST && g_touchMoved) {
				View& cv = cur();
				cv.scroll = startScroll + (g_touchSY - in.touchY);
				clampScroll(cv);
				cv.scrollDisp = cv.scroll;
			}
		}
		else {
			if (g_touchTarget == T_SEEK) g_seekFrac = seekFracAt(in.touchX);
			if (g_touchTarget == T_VOL) player::setVolume((int)(volFracAt(in.touchX) * 128.0f + 0.5f));
		}
	}

	// ---- touch: release
	if (touchUp && g_touchOwned) {
		if (g_lib.open) {
			if (!g_touchMoved) {
				if (g_touchTarget == T_LIST) {
					const int idx = (int)((g_touchSY - listTop() + cur().scrollDisp) / ROW_H);
					if (idx >= 0 && idx < (int)cur().rows.size()) {
						const RowKind rk = cur().rows[idx].kind;
						if (rk != R_SEPARATOR) {
							cur().sel = idx;
							const bool eqBand = cur().kind == PG_EQUALIZER && rk >= R_EQ_BAND0 && rk < (RowKind)(R_EQ_BAND0 + equalizer::BAND_COUNT);
							if (!eqBand || g_touchSX >= EQ_VALUE_X) libActivate(idx); // band name selects; value resets
						}
					}
				}
				else if (g_touchTarget == T_CLOSE || g_touchTarget == T_OUTSIDE) libClose();
				else if (g_touchTarget == T_HOME) libJumpMusicFolder();
				else if (g_touchTarget == T_MENU) libShowMenu();
			}
		}
		else if (g_info.open) {
			if (!g_touchMoved && (g_touchTarget == T_CLOSE || g_touchTarget == T_OUTSIDE)) closeInfo();
		}
		else if (g_touchTarget == T_SEEK) {
			if (player::canSeek() && player::duration() > 0) player::seekTo(g_seekFrac * player::duration());
		}
		else if (g_touchTarget != T_NONE && g_touchTarget != T_VOL) {
			if (hudTargetAt(g_touchLX, g_touchLY) == g_touchTarget) doAction(g_touchTarget);
		}
		g_touchOwned = false;
	}
	res.consumedTouch = g_touchOwned && in.touching;

	// ---- gamepad
	const uint32_t d = in.down, h = in.held;
	if (g_lib.open) {
		res.consumedButtons = ~0u;

		// ---- Equalizer page: Left/Right nudge the selected band (or change the preset). This runs FIRST so its pressed event is not
		//      swallowed by the Up/Down handler below, and it uses its own repeaters so hold-to-repeat works.
		bool eqConsumedLeftRight = false;
		if (!g_lib.stack.empty() && g_lib.mode == M_MENU && g_lib.stack.back().kind == PG_EQUALIZER) {
			View& v = g_lib.stack.back();
			if (v.sel >= 0 && v.sel < (int)v.rows.size()) {
				const RowKind rk = v.rows[v.sel].kind;
				if (rk >= R_EQ_BAND0 && rk < (RowKind)(R_EQ_BAND0 + equalizer::BAND_COUNT)) {
					eqConsumedLeftRight = true;
					int delta = 0;
					if (g_eqLeft.fire(d & BTN_LEFT,  h & BTN_LEFT,  dt, 0.35f, 0.06f)) delta = -1;
					if (g_eqRight.fire(d & BTN_RIGHT, h & BTN_RIGHT, dt, 0.35f, 0.06f)) delta = +1;
					if (delta != 0) {
						const int b = rk - R_EQ_BAND0;
						equalizer::setGain(b, equalizer::gain(b) + delta);
						eqAfterChange();
					}
				}
				else if (rk == R_EQ_PRESET) { // Left / Right step through the presets
					eqConsumedLeftRight = true;
					if (g_eqLeft.fire(d & BTN_LEFT,  h & BTN_LEFT,  dt, 0.5f, 0.3f)) eqCyclePreset(-1);
					if (g_eqRight.fire(d & BTN_RIGHT, h & BTN_RIGHT, dt, 0.5f, 0.3f)) eqCyclePreset(+1);
				}
			}
		}

		if (g_repUp.fire(d & BTN_UP, h & BTN_UP, dt)) libMove(-1);
		if (g_repDown.fire(d & BTN_DOWN, h & BTN_DOWN, dt)) libMove(+1);
		if (g_repPgDown.fire(d & BTN_LS_RIGHT, h & BTN_LS_RIGHT, dt, 0.4f, 0.14f)) libMove(+LIB_PAGE_ROWS);
		if (g_repPgUp.fire(d & BTN_LS_LEFT, h & BTN_LS_LEFT, dt, 0.4f, 0.14f)) libMove(-LIB_PAGE_ROWS);
		if (d & BTN_LS_UP) libJumpTo(0);
		if (d & BTN_LS_DOWN) libJumpTo((int)cur().rows.size() - 1);
		{ // a pending "delete playlist" confirmation is cancelled as soon as the selection leaves that row
			View& cv = cur();
			if (cv.confirmDelete && (cv.sel < 0 || cv.sel >= (int)cv.rows.size() || (cv.rows[cv.sel].kind != R_DELPLAYLIST && cv.rows[cv.sel].kind != R_USB_FORGET && cv.rows[cv.sel].kind != R_HIST_CLEAR && cv.rows[cv.sel].kind != R_QUEUE_CLEAR && cv.rows[cv.sel].kind != R_HOME_LBALL && cv.rows[cv.sel].kind != R_HOME_UPDATEGET && cv.rows[cv.sel].kind != R_HOME_SHUPGET && cv.rows[cv.sel].kind != R_RADIO_REMOVE))) {
				cv.confirmDelete = false;
				for (Row& r : cv.rows) {
					if (r.kind == R_DELPLAYLIST) r.label = "Delete this playlist";
					if (r.kind == R_USB_FORGET) r.label = "Forget this drive";
					if (r.kind == R_HIST_CLEAR) r.label = "Clear the play history";
					if (r.kind == R_QUEUE_CLEAR) r.label = "Clear the queue";
					if (r.kind == R_HOME_LBALL) r.label = "Send the plays already in the history";
				}
			}
		}
		if (g_repRsUp.fire(d & BTN_RS_UP, h & BTN_RS_UP, dt, 0.35f, 0.09f)) libMove(-1);     // right stick up / down: move through the list (the playing queue, mostly)
		if (g_repRsDown.fire(d & BTN_RS_DOWN, h & BTN_RS_DOWN, dt, 0.35f, 0.09f)) libMove(+1);
		if (d & BTN_RS_RIGHT) { if (!onQueuePage()) libJumpLetter(+1); }
		if (d & BTN_RS_LEFT) { if (onQueuePage()) libClose(); else libJumpLetter(-1); }
		if (d & BTN_L3) {
			const View& cv = cur();
			if (cv.kind == PG_SHADERS) { // Shader list: L3 makes the highlighted shader the one that plays (the page stays open)
				if (cv.sel >= 0 && cv.sel < (int)cv.rows.size() && cv.rows[cv.sel].kind == R_SHADER) {
					const Row& r = cv.rows[cv.sel];
					g_shaderRequest = r.path;
					g_shaderRequestPreview = false;
					g_prev.lastAsked = r.path;
					g_prev.timer = 0.0f;         // no pending preview for this row
					g_prev.origin = r.path;       // the shader that comes back when the page is left (if you preview others after this)
					showToast("Now playing shader: " + r.label);
				}
			}
			else libQueueSelected(false);
		}
		if (d & BTN_A) libActivate(cur().sel);
		if (d & BTN_B) { if (onQueuePage() || onSongMenuDirect()) libClose(); else libBack(true); }
		if ((d & BTN_LEFT) && !eqConsumedLeftRight) libBack(false);
		if ((d & BTN_RIGHT) && !eqConsumedLeftRight && cur().sel < (int)cur().rows.size() && rowOpensSomething(cur().rows[cur().sel].kind)) libActivate(cur().sel);
		if (d & BTN_X) { if (!openSongMenuFromRow()) libPlaySelected(); }
		if (d & BTN_Y) libClose();
		if (d & BTN_L) libShowMenu();
		if (d & BTN_R) libJumpMusicFolder();
		if (d & BTN_ZL) player::prev();
		if (d & BTN_ZR) player::next();
		if (d & BTN_R3) libAddToPlaylistPicker();
	}
	else {
		res.consumedButtons = BTN_A | BTN_ZL | BTN_ZR | BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_Y | BTN_R3 | BTN_L3 | (g_info.open ? (BTN_B | BTN_X) : 0u);
		if (d & BTN_A) doAction(T_PLAY);
		if (d & BTN_ZL) player::prev();
		if (d & BTN_ZR) player::next();
		if (d & BTN_LEFT) player::seekBy(-10);
		if (d & BTN_RIGHT) player::seekBy(10);
		const bool lyrPage = lyricsPageVisible();
		if (lyrPage) { // Up / Down scroll the lyrics instead of changing the volume
			res.consumedButtons |= BTN_B;
			float dir = 0.0f;
			if (h & (BTN_UP | BTN_LS_UP)) dir -= 1.0f;
			if (h & (BTN_DOWN | BTN_LS_DOWN)) dir += 1.0f;
			g_lyr.scroll = fminf(fmaxf(g_lyr.scroll + dir * 640.0f * dt, 0.0f), lyricsMaxScroll());
			if (d & BTN_B) lyricsShow(false);
		}
		if (!lyrPage && g_repVol.fire(d & (BTN_UP | BTN_DOWN), h & (BTN_UP | BTN_DOWN), dt, 0.3f, 0.09f)) {
			const int dir = (h & BTN_UP) ? +1 : -1;
			player::setVolume(player::volume() + dir * 8);
			char buf[48];
			snprintf(buf, sizeof(buf), "Volume %d%%", player::volume() * 100 / 128);
			showToast(buf);
		}
		if (d & BTN_R3) doAction(T_MODE);
		if (d & BTN_L3) toggleInfo();
		if ((d & BTN_B) && g_info.open) { closeInfo(); queueShow(true); } // B: go to the queue (L3 closes the panel)
		if ((d & BTN_X) && g_info.open && player::hasTracks()) { const std::string p = player::currentSourcePath(); closeInfo(); libOpenSongMenu(p); } // go to the album / artist (a network song by its smb:// path)
		if (d & BTN_Y) { closeInfo(); libOpenNow(); }
	}

	// ---- network
	{
		std::string dir, err, msg;
		std::vector<smbnet::Entry> entries;
		bool ok = false;
		if (smbnet::pollList(dir, entries, err, ok)) netApplyList(dir, ok, entries, err);
		if (smbnet::takeError(msg)) showToast(msg);
		if (player::isLoading()) g_hudTimer = fmaxf(g_hudTimer, 1.5f); // keep the "Downloading" note on screen
	}

	// ---- Shaders page: the highlighted shader plays as a preview; the one that was showing returns when the page is left
	{
		const bool onPage = g_lib.open && g_lib.mode == M_MENU && !g_lib.stack.empty() && g_lib.stack.back().kind == PG_SHADERS;
		if (onPage) {
			View& pv = g_lib.stack.back();
			if (!g_prev.active) {
				g_prev = ShaderPreview();
				g_prev.active = true;
				if (g_shList && g_shCur && *g_shCur >= 0 && *g_shCur < (int)g_shList->size()) g_prev.origin = (*g_shList)[*g_shCur];
				g_prev.lastAsked = g_prev.origin;
				g_prev.lastSel = pv.sel;
			}
			if (pv.sel != g_prev.lastSel) { g_prev.lastSel = pv.sel; g_prev.timer = 0.30f; } // wait until the selection rests, so scrolling does not load a shader at every step
			if (g_prev.timer > 0.0f) {
				g_prev.timer -= dt;
				if (g_prev.timer <= 0.0f && pv.sel >= 0 && pv.sel < (int)pv.rows.size() && pv.rows[pv.sel].kind == R_SHADER) {
					const std::string& p = pv.rows[pv.sel].path;
					if (p != g_prev.lastAsked) { g_prev.lastAsked = p; g_shaderRequest = p; g_shaderRequestPreview = true; }
				}
			}
		}
		else if (g_prev.active) { // the page was left
			if (!g_prev.keep && !g_prev.origin.empty() && g_prev.lastAsked != g_prev.origin) { g_shaderRequest = g_prev.origin; g_shaderRequestPreview = true; } // put the old one back
			g_prev = ShaderPreview();
		}
	}

	// ---- USB drives: connected / removed
	{
		static uint32_t lastStamp = 0;
		static size_t lastCount = 0;
		const uint32_t stamp = usbdrive::changeCounter();
		if (stamp != lastStamp) {
			lastStamp = stamp;
			const std::vector<usbdrive::Drive> now = usbdrive::drives();
			if (now.size() > lastCount) showToast("USB drive connected: " + now.back().name);
			else if (now.size() < lastCount) showToast("USB drive removed");
			lastCount = now.size();
			if (!g_lib.stack.empty()) g_lib.stack[0].dirty = true; // the menu page shows the drive name
			if (g_lib.mode == M_MENU && !g_lib.stack.empty() && g_lib.stack.back().kind == PG_USB) { // redraw the USB page
				View& uv = g_lib.stack.back();
				const int sel = uv.sel;
				uv = makeUsbView();
				uv.sel = std::min(std::max(sel, 0), (int)uv.rows.size() - 1);
				clampScroll(uv);
				uv.scrollDisp = uv.scroll;
			}
			if (g_lib.mode == M_MENU && !g_lib.stack.empty() && (g_lib.stack.back().kind == PG_USBLIBS || g_lib.stack.back().kind == PG_USBHOME)) { // "connected" / "not connected"
				View& tv = g_lib.stack.back();
				const int sel = tv.sel;
				const std::string id = tv.driveId;
				tv = (tv.kind == PG_USBLIBS) ? makeUsbLibsView() : makeUsbHome(id);
				tv.sel = std::min(std::max(sel, 0), (int)tv.rows.size() - 1);
				clampScroll(tv);
				tv.scrollDisp = tv.scroll;
			}
			if (g_lib.mode == M_FOLDERS && usbdrive::isUsbPath(g_lib.dir) && !usbdrive::isMounted(g_lib.dir)) libShowMenu(); // browsing a drive that is gone
		}
	}

	// ---- lyrics
	lyricsRefresh();
	if (g_lyr.wanted && !g_lyr.data.found && !g_lyr.forPath.empty() && g_lyr.onlineFor != g_lyr.forPath &&
		player::configInt("online_lyrics", 0) && player::hasTracks() && !player::isLoading()) {
		g_lyr.onlineFor = g_lyr.forPath; // one lookup per song
		lrclib::request(g_lyr.forPath, player::duration());
		showToast("Searching for lyrics online...");
	}
	{
		lrclib::Result lr;
		if (lrclib::poll(lr) && lr.path == g_lyr.forPath && !g_lyr.data.found) {
			lyrics::Lyrics got;
			if (lr.found && lyrics::fromText(lr.text, got, "lrclib.net")) {
				g_lyr.data = got;
				g_lyr.data.file = lrclib::cacheFileForSong(g_lyr.forPath); // saved by the lookup
				g_lyr.linePos = 0.0f;
				g_lyr.scroll = 0.0f;
				showToast(got.timed ? "Lyrics found online" : "Lyrics found online (without timing, so shown as a page)");
			}
			else showToast(lr.found ? "The lyrics found online could not be read" : (lr.error.empty() ? "No lyrics found online" : lr.error));
		}
	}
	{
		const bool timedShown = lyricsTimedVisible(), pageShown = lyricsPageVisible();
		g_lyr.alpha += (((timedShown || pageShown) ? 1.0f : 0.0f) - g_lyr.alpha) * fminf(1.0f, dt * 8.0f);
		if (timedShown) {
			const bool running = player::isPlaying() || player::isPaused();
			const int idx = running ? lyrics::lineAt(g_lyr.data, player::position()) : -1;
			g_lyr.linePos += ((float)idx - g_lyr.linePos) * fminf(1.0f, dt * 9.0f);
		}
	}

	// ---- animation
	const float target = (g_hudTimer > 0.0f && !g_lib.open && !g_info.open && !lyricsPageVisible()) ? 1.0f : 0.0f;
	g_hudAlpha += (target - g_hudAlpha) * fminf(1.0f, dt * 9.0f);
	g_lib.slide += ((g_lib.open ? 1.0f : 0.0f) - g_lib.slide) * fminf(1.0f, dt * 12.0f);
	if (fabsf(g_lib.slide - (g_lib.open ? 1.0f : 0.0f)) < 0.003f) g_lib.slide = g_lib.open ? 1.0f : 0.0f;
	g_info.slide += ((g_info.open ? 1.0f : 0.0f) - g_info.slide) * fminf(1.0f, dt * 12.0f);
	if (fabsf(g_info.slide - (g_info.open ? 1.0f : 0.0f)) < 0.003f) g_info.slide = g_info.open ? 1.0f : 0.0f;
	if (g_info.open && (player::currentPath() != g_info.forPath || (player::isRadio() && radio::titleCounter() != g_info.radioStamp))) infoLoad(); // another track started (or a station sends another song title)
	if (!g_info.open && g_info.slide == 0.0f && g_coverTex) infoFreeCover();  // panel is gone: release the cover
	if (!(g_lib.open && g_touchOwned && g_touchMoved && g_touchTarget == T_LIST)) {
		View& cv = cur();
		cv.scrollDisp += (cv.scroll - cv.scrollDisp) * fminf(1.0f, dt * 16.0f);
	}
	if (g_lib.open) libRefreshHome();

	g_prevTouching = in.touching;
	return res;
}

// The public update(): the QR panel (when it is open) takes the buttons and the touch, and the rest of the UI is updated without them.
Result update(const Input& raw) {
	static bool prevRawTouch = false;
	static bool tapOnPanel = false;
	const float dt = fminf(fmaxf(raw.dt, 0.0f), 0.1f);
	Input in = raw;
	const bool qrWasOpen = g_qrOpen;
	if (g_qrOpen) {
		const std::string now = remote::address();
		if (now.empty()) { g_qrOpen = false; showToast("The web remote stopped"); }
		else if (now != g_qrText && qrdisplay::encode(now, g_qr)) g_qrText = now; // the address changed: the code follows
		if (raw.touching && !prevRawTouch) tapOnPanel = true;
		const bool tapEnded = !raw.touching && prevRawTouch && tapOnPanel;
		if (tapEnded || (raw.down & (BTN_A | BTN_B | BTN_X | BTN_Y))) g_qrOpen = false;
		if (!raw.touching) tapOnPanel = false;
		in.down = 0;
		in.held = 0;
		in.touching = false;
	}
	prevRawTouch = raw.touching;
	const float target = g_qrOpen ? 1.0f : 0.0f;
	g_qrFade += (target - g_qrFade) * fminf(1.0f, dt * 14.0f);
	if (fabsf(g_qrFade - target) < 0.01f) g_qrFade = target;
	Result res = updateMain(in);
	if (qrWasOpen || g_qrOpen) { // (also the frame it closes in: the press that closed it is not for anyone else)
		res.consumedButtons = 0xFFFFFFFFu;
		res.consumedTouch = true;
	}
	return res;
}

// ============================================================================ drawing
namespace {

void drawHud() {
	if (g_hudAlpha < 0.01f) return;
	g_alpha = g_hudAlpha;

	rrectGrad(0, HUD_TOP - 70, (float)g_w, g_h - (HUD_TOP - 70), 0, { 0, 0, 0, 0 }, { 0.01f, 0.02f, 0.04f, 0.92f });

	const bool has = player::hasTracks();
	const bool playing = player::isPlaying();
	const bool seekable = player::canSeek();
	const double dur = player::duration();

	// title + subtitle
	std::string title = has ? player::title() : "No music found";
	if (title.empty()) title = "Nothing playing";
	drawText(SZ_TITLE, 60, 494, title, C_WHITE, 940);
	const std::string sub = has ? player::subtitle() : "Press Y (or tap Library) to choose a music folder";
	drawText(SZ_NORMAL, 60, 494 + g_fontH[SZ_TITLE] + 2, sub, C_DIM, 940);

	// queue counter + play mode
	if (has) {
		char buf[48];
		snprintf(buf, sizeof(buf), "%d / %d", player::queueIndex() + 1, player::queueSize());
		drawText(SZ_SMALL, 1135, 500, buf, C_DIM, 0, RIGHT);
	}
	{
		static const Icon modeIcon[player::MODE_COUNT] = { IC_REPEAT, IC_SHUFFLE, IC_REPEAT1, IC_ONCE };
		const bool pr = pressed(T_MODE);
		if (pr) circle(1190, 532, 28, withA(C_WHITE, 0.15f));
		drawIcon(modeIcon[player::mode()], 1190, 532, 40,
			player::mode() == player::MODE_REPEAT_ALL ? C_DIM : C_ACCENT);
	}

	// progress bar
	const bool dragging = g_touchOwned && g_touching && g_touchTarget == T_SEEK && !g_lib.open;
	double pos = player::position();
	float frac = (dur > 0.0) ? (float)fminf(1.0, pos / dur) : 0.0f;
	if (dragging) { frac = g_seekFrac; pos = frac * dur; }
	rrect(BAR_X0, BAR_Y - 4, BAR_X1 - BAR_X0, 8, 4, withA(C_WHITE, 0.20f));
	if (frac > 0.0f) rrect(BAR_X0, BAR_Y - 4, fmaxf(8.0f, (BAR_X1 - BAR_X0) * frac), 8, 4, C_ACCENT);
	if (has && (dur > 0.0 || playing)) circle(BAR_X0 + (BAR_X1 - BAR_X0) * frac, BAR_Y, dragging ? 13.0f : 9.0f, C_WHITE);
	drawText(SZ_SMALL, BAR_X0 - 14, BAR_Y - g_fontH[SZ_SMALL] * 0.5f, fmtTime(pos), C_DIM, 0, RIGHT);
	drawText(SZ_SMALL, BAR_X1 + 14, BAR_Y - g_fontH[SZ_SMALL] * 0.5f, dur > 0.0 ? fmtTime(dur) : player::isRadio() ? "LIVE" : "--:--", dur > 0.0 || !player::isRadio() ? C_DIM : C_ACCENT);

	// (i) chip: tap for track info (L3 on the controller)
	circle(1198, 587, 15, withA(C_WHITE, 0.12f));
	drawText(SZ_SMALL, 1198, 587 - g_fontH[SZ_SMALL] * 0.5f, "i", C_WHITE, 0, CENTER);

	// auto-change visualisation chip (equaliser bars; shows the interval when enabled)
	{
		const bool on = g_autoSecs > 0;
		const bool pr = g_touching && g_touchOwned && !g_lib.open && g_touchTarget == T_AUTO;
		circle(1130, 584, 15, withA(C_WHITE, pr ? 0.28f : (on ? 0.22f : 0.12f)));
		drawIcon(IC_VIZ, 1130, 584, 20, on ? C_ACCENT : C_DIM);
		if (on) {
			const std::string t = (g_autoSecs >= 120) ? std::to_string(g_autoSecs / 60) + "m" : std::to_string(g_autoSecs) + "s";
			drawText(SZ_SMALL, 1108, 584 - g_fontH[SZ_SMALL] * 0.5f, t, C_ACCENT, 0, RIGHT);
		}
	}

	// a network song is being downloaded before it can play
	if (player::isLoading()) {
		const float p = player::loadProgress();
		const std::string label = p >= 0.0f ? "Downloading " + std::to_string((int)(p * 100.0f)) + "%" : std::string("Downloading...");
		const float w = textWidth(SZ_SMALL, label) + 28.0f, h = 30.0f, left = 60.0f, cy = 584.0f;
		rrect(left, cy - h * 0.5f, w, h, h * 0.5f, withA(C_ACCENT, 0.20f));
		drawText(SZ_SMALL, left + 14.0f, cy - g_fontH[SZ_SMALL] * 0.5f, label, C_ACCENT);
	}

	// sleep timer: only shown while one is running (counts down, or says it waits for the end of the track)
	if (player::sleepActive()) {
		std::string label;
		if (player::sleepAtTrackEnd()) label = "Sleep: after this track";
		else {
			const int secs = player::sleepSecondsLeft();
			char buf[32];
			if (secs >= 3600) snprintf(buf, sizeof(buf), "%dh %02dm", secs / 3600, (secs % 3600) / 60);
			else snprintf(buf, sizeof(buf), "%d:%02d", secs / 60, secs % 60);
			label = std::string(player::sleepFading() ? "Sleep: fading " : "Sleep: ") + buf;
		}
		const float w = textWidth(SZ_SMALL, label) + 28.0f, h = 30.0f, right = 1042.0f, cy = 584.0f;
		rrect(right - w, cy - h * 0.5f, w, h, h * 0.5f, withA(C_ACCENT, 0.20f));
		drawText(SZ_SMALL, right - w + 14.0f, cy - g_fontH[SZ_SMALL] * 0.5f, label, C_ACCENT);
	}

	// transport buttons
	struct B { Target t; float cx; Icon ic; float r, isz; bool enabled; };
	const B btns[] = {
		{ T_PREV, 470, IC_PREV, 30, 34, has },
		{ T_REW,  560, IC_REW,  30, 36, seekable },
		{ T_PLAY, 650, playing ? IC_PAUSE : IC_PLAY, 40, 46, true },
		{ T_FFW,  740, IC_FFW,  30, 36, seekable },
		{ T_NEXT, 830, IC_NEXT, 30, 34, has },
	};
	for (const B& b : btns) {
		const bool pr = pressed(b.t);
		const float k = b.enabled ? 1.0f : 0.35f;
		if (b.t == T_PLAY) {
			circle(b.cx, ROW_BTN_Y, b.r + (pr ? -2.0f : 0.0f), withA(C_ACCENT, pr ? 0.75f : 1.0f));
			drawIcon(b.ic, b.cx + (b.ic == IC_PLAY ? 2.0f : 0.0f), ROW_BTN_Y, b.isz, C_WHITE);
		}
		else {
			circle(b.cx, ROW_BTN_Y, b.r, withA(C_WHITE, (pr ? 0.28f : 0.10f) * k));
			drawIcon(b.ic, b.cx, ROW_BTN_Y, b.isz, withA(C_WHITE, k));
		}
	}

	// library button
	{
		const bool pr = pressed(T_LIB);
		rrect(50, ROW_BTN_Y - 28, 200, 56, 28, withA(C_WHITE, pr ? 0.28f : 0.10f));
		drawIcon(IC_FOLDER, 84, ROW_BTN_Y, 30, C_WHITE);
		drawText(SZ_NORMAL, 110, ROW_BTN_Y - g_fontH[SZ_NORMAL] * 0.5f, "Library", C_WHITE);
		drawText(SZ_SMALL, 232, ROW_BTN_Y - g_fontH[SZ_SMALL] * 0.5f, "Y", C_ACCENT, 0, RIGHT);
	}

	// volume
	{
		const float vf = player::volume() / 128.0f;
		drawIcon(IC_SPEAKER, 1038, ROW_BTN_Y, 34, C_DIM);
		rrect(VOL_X0, ROW_BTN_Y - 4, VOL_X1 - VOL_X0, 8, 4, withA(C_WHITE, 0.20f));
		if (vf > 0.0f) rrect(VOL_X0, ROW_BTN_Y - 4, fmaxf(8.0f, (VOL_X1 - VOL_X0) * vf), 8, 4, C_ACCENT);
		circle(VOL_X0 + (VOL_X1 - VOL_X0) * vf, ROW_BTN_Y, pressed(T_VOL) ? 12.0f : 8.0f, C_WHITE);
	}
}

void drawLibrary() {
	if (g_lib.slide < 0.01f) return;
	const float e = 1.0f - powf(1.0f - g_lib.slide, 3.0f);
	const float px = -(1.0f - e) * LIB_W;
	g_alpha = fminf(1.0f, e * 1.4f);
	View& v = cur();

	rrectGrad(px, 0, LIB_W, (float)g_h, 0, C_PANEL_TOP, C_PANEL_BOT);
	rrect(px + LIB_W - 2, 0, 2, (float)g_h, 0, withA(C_ACCENT, 0.8f));

	// rows
	const std::string& playingPath = player::currentPath();
	const bool trackActive = player::isPlaying() || player::isPaused();
	const Color folderYellow = { 1.0f, 0.82f, 0.35f, 1.0f };
	for (size_t i = 0; i < v.rows.size(); i++) {
		const float y = listTop() + i * ROW_H - v.scrollDisp;
		if (y + ROW_H < listTop() - 2 || y > listBottom() + 2) continue;
		const Row& r = v.rows[i];
		const bool sel = ((int)i == v.sel);
		const bool isMusicFolder = (r.kind == R_DIR && r.path == player::musicFolder()) ||
			(r.kind == R_SETDIR && g_lib.dir == player::musicFolder());
		const bool isPlaying = ((r.kind == R_FILE || r.kind == R_TRACK) && trackActive && r.path == playingPath);

		// A separator is a full-width, non-interactive divider. If it has a
		// label, leave a gap in the line and centre the section heading there.
		if (r.kind == R_SEPARATOR) {
			const float lineY = y + ROW_H * 0.5f;
			const float lineL = px + 36.0f;
			const float lineR = px + LIB_W - 36.0f;
			const Color lineCol = withA(C_WHITE, 0.20f);
			if (r.label.empty()) {
				rrect(lineL, lineY, lineR - lineL, 1.5f, 0, lineCol);
			} else {
				const float headingW = textWidth(SZ_SMALL, r.label);
				const float centreX = px + LIB_W * 0.5f;
				const float gap = 12.0f;
				const float leftEnd = centreX - headingW * 0.5f - gap;
				const float rightStart = centreX + headingW * 0.5f + gap;
				if (leftEnd > lineL) rrect(lineL, lineY, leftEnd - lineL, 1.5f, 0, lineCol);
				if (rightStart < lineR) rrect(rightStart, lineY, lineR - rightStart, 1.5f, 0, lineCol);
				drawText(SZ_SMALL, centreX, lineY - g_fontH[SZ_SMALL] * 0.5f, r.label, C_DIM, headingW + 4.0f, CENTER);
			}
			continue;
		}

		if (sel) {
			rrect(px + 10, y + 3, LIB_W - 26, ROW_H - 6, 10, withA(C_ACCENT, 0.28f));
			rrect(px + 10, y + 10, 4, ROW_H - 20, 2, C_ACCENT);
		}
		Icon ic = IC_NOTE;
		Color iconCol = C_WHITE, textCol = C_WHITE;
		switch (r.kind) {
		case R_UP: ic = IC_UP; iconCol = textCol = C_DIM; break;
		case R_BACK: ic = IC_BACK; iconCol = textCol = C_DIM; break;
		case R_PLAYDIR: case R_PLAYALL: ic = IC_PLAY; iconCol = textCol = C_ACCENT; break;
		case R_SAVEQUEUE: case R_NEWPLAYLIST: case R_QUEUEALL: case R_QUEUEDIR: ic = IC_PLAYLIST; iconCol = textCol = C_ACCENT; break;
		case R_PICKPLAYLIST: ic = IC_PLAYLIST; iconCol = C_ACCENT; break;
		case R_RENAMEPLAYLIST: ic = IC_PLAYLIST; iconCol = textCol = C_ACCENT; break;
		case R_DELPLAYLIST: case R_USB_FORGET: { const Color red = { 1.0f, 0.45f, 0.45f, 1.0f }; ic = IC_CLOSE; iconCol = red; textCol = red; break; }
		case R_SETDIR: ic = IC_STAR; iconCol = textCol = isMusicFolder ? C_ACCENT : C_DIM; break;
		case R_DIR: ic = isMusicFolder ? IC_STAR : IC_FOLDER; iconCol = isMusicFolder ? C_ACCENT : folderYellow; break;
		case R_FILE: case R_TRACK: ic = isPlaying ? IC_PLAY : IC_NOTE; iconCol = textCol = isPlaying ? C_ACCENT : C_WHITE; break;
		case R_HOME_FOLDERS: ic = IC_FOLDER; iconCol = folderYellow; break;
		case R_HOME_ALBUMS: case R_ALBUM: case R_SMB_ALBUMS: case R_USB_ALBUMS: ic = IC_ALBUM; iconCol = C_ACCENT; break;
		case R_HOME_ARTISTS: case R_ARTIST: case R_SMB_ARTISTS: case R_USB_ARTISTS: ic = IC_ARTIST; iconCol = C_ACCENT; break;
		case R_HOME_GENRES: case R_GENRE: case R_SMB_GENRES: case R_USB_GENRES: ic = IC_GENRE; iconCol = C_ACCENT; break;
		case R_SMB_PLAYLISTS: case R_USB_PLAYLISTS: ic = IC_PLAYLIST; iconCol = C_ACCENT; break;
		case R_HOME_PLAYLISTS: case R_PLAYLIST: ic = IC_PLAYLIST; iconCol = C_ACCENT; break;
		case R_HOME_NETWORK: case R_HOME_SMB: case R_HOME_USBLIB: case R_USBLIB_DRIVE: ic = IC_FOLDER; iconCol = C_ACCENT; break;
		case R_HOME_RADIO: ic = IC_VIZ; iconCol = C_ACCENT; break;
		case R_RADIO_STATION: ic = IC_PLAY; iconCol = C_ACCENT; break;
		case R_RADIO_ADD: case R_RADIO_RENAME: ic = IC_PLAYLIST; iconCol = C_ACCENT; break;
		case R_RADIO_REMOVE: ic = IC_PLAYLIST; iconCol = C_DIM; break;
		case R_NETDIR: ic = IC_FOLDER; iconCol = folderYellow; break;
		case R_NETSETTINGS: ic = IC_VIZ; iconCol = C_ACCENT; break;
		case R_NETFIELD: ic = IC_VIZ; iconCol = C_DIM; break;
		case R_NETSCAN: ic = IC_VIZ; iconCol = smbscan::running() ? C_ACCENT : C_DIM; break;
		case R_FTPSETTINGS: ic = IC_FOLDER; iconCol = C_ACCENT; break;
		case R_FTPFIELD: ic = IC_VIZ; iconCol = C_DIM; break;
		case R_NETCONNECT: ic = IC_PLAY; iconCol = C_ACCENT; textCol = C_ACCENT; break;
		case R_HOME_USB: ic = IC_FOLDER; iconCol = C_ACCENT; break;
		case R_USBDRIVE: ic = IC_FOLDER; iconCol = folderYellow; break;
		case R_USBSCAN: ic = IC_VIZ; iconCol = usbscan::running() ? C_ACCENT : C_DIM; break;
		case R_USBEJECT: ic = IC_CLOSE; iconCol = textCol = C_DIM; break;
		case R_NETKEEP: ic = IC_STAR; iconCol = smbnet::keepCache() ? C_ACCENT : C_DIM; break;
		case R_HOME_ALL: case R_SMB_ALL: case R_USB_ALL: ic = IC_NOTE; iconCol = C_ACCENT; break;
		case R_HOME_AUTO: ic = IC_VIZ; iconCol = g_autoSecs ? C_ACCENT : C_DIM; break;
		case R_HOME_SEARCH: case R_SMB_SEARCH: case R_USB_SEARCH: ic = IC_NOTE; iconCol = C_ACCENT; break;
		case R_SONG_PLAYNEXT: ic = IC_PLAY; iconCol = C_ACCENT; break;
		case R_SONG_LOVE: ic = IC_NOTE; iconCol = C_ACCENT; break;
		case R_SONG_REMOVE: case R_QUEUE_CLEAR: { const Color red = { 1.0f, 0.45f, 0.45f, 1.0f }; ic = IC_CLOSE; iconCol = red; textCol = red; break; }
		case R_QUEUE_SAVE: ic = IC_PLAYLIST; iconCol = textCol = C_ACCENT; break;
		case R_SONG_SCAN: ic = IC_VIZ; iconCol = C_ACCENT; break;
		case R_SONG_FOLDER: ic = IC_FOLDER; iconCol = C_ACCENT; break;
		case R_SONG_ALBUM: ic = IC_ALBUM; iconCol = C_ACCENT; break;
		case R_SONG_ARTIST: ic = IC_ARTIST; iconCol = C_ACCENT; break;
		case R_HIST_CLEAR: { const Color red = { 1.0f, 0.45f, 0.45f, 1.0f }; ic = IC_CLOSE; iconCol = red; textCol = red; break; }
		case R_HOME_RECENT: ic = IC_NOTE; iconCol = C_ACCENT; break;
		case R_HOME_RECENTADD: ic = IC_NOTE; iconCol = C_ACCENT; break;
		case R_HOME_RECENTN: ic = IC_VIZ; iconCol = C_ACCENT; break;
		case R_HOME_MOST: ic = IC_STAR; iconCol = C_ACCENT; break;
		case R_HOME_LBON: ic = IC_VIZ; iconCol = scrobble::serviceOn() ? C_ACCENT : C_DIM; break;
		case R_HOME_LBTOKEN: ic = IC_VIZ; iconCol = scrobble::token().empty() ? C_DIM : C_ACCENT; break;
		case R_HOME_LBNOW: ic = IC_VIZ; iconCol = player::configInt("lb_now", 1) ? C_ACCENT : C_DIM; break;
		case R_HOME_LBALL: ic = IC_VIZ; iconCol = C_ACCENT; break;
		case R_HOME_LFMON: ic = IC_VIZ; iconCol = lastfm::serviceOn() ? C_ACCENT : C_DIM; break;
		case R_HOME_LFMKEY: ic = IC_VIZ; iconCol = lastfm::apiKey().empty() ? C_DIM : C_ACCENT; break;
		case R_HOME_LFMSECRET: ic = IC_VIZ; iconCol = lastfm::apiSecret().empty() ? C_DIM : C_ACCENT; break;
		case R_HOME_LFMLOGIN: ic = IC_VIZ; iconCol = lastfm::signedIn() ? C_ACCENT : C_DIM; break;
		case R_HOME_LFMNOW: ic = IC_VIZ; iconCol = player::configInt("lfm_now", 1) ? C_ACCENT : C_DIM; break;
		case R_HOME_REMOTEON: ic = IC_VIZ; iconCol = remote::enabled() ? C_ACCENT : C_DIM; break;
		case R_HOME_REMOTEPORT: ic = IC_VIZ; iconCol = C_ACCENT; break;
		case R_HOME_REMOTEQR: ic = IC_VIZ; iconCol = remote::address().empty() ? C_DIM : C_ACCENT; break;
		case R_HOME_UPDATEGET: ic = IC_PLAY; iconCol = textCol = C_ACCENT; break;
		case R_HOME_SHUPGET: ic = IC_PLAY; iconCol = textCol = C_ACCENT; break;
		case R_HOME_SHUPCHK: ic = IC_VIZ; iconCol = !shaderupdate::enabled() ? C_DIM : shaderupdate::available() ? C_ACCENT : C_DIM; break;
		case R_HOME_UPDATECHK: ic = IC_VIZ; iconCol = !updatecheck::enabled() ? C_DIM : updatecheck::available() ? C_ACCENT : C_DIM; break;
		case R_HOME_IDLE: ic = IC_VIZ; iconCol = player::configInt("idle_secs", 0) > 0 ? C_ACCENT : C_DIM; break;
		case R_HOME_IDLEBL: ic = IC_VIZ; iconCol = player::configInt("idle_backlight", 0) ? C_ACCENT : C_DIM; break;
		case R_HOME_DOCKRES: ic = IC_VIZ; iconCol = player::configInt("docked_1080", 0) ? C_ACCENT : C_DIM; break;
		case R_HOME_LOGPLAYS: ic = IC_VIZ; iconCol = player::configInt("log_plays", 1) ? C_ACCENT : C_DIM; break;
		case R_QUEUE_NOW: ic = IC_PLAY; iconCol = textCol = C_ACCENT; break;
		case R_QUEUE_ITEM: ic = IC_NOTE; iconCol = textCol = C_WHITE; break;
		case R_QUEUE_LYRICS: ic = IC_NOTE; iconCol = C_ACCENT; break;
		case R_HOME_RSMODE: ic = IC_VIZ; iconCol = player::configInt("rs_queue", 0) ? C_ACCENT : C_DIM; break;
		case R_HOME_USBAUTO: ic = IC_VIZ; iconCol = usbscan::autoEnabled() ? C_ACCENT : C_DIM; break;
		case R_HOME_HIDENET: ic = IC_VIZ; iconCol = player::configInt("hide_net_offline", 0) ? C_ACCENT : C_DIM; break;
		case R_HOME_HUDTRACK: ic = IC_VIZ; iconCol = player::configInt("hud_on_track", 1) ? C_ACCENT : C_DIM; break;
		case R_HOME_SHFADE: ic = IC_VIZ; iconCol = player::configInt("shader_fade", 1) ? C_ACCENT : C_DIM; break;
		case R_HOME_SHTOAST: ic = IC_VIZ; iconCol = player::configInt("shader_toast", 1) ? C_ACCENT : C_DIM; break;
		case R_HOME_SETTINGS: ic = IC_VIZ; iconCol = C_ACCENT; break;
		case R_HOME_ONLINELYR: ic = IC_NOTE; iconCol = player::configInt("online_lyrics", 0) ? C_ACCENT : C_DIM; break;
		case R_SEARCHAGAIN: ic = IC_NOTE; iconCol = textCol = C_ACCENT; break;
		case R_HOME_SHADERS: ic = IC_STAR; iconCol = C_ACCENT; break;
		case R_HOME_SHORDER: ic = IC_SHUFFLE; iconCol = shaderpick::order() == shaderpick::ORDER_RANDOM ? C_ACCENT : C_DIM; break;
		case R_HOME_SHSCOPE: ic = IC_STAR; iconCol = shaderpick::scope() == shaderpick::SCOPE_FAVOURITES ? C_ACCENT : C_DIM; break;
		case R_SHADER: {
			const bool fav = shaderpick::isFavourite(r.path);
			ic = fav ? IC_STAR : IC_VIZ;
			iconCol = fav ? C_ACCENT : C_DIM;
			if (g_shList && g_shCur && *g_shCur >= 0 && *g_shCur < (int)g_shList->size() && (*g_shList)[*g_shCur] == r.path) textCol = C_ACCENT; // the one showing now
			break;
		}
		case R_HOME_SLEEPACT: ic = IC_CLOSE; iconCol = C_DIM; break;
		case R_HOME_SLEEP: ic = IC_PAUSE; iconCol = player::sleepActive() ? C_ACCENT : C_DIM; break;
				case R_HOME_EQ: case R_EQ_PRESET:
			ic = IC_EQ;
			iconCol = equalizer::bypass() ? C_DIM : C_ACCENT;
			break;
		case R_EQ_BYPASS:
			ic = IC_EQ;
			iconCol = textCol = equalizer::bypass() ? C_DIM : C_ACCENT;
			break;
		case R_EQ_BAND0: case R_EQ_BAND1: case R_EQ_BAND2: case R_EQ_BAND3: case R_EQ_BAND4:
		case R_EQ_BAND5: case R_EQ_BAND6: case R_EQ_BAND7: case R_EQ_BAND8: case R_EQ_BAND9:
			ic = IC_EQ;
			iconCol = (equalizer::gain(r.ref) == 0) ? C_DIM : C_ACCENT;
			break;
		case R_HOME_RESUME: ic = IC_PLAY; iconCol = player::configInt("resume_play", 0) ? C_ACCENT : C_DIM; break; // blue when the music keeps playing on launch
		case R_HOME_RESCAN: ic = IC_REPEAT; iconCol = C_DIM; textCol = C_DIM; break;
		case R_SEPARATOR: break; // Handled above as a divider; no icon is drawn.
		}
		if (sel && textCol.r == C_DIM.r) textCol = C_WHITE;
		drawIcon(ic, px + 52, y + ROW_H * 0.5f, 30, iconCol);

		float subW = 0;
		if (!r.sub.empty()) { // dim text on the right
			// at most 230 px, but a row with a short name gives its value all the room the name leaves free
			// (so a long value such as the web remote's http://192.168.1.50:8080 is not cut off)
			const float subCap = fmaxf(230.0f, LIB_W - 84.0f - 40.0f - 18.0f - 8.0f - textWidth(SZ_NORMAL, r.label));
			subW = fminf(textWidth(SZ_SMALL, r.sub), subCap);
			drawText(SZ_SMALL, px + LIB_W - 40, y + (ROW_H - g_fontH[SZ_SMALL]) * 0.5f, r.sub, C_DIM, subCap, RIGHT);
		}
		const bool eqBandRow = r.kind >= R_EQ_BAND0 && r.kind < (RowKind)(R_EQ_BAND0 + equalizer::BAND_COUNT);
		drawText(SZ_NORMAL, px + 84, y + (ROW_H - g_fontH[SZ_NORMAL]) * 0.5f, r.label, textCol, eqBandRow ? 100.0f : (LIB_W - 84 - 40 - (subW > 0 ? subW + 18 : 0)));
		if (eqBandRow) { // the band's slider: a track with a mark at 0 dB, a coloured bar to the knob, and the knob
			const float x0 = px + EQ_TRACK_X0, x1 = px + EQ_TRACK_X1, cy = y + ROW_H * 0.5f;
			const int g = equalizer::gain(r.ref);
			const float frac = (float)(g - equalizer::MIN_DB) / (float)(equalizer::MAX_DB - equalizer::MIN_DB);
			const float kx = x0 + frac * (x1 - x0), zx = x0 + 0.5f * (x1 - x0);
			rrect(x0, cy - 3.0f, x1 - x0, 6.0f, 3.0f, withA(C_WHITE, 0.16f));
			rrect(zx - 1.0f, cy - 9.0f, 2.0f, 18.0f, 1.0f, withA(C_WHITE, 0.40f));
			if (g != 0) rrect(fminf(zx, kx), cy - 3.0f, fabsf(kx - zx), 6.0f, 3.0f, g > 0 ? C_ACCENT : Color{ 0.45f, 0.72f, 1.0f, 1.0f });
			circle(kx, cy, sel ? 12.0f : 10.0f, g == 0 ? withA(C_WHITE, 0.85f) : (g > 0 ? C_ACCENT : Color{ 0.45f, 0.72f, 1.0f, 1.0f }));
		}
	}
	if (v.empty) {
		const float y = listTop() + v.rows.size() * ROW_H - v.scrollDisp + 16;
		const int sz = (textWidth(SZ_NORMAL, v.emptyMsg) <= LIB_W - 60) ? SZ_NORMAL : SZ_SMALL;
		if (y < listBottom()) drawText(sz, px + LIB_W * 0.5f, y, v.emptyMsg, C_DIM, LIB_W - 60, CENTER);
	}

	// scrollbar
	if (maxScroll(v) > 0.0f) {
		const float total = v.rows.size() * ROW_H, lh = listHeight();
		const float thumbH = fmaxf(36.0f, lh * lh / total);
		const float thumbY = listTop() + (v.scrollDisp / maxScroll(v)) * (lh - thumbH);
		rrect(px + LIB_W - 10, thumbY, 4, thumbH, 2, withA(C_WHITE, 0.30f));
	}

	// header + footer cover partially scrolled rows
	const Color bar = { 0.015f, 0.025f, 0.05f, 0.97f };
	rrect(px, 0, LIB_W - 2, LIB_HEAD, 0, bar);
	rrect(px, listBottom(), LIB_W - 2, LIB_FOOT + 1.0f, 0, bar);
	rrect(px + 16, LIB_HEAD - 1, LIB_W - 36, 1, 0, withA(C_WHITE, 0.12f));

	std::string title = v.title, subtitle = v.subtitle;
	bool tail = false;
	if (g_lib.mode == M_FOLDERS) {
		title = "Folders";
		subtitle = g_lib.dir;
		if (g_lib.dir == player::musicFolder()) subtitle += "   (music folder)";
		tail = true;
	}
	drawText(SZ_TITLE, px + 36, 6, title, C_WHITE, LIB_W - 36 - 190);
	drawText(SZ_SMALL, px + 38, 60, subtitle, C_DIM, LIB_W - 250, LEFT, tail);

	const bool pressedHdr = g_touching && g_touchOwned && g_lib.open;
	circle(px + LIB_W - 172, 50, 26, withA(C_WHITE, (pressedHdr && g_touchTarget == T_MENU) ? 0.28f : 0.10f));
	drawIcon(IC_PLAYLIST, px + LIB_W - 172, 50, 28, C_WHITE);
	circle(px + LIB_W - 108, 50, 26, withA(C_WHITE, (pressedHdr && g_touchTarget == T_HOME) ? 0.28f : 0.10f));
	drawIcon(IC_STAR, px + LIB_W - 108, 50, 28, C_ACCENT);
	circle(px + LIB_W - 44, 50, 26, withA(C_WHITE, (pressedHdr && g_touchTarget == T_CLOSE) ? 0.28f : 0.10f));
	drawIcon(IC_CLOSE, px + LIB_W - 44, 50, 26, C_WHITE);

	// footer hints
	struct Hint { const char* key; const char* label; };
	const Hint hints[] = { {"A", "Open"}, {"B", "Back"}, {"X", "Play"}, {"Y", "Close"}, {"L", "Menu"}, {"R", "Music folder"} };
	float hx = px + 26;
	const float hy = listBottom() + (LIB_FOOT - g_fontH[SZ_SMALL]) * 0.5f;
	for (const Hint& hnt : hints) {
		hx += drawText(SZ_SMALL, hx, hy, hnt.key, C_ACCENT) + 6;
		hx += drawText(SZ_SMALL, hx, hy, hnt.label, C_DIM) + 16;
	}
}

std::string encodeUtf8(const std::vector<uint32_t>& cps) {
	std::string out;
	for (uint32_t cp : cps) {
		if (cp < 0x80) out += (char)cp;
		else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
		else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
		else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
	}
	return out;
}

// Word-wraps text into at most maxLines lines (the last one gets "..." if text is left over). Returns the height used.
float drawWrapped(int sz, float x, float y, float maxW, int maxLines, const std::string& text, Color c) {
	if (text.empty() || g_faces[sz].empty()) return 0;
	const std::vector<uint32_t> cps = decodeUtf8(text);
	std::vector<std::vector<uint32_t>> lines;
	std::vector<uint32_t> cur;
	float curW = 0;
	const float spaceW = (float)glyph(sz, ' ').adv;
	size_t i = 0;
	while (i < cps.size()) {
		size_t j = i;
		while (j < cps.size() && cps[j] != ' ') j++;           // word = [i, j)
		const float ww = cpsWidth(sz, cps, i, j);
		if (!cur.empty() && curW + spaceW + ww > maxW) { lines.push_back(cur); cur.clear(); curW = 0; }
		if (cur.empty() && ww > maxW) {                        // one very long word: break it up
			for (size_t k = i; k < j; k++) {
				const float cw = (float)glyph(sz, cps[k]).adv;
				if (curW + cw > maxW && !cur.empty()) { lines.push_back(cur); cur.clear(); curW = 0; }
				cur.push_back(cps[k]);
				curW += cw;
			}
		}
		else {
			if (!cur.empty()) { cur.push_back(' '); curW += spaceW; }
			cur.insert(cur.end(), cps.begin() + i, cps.begin() + j);
			curW += ww;
		}
		i = j;
		while (i < cps.size() && cps[i] == ' ') i++;
	}
	if (!cur.empty()) lines.push_back(cur);
	const bool truncated = (int)lines.size() > maxLines;
	if (truncated) lines.resize(maxLines);
	float yy = y;
	for (size_t l = 0; l < lines.size(); l++) {
		std::string line = encodeUtf8(lines[l]);
		if (truncated && l + 1 == lines.size()) line += "...";
		drawText(sz, x, yy, line, c, maxW);
		yy += g_fontH[sz];
	}
	return yy - y;
}

std::string fmtSize(uint64_t b) {
	char buf[32];
	if (b >= 1024ull * 1024 * 1024) snprintf(buf, sizeof(buf), "%.2f GB", b / 1073741824.0);
	else if (b >= 1024ull * 1024) snprintf(buf, sizeof(buf), "%.1f MB", b / 1048576.0);
	else snprintf(buf, sizeof(buf), "%.0f KB", b / 1024.0);
	return buf;
}

void drawInfo() {
	if (g_info.slide < 0.01f) return;
	const float e = 1.0f - powf(1.0f - g_info.slide, 3.0f);
	const float px = g_w - INFO_W * e;
	g_alpha = fminf(1.0f, e * 1.4f);
	const tags::TrackTags& t = g_info.t;

	rrectGrad(px, 0, INFO_W, (float)g_h, 0, C_PANEL_TOP, C_PANEL_BOT);
	rrect(px, 0, 2, (float)g_h, 0, withA(C_ACCENT, 0.8f));

	// header
	drawText(SZ_TITLE, px + 36, 6, "Track info", C_WHITE);
	drawText(SZ_SMALL, px + 38, 60, player::baseName(g_info.shownPath), C_DIM, INFO_W - 160);
	const bool closeP = g_touching && g_touchOwned && g_info.open && g_touchTarget == T_CLOSE;
	drawText(SZ_SMALL, px + INFO_W - 92, 10, "X   Go to album / artist", C_ACCENT, 0, RIGHT);
	drawText(SZ_SMALL, px + INFO_W - 92, 10 + g_fontH[SZ_SMALL] + 4.0f, "B   Go to queue", C_ACCENT, 0, RIGHT);
	circle(px + INFO_W - 44, 50, 26, withA(C_WHITE, closeP ? 0.28f : 0.10f));
	drawIcon(IC_CLOSE, px + INFO_W - 44, 50, 26, C_WHITE);
	rrect(px + 16, 99, INFO_W - 32, 1, 0, withA(C_WHITE, 0.12f));

	// cover art (or a placeholder)
	const float cx0 = px + 36, cy0 = 122, cs = 220;
	if (g_coverTex && g_info.coverW > 0) {
		const float sc = cs / (float)std::max(g_info.coverW, g_info.coverH);
		const float w = g_info.coverW * sc, h = g_info.coverH * sc;
		coverQuad(cx0 + (cs - w) * 0.5f, cy0 + (cs - h) * 0.5f, w, h, 10);
	}
	else {
		rrect(cx0, cy0, cs, cs, 12, withA(C_WHITE, 0.06f));
		drawIcon(IC_NOTE, cx0 + cs * 0.5f, cy0 + cs * 0.5f, 96, withA(C_WHITE, 0.25f));
	}

	// headline: title, artist, album
	const std::string title = !t.title.empty() ? t.title : player::title();
	const float hx = cx0 + cs + 28, hw = INFO_W - (hx - px) - 30;
	float hy = cy0;
	hy += drawWrapped(SZ_TITLE, hx, hy, hw, 2, title, C_WHITE) + 8;
	if (!t.artist.empty()) hy += drawWrapped(SZ_NORMAL, hx, hy, hw, 1, t.artist, C_ACCENT) + 2;
	if (!t.album.empty()) drawWrapped(SZ_NORMAL, hx, hy, hw, 1, t.album, C_DIM);

	// details: tags on the left, file info on the right
	struct R { std::string k, v; };
	std::vector<R> left, right;
	auto add = [](std::vector<R>& v, const char* k, const std::string& val) { if (!val.empty()) v.push_back({ k, val }); };
	add(left, "Album artist", t.albumArtist);
	add(left, "Composer", t.composer);
	add(left, "Track", t.track);
	add(left, "Disc", t.disc);
	add(left, "Year", t.year);
	add(left, "Genre", t.genre);
	if (!g_lyr.data.file.empty() && g_lyr.forPath == player::currentPath()) add(left, "Lyrics file", player::baseName(g_lyr.data.file)); // which .lrc file the lyrics come from (to find it on a computer)
	add(left, "Comment", t.comment);

	char buf[64];
	add(right, "Format", t.format);
	add(right, "Tags", t.tagType.empty() ? "none" : t.tagType);
	if (t.bitrateKbps > 0) {
		snprintf(buf, sizeof(buf), t.vbr ? "VBR avg %d kbps" : "%d kbps", t.bitrateKbps);
		add(right, "Bitrate", buf);
	}
	if (t.sampleRate > 0) {
		snprintf(buf, sizeof(buf), "%g kHz", t.sampleRate / 1000.0);
		add(right, "Sample rate", buf);
	}
	if (t.channels > 0) {
		if (t.channels == 1) add(right, "Channels", "Mono");
		else if (t.channels == 2) add(right, "Channels", "Stereo");
		else { snprintf(buf, sizeof(buf), "%d channels", t.channels); add(right, "Channels", buf); }
	}
	if (t.bitsPerSample > 0) { snprintf(buf, sizeof(buf), "%d-bit", t.bitsPerSample); add(right, "Bit depth", buf); }
	{
		const double dur = player::duration();
		const bool active = (g_info.forPath == player::currentPath()) && (player::isPlaying() || player::isPaused());
		std::string len = dur > 0.0 ? fmtTime(dur) : player::isRadio() ? "live" : "--:--";
		if (active) len = fmtTime(player::position()) + " / " + len;
		add(right, "Length", len);
	}
	if (t.fileSize > 0) add(right, "Size", fmtSize(t.fileSize));

	const float colL = px + 36, colR = px + 396, labelW = 132, rowH = 29, top = 396;
	drawText(SZ_SMALL, colL, 364, "TAGS", C_ACCENT);
	drawText(SZ_SMALL, colR, 364, "FILE", C_ACCENT);
	rrect(colL, 390, 340, 1, 0, withA(C_WHITE, 0.10f));
	rrect(colR, 390, 330, 1, 0, withA(C_WHITE, 0.10f));
	if (left.empty()) drawText(SZ_SMALL, colL, top + 4, "No tags in this file", C_DIM);
	for (size_t i = 0; i < left.size(); i++) {
		const float y = top + 4 + i * rowH;
		drawText(SZ_SMALL, colL, y, left[i].k, C_DIM);
		drawText(SZ_SMALL, colL + labelW, y, left[i].v, C_WHITE, 340 - labelW);
	}
	for (size_t i = 0; i < right.size(); i++) {
		const float y = top + 4 + i * rowH;
		drawText(SZ_SMALL, colR, y, right[i].k, C_DIM);
		drawText(SZ_SMALL, colR + labelW, y, right[i].v, C_WHITE, 330 - labelW);
	}
	drawText(SZ_SMALL, colL, 636, "Path", C_DIM);
	drawText(SZ_SMALL, colL + 62, 636, g_info.shownPath, C_WHITE, INFO_W - 36 - 62 - 30, LEFT, true);

	// footer
	const Color bar = { 0.015f, 0.025f, 0.05f, 0.97f };
	rrect(px + 2, g_h - 56.0f, INFO_W - 2, 56, 0, bar);
	struct Hint { const char* key; const char* label; };
	const Hint hints[] = { {"L3 / B", "Close"}, {"A", "Play/Pause"}, {"ZL / ZR", "Previous / Next"} };
	float fx = px + 36;
	const float fy = g_h - 56.0f + (56.0f - g_fontH[SZ_SMALL]) * 0.5f;
	for (const Hint& hnt : hints) {
		fx += drawText(SZ_SMALL, fx, fy, hnt.key, C_ACCENT) + 8;
		fx += drawText(SZ_SMALL, fx, fy, hnt.label, C_DIM) + 24;
	}
}

// Splits text into lines that fit in maxW. A "\n" in the text always starts a new line; long words are broken if they alone are too wide.
std::vector<std::string> wrapText(int sz, const std::string& text, float maxW) {
	std::vector<std::string> lines;
	size_t pos = 0;
	while (pos <= text.size()) {
		size_t nl = text.find('\n', pos);
		if (nl == std::string::npos) nl = text.size();
		const std::string para = text.substr(pos, nl - pos);
		pos = nl + 1;

		std::string line;
		size_t wp = 0;
		while (wp <= para.size()) {
			size_t sp = para.find(' ', wp);
			if (sp == std::string::npos) sp = para.size();
			std::string word = para.substr(wp, sp - wp);
			wp = sp + 1;
			if (word.empty() && sp != para.size()) continue;

			std::string trial = line.empty() ? word : line + " " + word;
			if (textWidth(sz, trial) <= maxW) { line = trial; continue; }
			if (!line.empty()) { lines.push_back(line); line.clear(); }
			// the word on its own: break it where it stops fitting (never inside a UTF-8 character)
			while (!word.empty() && textWidth(sz, word) > maxW) {
				size_t cut = 0;
				while (cut < word.size()) {
					size_t next = cut + 1;
					while (next < word.size() && ((unsigned char)word[next] & 0xC0) == 0x80) next++;
					if (textWidth(sz, word.substr(0, next)) > maxW) break;
					cut = next;
				}
				if (cut == 0) cut = 1; // a single character wider than the box: show it anyway
				lines.push_back(word.substr(0, cut));
				word = word.substr(cut);
			}
			line = word;
		}
		lines.push_back(line);
	}
	if (lines.empty()) lines.push_back(std::string());
	return lines;
}

// The QR code panel: a dark veil, and on it a white square (the code needs a white border of 4 squares, also on the dark screen)
// with the black squares drawn on top, then the address and a hint.
void drawQr() {
	if (g_qrFade < 0.01f || g_qr.size == 0) return;
	g_alpha = g_qrFade;
	rrect(0, 0, (float)g_w, (float)g_h, 0, { 0.01f, 0.02f, 0.04f, 0.88f });
	const int border = 4;
	const int cells = g_qr.size + 2 * border;
	const int mod = std::max(4, 400 / cells);                 // whole pixels per square: the code is about 400 pixels wide
	const float side = (float)(cells * mod);
	const float titleH = g_fontH[SZ_TITLE], urlH = g_fontH[SZ_NORMAL], hintH = g_fontH[SZ_SMALL];
	const float gap = 18.0f;
	const float totalH = titleH + gap + side + gap + urlH + 10.0f + hintH;
	const float cx = (float)g_w * 0.5f;
	float y = fmaxf(16.0f, ((float)g_h - totalH) * 0.5f);
	drawText(SZ_TITLE, cx, y, "Scan to open the web remote", C_WHITE, (float)g_w - 80.0f, CENTER);
	y += titleH + gap;
	const float x0 = cx - side * 0.5f;
	rrect(x0, y, side, side, 14, C_WHITE);
	const float ox = x0 + (float)(border * mod), oy = y + (float)(border * mod);
	const Color black = { 0.0f, 0.0f, 0.0f, 1.0f };
	for (const qrdisplay::Run& r : g_qr.runs) { // every run a little larger than its squares, so no hairline shows between neighbours
		rrect(ox + (float)(r.x * mod) - 0.5f, oy + (float)(r.y * mod) - 0.5f, (float)(r.w * mod) + 1.0f, (float)mod + 1.0f, 0, black);
	}
	y += side + gap;
	drawText(SZ_NORMAL, cx, y, g_qrText, C_ACCENT, (float)g_w - 80.0f, CENTER);
	y += urlH + 10.0f;
	drawText(SZ_SMALL, cx, y, "Your phone must be on the same Wi-Fi.   A / B or tap: close", C_DIM, (float)g_w - 80.0f, CENTER);
	g_alpha = 1.0f;
}

void drawToast() {
	if (g_toastTimer <= 0.0f) return;
	g_alpha = fminf(1.0f, g_toastTimer / 0.4f);
	const float x = g_lib.open ? LIB_W + 30.0f : 36.0f;
	const float boxPad = 56.0f;                                  // dot on the left + space on the right
	float maxW = fminf(900.0f, (float)g_w - x - 36.0f - boxPad);  // what is left of the screen
	maxW = fmaxf(maxW, 200.0f);
	std::vector<std::string> lines = wrapText(SZ_NORMAL, g_toast, maxW);
	const size_t MAX_LINES = 4;
	if (lines.size() > MAX_LINES) lines.resize(MAX_LINES);       // (the last line is cut short with "..." by drawText)

	float tw = 0.0f;
	for (const std::string& l : lines) tw = fmaxf(tw, fminf(maxW, textWidth(SZ_NORMAL, l)));
	const float lineH = g_fontH[SZ_NORMAL] + 6.0f;
	const float h = lines.size() == 1 ? 48.0f : 20.0f + lineH * (float)lines.size();
	rrect(x, 30, tw + boxPad, h, lines.size() == 1 ? 24.0f : 20.0f, { 0.02f, 0.04f, 0.08f, 0.88f });
	circle(x + 24, 30 + (lines.size() == 1 ? 24.0f : 10.0f + lineH * 0.5f), 5, C_ACCENT);
	for (size_t i = 0; i < lines.size(); i++) {
		const float y = lines.size() == 1 ? 30 + (48 - g_fontH[SZ_NORMAL]) * 0.5f : 30 + 10.0f + lineH * (float)i + 3.0f;
		drawText(SZ_NORMAL, x + 42, y, lines[i], C_WHITE, maxW);
	}
}

} // namespace

void draw() {
	if (!g_ready) return;
	g_v.clear();
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, g_atlasTex);
	drawLyrics();
	drawHud();
	drawLibrary();
	drawInfo();
	drawQr();
	drawToast();
	g_alpha = 1.0f;
	flush();
}

} // namespace ui
