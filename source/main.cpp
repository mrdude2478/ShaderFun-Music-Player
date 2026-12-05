/*
Controls:
D-pad Up/Down: Volume control
D-pad Left/Right: Seek backward/forward 10 seconds
ZL/ZR: Previous/Next song  (also: hold ZL+RStick = free-look, hold ZR+RStick X = material)
L/R: Switch shaders
Plus: Exit
Minus: Start/Stop FTP Server
A: Play/Pause
X: Cycle background image (iChannel2)
Y: Open library / rescan
B: Toggle sinus scroller
Right Stick X flick: Cycle 3D models
Right Stick Y: Zoom camera
Hold ZL + Right Stick: Free-look orbit
Hold ZR + Right Stick X: Cycle material (Metallic/Chrome/Neon/Matte)
*/

#include <switch.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_mixer.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <GLES2/gl2.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <map>
#include <dirent.h>
#include <cmath>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <algorithm>
#include <cctype>
#include "ftp.h"
#include "scroller.h"
#include "player.h"
#include "smbnet.h"
#include "lrclib.h"
#include "equalizer.h"
#include "usbdrive.h"
#include "shaderpick.h"
#include "shaderupdate.h"
#include "ui.h"
#include "db.h"
#include "netstatus.h"
#include "smbscan.h"
#include "smblib.h"
#include "usbscan.h"
#include "usblib.h"
#include "alllib.h"
#include "history.h"
#include "scrobble.h"
#include "lastfm.h"
#include "remote.h"
#include "updatecheck.h"
#include "exitguard.h"
#include "radio.h"
#include "radiolist.h"
#include "shadermerge.h"
#include "rendersize.h"
#include "smbprobe.h"
#include "library.h"
#include "model3d.h"

PadState pad;
HidsysUniquePadId g_unique_pad_ids[2] = { 0 };
s32 g_total_entries = 0;
bool g_led_state = false; // Track current LED state
// FTP LED state management
static bool wasClientConnected = false;
static bool currentLedPatternSet = false;

enum LedState {
	LED_SOLID,
	LED_BLINK_SLOW,
	LED_PULSE_FAST,
	LED_BREATHING,
	LED_DOUBLE_BLINK
};

// === KissFFT ===
extern "C" {
#include "kiss_fft.h"

// ---- Diagnostics for a crash while the app closes. Off unless an (empty) file sdmc:/switch/shaderfun/exit.log exists; then these lines
// are added to it, to show how far the exit got: "leaving main" (main() is done) -> "atexit handlers" -> "static destructors finished".
// Whatever is the last line shows where it stopped. (g_exitMarker is defined first, so it is destroyed last.)
static void exitLogLine(const char* text) {
	FILE* f = fopen("sdmc:/switch/shaderfun/exit.log", "rb");
	if (!f) return;
	fclose(f);
	f = fopen("sdmc:/switch/shaderfun/exit.log", "ab");
	if (!f) return;
	fprintf(f, "%s\n", text);
	fclose(f);
}
static void exitLogAtExit() { exitLogLine("exit: atexit handlers"); }
static struct ExitMarker { ~ExitMarker() { exitLogLine("exit: static destructors finished"); } } g_exitMarker;
}

// === Helpers ===
std::string loadFile(const char* path) {
	std::ifstream file(path);
	if (!file.is_open()) {
		printf("Failed to open shader file: %s\n", path);
		return "";
	}
	std::stringstream buffer;
	buffer << file.rdbuf();
	return buffer.str();
}

// === Built-in vertex shader (always used) ===
const char* vertexShaderSrc = R"(
attribute vec2 aPos;
varying vec2 vUV;
void main() {
    vUV = (aPos + 1.0) * 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// === Fallback fragment shader (if no frag files are found) ===
const char* fallbackFragmentShader = R"(
precision mediump float;
uniform vec3 iResolution;
uniform float iTime;
uniform sampler2D iChannel0; // Waveform
uniform sampler2D iChannel1; // Spectrum
varying vec2 vUV;

vec3 palette(float t) {
    vec3 a = vec3(0.5, 0.5, 0.5);
    vec3 b = vec3(0.5, 0.5, 0.5);
    vec3 c = vec3(1.0, 1.0, 1.0);
    vec3 d = vec3(0.263, 0.416, 0.557);
    return a + b * cos(6.28318 * (c * t + d));
}

void main() {
    vec2 uv = (vUV * iResolution.xy * 2.0 - iResolution.xy) / iResolution.y;
    vec2 uv0 = uv;
    vec3 finalColor = vec3(0.0);
    
    // Sample audio data for reactivity
    float waveform = texture2D(iChannel0, vec2(uv.x, 0.0)).r;
    float spectrum = texture2D(iChannel1, vec2(uv.x * 0.5, 0.0)).r;
    
    for (float i = 0.0; i < 4.0; i++) {
        uv = fract(uv * 1.5) - 0.5;
        float d = length(uv) * exp(-length(uv0));
        vec3 col = palette(length(uv0) + i * 0.4 + iTime * 0.4 + spectrum * 2.0);
        d = sin(d * 8.0 + iTime + waveform * 10.0) / 8.0;
        d = abs(d);
        d = pow(0.01 / d, 1.2 + spectrum);
        finalColor += col * d;
    }
        
    gl_FragColor = vec4(finalColor, 1.0);
}
)";

// === Small string helpers ===
static std::string toLower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(),
		[](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

static bool hasExtension(const std::string& name, const char* ext) {
	std::string n = toLower(name);
	size_t el = strlen(ext);
	return n.size() > el && n.compare(n.size() - el, el, ext) == 0;
}

// === Shader error log (readable over FTP: sdmc:/switch/shaderfun/shader_errors.log) ===
static void logShaderError(const std::string& label, const std::string& msg) {
	printf("Shader error in %s:\n%s\n", label.c_str(), msg.c_str());
	FILE* f = fopen("sdmc:/switch/shaderfun/shader_errors.log", "a");
	if (f) {
		fprintf(f, "[%s]\n%s\n\n", label.c_str(), msg.c_str());
		fclose(f);
	}
}

// Returns 0 (and fills errOut) on failure. Never leaks the shader object.
static GLuint compileShader(GLenum type, const char* src, std::string* errOut = nullptr) {
	GLuint shader = glCreateShader(type);
	glShaderSource(shader, 1, &src, NULL);
	glCompileShader(shader);

	GLint status = 0;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
	if (!status) {
		char buffer[2048];
		glGetShaderInfoLog(shader, sizeof(buffer), NULL, buffer);
		if (errOut) *errOut = buffer;
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

// === Image channels (iChannel2 / iChannel3) ===
// iChannel0 = waveform, iChannel1 = spectrum, iChannel2/3 = images loaded from the SD card.
struct ImageTex {
	GLuint id = 0;
	int w = 1;
	int h = 1;
	std::string path;
};

static bool g_scrollerEnabled = false; // B toggles; a shader can force it with //!scroller on|off
static bool g_shaderAudioEnabled = true; // //!audio off silences iChannel0/1 for this shader

static const int NUM_IMAGE_CHANNELS = 2;
static ImageTex g_img[NUM_IMAGE_CHANNELS];
static std::vector<std::string> g_imageFiles;
static int g_imageIndex = 0;

static void setupTextureParams() {
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static bool loadImageTexture(const std::string& path, ImageTex& out) {
	if (out.path == path && out.id != 0) return true; // already loaded

	SDL_Surface* surf = IMG_Load(path.c_str());
	if (!surf) {
		printf("Failed to load image %s: %s\n", path.c_str(), IMG_GetError());
		return false;
	}
	// Convert to bytes R,G,B,A in memory (what GL_RGBA/GL_UNSIGNED_BYTE expects on little-endian)
	SDL_Surface* rgba = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_ABGR8888, 0);
	SDL_FreeSurface(surf);
	if (!rgba) {
		printf("Failed to convert image %s: %s\n", path.c_str(), SDL_GetError());
		return false;
	}

	GLint maxSize = 2048;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
	if (rgba->w > maxSize || rgba->h > maxSize) {
		printf("Image %s too large (%dx%d, max %d)\n", path.c_str(), rgba->w, rgba->h, (int)maxSize);
		SDL_FreeSurface(rgba);
		return false;
	}

	// Flip vertically so uv (0,0) is the bottom-left corner, like Shadertoy.
	const int rowBytes = rgba->w * 4;
	std::vector<unsigned char> pixels((size_t)rowBytes * rgba->h);
	const unsigned char* base = (const unsigned char*)rgba->pixels;
	for (int y = 0; y < rgba->h; y++) {
		memcpy(&pixels[(size_t)(rgba->h - 1 - y) * rowBytes], base + (size_t)y * rgba->pitch, rowBytes);
	}

	if (out.id == 0) glGenTextures(1, &out.id);
	glBindTexture(GL_TEXTURE_2D, out.id);
	setupTextureParams();
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, rgba->w, rgba->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

	out.w = rgba->w;
	out.h = rgba->h;
	out.path = path;
	printf("Loaded image %s (%dx%d)\n", path.c_str(), out.w, out.h);
	SDL_FreeSurface(rgba);
	return true;
}

static void scanImageFolderRecursive(const std::string& dirPath, std::vector<std::string>& files) {
	DIR* dir = opendir(dirPath.c_str());
	if (!dir) return;
	struct dirent* ent;
	while ((ent = readdir(dir)) != NULL) {
		std::string name = ent->d_name;
		if (name == "." || name == "..") continue;
		std::string fullPath = dirPath + "/" + name;
		if (ent->d_type == DT_DIR) {
			scanImageFolderRecursive(fullPath, files);
		}
		else if (hasExtension(name, ".png") || hasExtension(name, ".jpg") ||
			hasExtension(name, ".jpeg") || hasExtension(name, ".bmp")) {
			files.push_back(fullPath);
		}
	}
	closedir(dir);
}

static void initImageTextures() {
	g_imageFiles.clear();
	scanImageFolderRecursive("sdmc:/switch/shaderfun/images", g_imageFiles);
	if (g_imageFiles.empty()) scanImageFolderRecursive("romfs:/images", g_imageFiles);
	std::sort(g_imageFiles.begin(), g_imageFiles.end());
	printf("Found %zu images\n", g_imageFiles.size());

	// 1x1 black placeholders so the samplers are always valid
	const unsigned char black[4] = { 0, 0, 0, 255 };
	for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) {
		glGenTextures(1, &g_img[c].id);
		glBindTexture(GL_TEXTURE_2D, g_img[c].id);
		setupTextureParams();
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
	}
	if (!g_imageFiles.empty()) loadImageTexture(g_imageFiles[0], g_img[0]);
}

static void cleanupImageTextures() {
	for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) {
		if (g_img[c].id) glDeleteTextures(1, &g_img[c].id);
		g_img[c] = ImageTex();
	}
}

// A shader can pick its own images with a comment near the top of the file:
//   //!iChannel2 "wood.png"
//   //!iChannel3 "sdmc:/switch/shaderfun/images/other/noise.jpg"
// Bare names are looked up in sdmc:/switch/shaderfun/images/ first, then in the built-in romfs:/images/.
//   //!scroller on     (or off) shows/hides the sinus scroller when this shader loads
//   //!audio off       silences waveform/spectrum for this shader (iChannel0/1)
// 3D model directives (off by default):
//   //!model "cube_atlas.obj" | //!model on | //!model off
//   //!model "skin.jpg"   (or //!model_texture "skin.jpg" / none): the picture wrapped round the model,
//                         instead of the one named like the .obj. Searched next to the .obj, then in
//                         models/ and images/. Both can share a line: //!model "cube.obj" "skin.jpg"
//   //!material matte | neon | chrome | metallic
//   //!model_rotate 0.6  //!model_rotate_x 0.4  //!model_rotate_z 0.2
//   //!model_zoom 5.5  //!model_pos 0 0.2 0
//   //!model_yaw 0  //!model_pitch 0  //!model_auto on
//   //!model_audio off  //!model_ground off
// Without a directive, iChannel2 shows the image selected with the X button.
static void applyChannelDirectives(const std::string& fragSource, const std::string& shaderPath = "", bool loadImages = true) {
	bool set[NUM_IMAGE_CHANNELS] = { false, false };
	std::istringstream in(fragSource);
	std::string line;
	int lineNo = 0;
	// Default: audio reactive on; shaders may opt out with //!audio off
	g_shaderAudioEnabled = true;

	while (std::getline(in, line) && lineNo++ < 40) {
		size_t sp = line.find("//!scroller");
		if (sp != std::string::npos) {
			g_scrollerEnabled = (toLower(line.substr(sp + 11)).find("off") == std::string::npos);
		}
		sp = line.find("//!audio");
		if (sp != std::string::npos) {
			// //!audio off  |  //!audio on
			// avoid matching unrelated future flags
			std::string rest = toLower(line.substr(sp + 8));
			if (rest.find("off") != std::string::npos)
				g_shaderAudioEnabled = false;
			else if (rest.find("on") != std::string::npos)
				g_shaderAudioEnabled = true;
		}
		for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) {
			std::string key = "//!iChannel" + std::to_string(c + 2);
			size_t p = line.find(key);
			if (p == std::string::npos) continue;
			size_t q1 = line.find('"', p);
			size_t q2 = (q1 == std::string::npos) ? std::string::npos : line.find('"', q1 + 1);
			if (q2 == std::string::npos) continue;
			std::string name = line.substr(q1 + 1, q2 - q1 - 1);
			std::string full = name;
			if (name.find(':') == std::string::npos) {
				struct stat ist;
				full = "sdmc:/switch/shaderfun/images/" + name;
				if (stat(full.c_str(), &ist) != 0) full = "romfs:/images/" + name;
			}
			if (loadImages) loadImageTexture(full, g_img[c]); // (a smooth shader change loads the images earlier, see prepareNextImages)
			set[c] = true;
		}
	}
	if (loadImages && !set[0] && !g_imageFiles.empty()) {
		loadImageTexture(g_imageFiles[g_imageIndex % g_imageFiles.size()], g_img[0]);
	}

	// 3D model / material / transform directives from the frag file
	model3d::applyShaderDirectives(fragSource);
	if (!shaderPath.empty()) {
		model3d::applyAutoMatch(shaderPath);
	}
}

// === Shader state ===
// Shaders in a folder called "lowres" (anywhere in the path) are drawn at half the width and height of the normal size, and
// stretched to the screen: a quarter of the pixels to work out, for shaders that are too heavy for a steady frame rate.
static bool isLowResShader(const std::string& path) { return rendersize::isLowRes(path); }

// Shaders in a folder called "720p" are always drawn at 1280x720, also when docked at 1080p (Settings: "Resolution when docked"):
// for shaders that look right, or run best, at that size. Handheld nothing changes (that is 720p already).
static bool is720pShader(const std::string& path) { return rendersize::is720p(path); }

struct ShaderProgram {
	bool lowres = false;     // drawn at half size (see isLowResShader)
	bool res720 = false;     // always drawn at 1280x720 at the most (see is720pShader)
	GLuint prog = 0;
	GLint iResolutionLoc = -1;
	GLint iTimeLoc = -1;
	GLint iTimeDeltaLoc = -1;
	GLint iFrameLoc = -1;
	GLint iMouseLoc = -1;
	GLint iChannelResolutionLoc = -1;
	GLint iChannelLoc[4] = { -1, -1, -1, -1 };
};

static time_t g_shaderMtime = 0; // modification time of the currently loaded shader file

// isFallback stops the "fall back to the fallback" recursion if even that fails to compile.
ShaderProgram loadShaderProgram(const char* fragSrc, const std::string& label = "built-in", bool isFallback = false) {
	std::string err;
	GLuint vs = compileShader(GL_VERTEX_SHADER, vertexShaderSrc, &err);
	GLuint fs = vs ? compileShader(GL_FRAGMENT_SHADER, fragSrc, &err) : 0;

	GLuint prog = 0;
	if (vs && fs) {
		prog = glCreateProgram();
		glAttachShader(prog, vs);
		glAttachShader(prog, fs);
		glBindAttribLocation(prog, 0, "aPos");
		glLinkProgram(prog);

		GLint linkStatus = 0;
		glGetProgramiv(prog, GL_LINK_STATUS, &linkStatus);
		if (!linkStatus) {
			char buffer[2048];
			glGetProgramInfoLog(prog, sizeof(buffer), NULL, buffer);
			err = std::string("link error: ") + buffer;
			glDeleteProgram(prog);
			prog = 0;
		}
	}
	if (vs) glDeleteShader(vs);
	if (fs) glDeleteShader(fs);

	ShaderProgram sp;
	if (!prog) {
		logShaderError(label, err);
		if (isFallback) return sp;
		printf("Using fallback shader instead.\n");
		return loadShaderProgram(fallbackFragmentShader, "fallback", true);
	}

	sp.prog = prog;
	sp.lowres = isLowResShader(label);
	sp.res720 = is720pShader(label);
	sp.iResolutionLoc = glGetUniformLocation(prog, "iResolution");
	sp.iTimeLoc = glGetUniformLocation(prog, "iTime");
	sp.iTimeDeltaLoc = glGetUniformLocation(prog, "iTimeDelta");
	sp.iFrameLoc = glGetUniformLocation(prog, "iFrame");
	sp.iMouseLoc = glGetUniformLocation(prog, "iMouse");
	sp.iChannelResolutionLoc = glGetUniformLocation(prog, "iChannelResolution");
	for (int c = 0; c < 4; c++) {
		std::string n = "iChannel" + std::to_string(c);
		sp.iChannelLoc[c] = glGetUniformLocation(prog, n.c_str());
	}
	printf("Shader loaded: %s\n", label.c_str());
	return sp;
}

// === Load fragment shader file (with fallback) ===
ShaderProgram loadShaderFromFile(const std::string& path) {
	printf("Loading shader from: %s\n", path.c_str());

	struct stat st;
	g_shaderMtime = (stat(path.c_str(), &st) == 0) ? st.st_mtime : 0;

	std::string fragSource = loadFile(path.c_str());
	if (fragSource.empty()) {
		printf("Shader file is empty, using fallback\n");
		return loadShaderProgram(fallbackFragmentShader, path + " (empty)", true);
	}
	applyChannelDirectives(fragSource, path);
	return loadShaderProgram(fragSource.c_str(), path);
}

static bool g_scanQuiet = false; // true while the background rescan runs

// === Recursively scan shader folder and subfolders ===
void scanShaderFolderRecursive(const std::string& dirPath, std::vector<std::string>& files) {
	DIR* dir = opendir(dirPath.c_str());
	if (!dir) {
		if (!g_scanQuiet) printf("Could not open directory: %s\n", dirPath.c_str());
		return;
	}

	struct dirent* ent;
	while ((ent = readdir(dir)) != NULL) {
		std::string name = ent->d_name;

		// Skip current and parent directory entries
		if (name == "." || name == "..") {
			continue;
		}

		std::string fullPath = dirPath + "/" + name;

		// Check if it's a directory
		if (ent->d_type == DT_DIR) {
			// Recursively scan subdirectory
			scanShaderFolderRecursive(fullPath, files);
		}
		// Check if it's a .frag file
		else if ((name.size() > 5 && name.substr(name.size() - 5) == ".frag") || (name.size() > 5 && name.substr(name.size() - 5) == ".glsl")) {
			files.push_back(fullPath);
			if (!g_scanQuiet) printf("Found shader: %s\n", fullPath.c_str());
		}
	}
	closedir(dir);
}

// === Scan shader folders (wrapper function) ===
std::vector<std::string> scanShaderFolders(const char* dirPath) {
	std::vector<std::string> files;
	scanShaderFolderRecursive(dirPath, files);
	if (!g_scanQuiet) printf("Found %zu shader files in %s\n", files.size(), dirPath);
	return files;
}

// === Check directory existence ===
void checkDirectories() {
	const char* dirs[] = {
		"sdmc:/switch/shaderfun/test",
		"sdmc:/switch/shaderfun/shaders",
		"romfs:/shaders",
		"sdmc:/switch/shaderfun/music",
		"romfs:/music"
	};

	for (const char* dir : dirs) {
		DIR* testDir = opendir(dir);
		if (testDir) {
			printf("Directory exists: %s\n", dir);
			closedir(testDir);
		}
		else {
			printf("Directory does not exist: %s\n", dir);
		}
	}
}

// === Audio globals ===
const int FFT_SIZE = 512;   // must be power of 2
static float audioWaveform[FFT_SIZE];
static float audioSpectrum[FFT_SIZE / 2];

static kiss_fft_cfg fftCfg = nullptr;
static kiss_fft_cpx fftIn[FFT_SIZE];
static kiss_fft_cpx fftOut[FFT_SIZE];

// OpenGL textures for audio
GLuint audioTexWaveform;
GLuint audioTexSpectrum;


// Ring buffer write position (audio thread writes, main thread reads)
static volatile int g_waveWrite = 0;
static float audioWaveformOrdered[FFT_SIZE]; // oldest -> newest, what the shaders and FFT see
static const bool USE_HANN_WINDOW = true;    // reduces spectral leakage (gain-compensated)

// Effect callback to capture PCM
void audioEffectCallback(int chan, void* stream, int len, void* udata) {
	int16_t* samples = (int16_t*)stream;
	const int sampleCount = len / 2;   // 16-bit samples
	const int frames = sampleCount / 2;
	// FFT first: the visuals react to the song as it is, not to what the EQ made of it
	int w = g_waveWrite;
	for (int i = 0; i < sampleCount; i += 2) { // left channel
		audioWaveform[w] = samples[i] / 32768.0f;
		w = (w + 1) % FFT_SIZE;
	}
	g_waveWrite = w;
	// then the EQ, in place, on the final mixed buffer (post-mix effect)
	equalizer::process(samples, frames);
}

// Compute FFT from waveform
void computeFFT() {
	// Unroll the ring buffer so the waveform has no seam in the middle
	const int start = g_waveWrite;
	for (int i = 0; i < FFT_SIZE; i++) {
		float s = audioWaveform[(start + i) % FFT_SIZE];
		audioWaveformOrdered[i] = s;
		float win = USE_HANN_WINDOW
			? 2.0f * (0.5f - 0.5f * cosf(2.0f * 3.14159265f * (float)i / (float)(FFT_SIZE - 1)))
			: 1.0f;
		fftIn[i].r = s * win;
		fftIn[i].i = 0;
	}
	kiss_fft(fftCfg, fftIn, fftOut);

	for (int i = 0; i < FFT_SIZE / 2; i++) {
		float mag = sqrtf(fftOut[i].r * fftOut[i].r + fftOut[i].i * fftOut[i].i);
		audioSpectrum[i] = mag / (FFT_SIZE / 2);
	}
}

// Upload audio data to textures
void uploadAudioTextures() {
	if (!g_shaderAudioEnabled) {
		// Silent textures so existing shaders stop reacting without code changes
		static float zeroWave[FFT_SIZE];
		static float zeroSpec[FFT_SIZE / 2];
		static bool inited = false;
		if (!inited) {
			for (int i = 0; i < FFT_SIZE; i++) zeroWave[i] = 0.5f; // mid line for waveform
			for (int i = 0; i < FFT_SIZE / 2; i++) zeroSpec[i] = 0.0f;
			inited = true;
		}
		glBindTexture(GL_TEXTURE_2D, audioTexWaveform);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, FFT_SIZE, 1, 0, GL_LUMINANCE, GL_FLOAT, zeroWave);
		glBindTexture(GL_TEXTURE_2D, audioTexSpectrum);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, FFT_SIZE / 2, 1, 0, GL_LUMINANCE, GL_FLOAT, zeroSpec);
		return;
	}
	// Waveform -> iChannel0
	glBindTexture(GL_TEXTURE_2D, audioTexWaveform);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, FFT_SIZE, 1, 0, GL_LUMINANCE, GL_FLOAT, audioWaveformOrdered);

	// Spectrum -> iChannel1
	glBindTexture(GL_TEXTURE_2D, audioTexSpectrum);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, FFT_SIZE / 2, 1, 0, GL_LUMINANCE, GL_FLOAT, audioSpectrum);
}

// Initialize audio system
bool initAudio() {
	if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 1024) < 0) {
		printf("SDL_mixer init failed: %s\n", Mix_GetError());
		return false;
	}

	// 10-band equalizer: design the filters for the rate the mixer actually uses
	{
		int freq = 0, channels = 0;
		Uint16 format = 0;
		if (Mix_QuerySpec(&freq, &format, &channels) && freq > 0) { /* freq is what the callback receives */ }
		else freq = 44100;
		equalizer::init(freq);
		// (the saved on / off and band settings are restored by restoreEqualizerSettings(), once config.ini has been read)
	}

	fftCfg = kiss_fft_alloc(FFT_SIZE, 0, NULL, NULL);
	for (int i = 0; i < FFT_SIZE; i++) audioWaveform[i] = 0.0f;
	for (int i = 0; i < FFT_SIZE / 2; i++) audioSpectrum[i] = 0.0f;
	return true;
}

// Restores what was saved in config.ini: "eq_gains" holds one number per band, like "0,2,4,...", and "eq_bypass" is on / off.
// Must run after player::init() has read config.ini (initAudio() runs earlier, when the settings are not loaded yet).
static void restoreEqualizerSettings() {
	const std::string saved = player::configString("eq_gains", "");
	const char* p = saved.c_str();
	for (int b = 0; b < equalizer::BAND_COUNT && *p; b++) {
		char* end = nullptr;
		const long v = strtol(p, &end, 10);
		if (end == p) break;
		equalizer::setGain(b, (int)v);
		p = end;
		while (*p == ',' || *p == ' ') p++;
	}
	equalizer::setBypass(player::configInt("eq_bypass", 0) != 0);
}

// Cleanup audio system
void cleanupAudio() {
	equalizer::shutdown();
	Mix_CloseAudio();
	if (fftCfg) { kiss_fft_free(fftCfg); fftCfg = nullptr; }
}

/*
Pattern Parameters Explained
baseMiniCycleDuration: Time unit multiplier (higher = slower overall)
totalMiniCycles: Number of phases in your pattern
totalFullCycles: How many times to repeat (0 = infinite)
startIntensity: Initial brightness
ledIntensity: Brightness for that phase (0x0-0xF)
transitionSteps: Steps to reach target intensity (0 = instant)
finalStepDuration: How long to maintain that intensity
*/

void set_led_pattern_for_state(HidsysNotificationLedPattern& pattern, LedState state) {
	memset(&pattern, 0, sizeof(pattern));

	switch (state) {
	case LED_SOLID:
		// Solid pattern (FTP active)
		pattern.baseMiniCycleDuration = 0x1;
		pattern.totalMiniCycles = 0x1;
		pattern.totalFullCycles = 0x0;
		pattern.startIntensity = 0xF;
		pattern.miniCycles[0].ledIntensity = 0xF;
		pattern.miniCycles[0].transitionSteps = 0x0;
		pattern.miniCycles[0].finalStepDuration = 0x7;
		break;

	case LED_BLINK_SLOW:
		// Slow blink (Waiting for connection)
		pattern.baseMiniCycleDuration = 0x8;
		pattern.totalMiniCycles = 0x2;
		pattern.totalFullCycles = 0x0;
		pattern.miniCycles[0].ledIntensity = 0xF;
		pattern.miniCycles[0].transitionSteps = 0x0;
		pattern.miniCycles[0].finalStepDuration = 0xF;
		pattern.miniCycles[1].ledIntensity = 0x0;
		pattern.miniCycles[1].transitionSteps = 0x0;
		pattern.miniCycles[1].finalStepDuration = 0xF;
		break;

	case LED_PULSE_FAST:
		// Fast pulse (File transfer in progress)
		pattern.baseMiniCycleDuration = 0x2;
		pattern.totalMiniCycles = 0x3;
		pattern.totalFullCycles = 0x0;
		pattern.miniCycles[0].ledIntensity = 0xF;
		pattern.miniCycles[0].transitionSteps = 0x5;
		pattern.miniCycles[0].finalStepDuration = 0x2;
		pattern.miniCycles[1].ledIntensity = 0x0;
		pattern.miniCycles[1].transitionSteps = 0x5;
		pattern.miniCycles[1].finalStepDuration = 0x2;
		pattern.miniCycles[2].ledIntensity = 0x0;
		pattern.miniCycles[2].transitionSteps = 0x0;
		pattern.miniCycles[2].finalStepDuration = 0x3;
		break;

	case LED_BREATHING:
		pattern.baseMiniCycleDuration = 0x4;
		pattern.totalMiniCycles = 0x2;
		pattern.totalFullCycles = 0x0;
		pattern.miniCycles[0].ledIntensity = 0xF;
		pattern.miniCycles[0].transitionSteps = 0xA;
		pattern.miniCycles[0].finalStepDuration = 0x1;
		pattern.miniCycles[1].ledIntensity = 0x0;
		pattern.miniCycles[1].transitionSteps = 0xA;
		pattern.miniCycles[1].finalStepDuration = 0x1;
		break;

	case LED_DOUBLE_BLINK:
		pattern.baseMiniCycleDuration = 0x3;
		pattern.totalMiniCycles = 0x4;
		pattern.totalFullCycles = 0x3;
		pattern.miniCycles[0].ledIntensity = 0xF;
		pattern.miniCycles[0].transitionSteps = 0x0;
		pattern.miniCycles[0].finalStepDuration = 0x3;
		pattern.miniCycles[1].ledIntensity = 0x0;
		pattern.miniCycles[1].transitionSteps = 0x0;
		pattern.miniCycles[1].finalStepDuration = 0x2;
		pattern.miniCycles[2].ledIntensity = 0xF;
		pattern.miniCycles[2].transitionSteps = 0x0;
		pattern.miniCycles[2].finalStepDuration = 0x3;
		pattern.miniCycles[3].ledIntensity = 0x0;
		pattern.miniCycles[3].transitionSteps = 0x0;
		pattern.miniCycles[3].finalStepDuration = 0x8;
		break;
	}
}

void turn_led_on(LedState patternType = LED_SOLID) {
	HidsysNotificationLedPattern pattern;
	set_led_pattern_for_state(pattern, patternType);  // Pass the pattern by reference

	// Always refresh pad IDs to ensure they're current
	padUpdate(&pad);
	g_total_entries = 0;
	memset(g_unique_pad_ids, 0, sizeof(g_unique_pad_ids));

	HidNpadIdType npad_id_type = padIsHandheld(&pad) ? HidNpadIdType_Handheld : HidNpadIdType_No1;
	Result rc = hidsysGetUniquePadsFromNpad(npad_id_type, g_unique_pad_ids, 2, &g_total_entries);

	if (R_SUCCEEDED(rc) && g_total_entries > 0) {
		for (int i = 0; i < g_total_entries; i++) {
			hidsysSetNotificationLedPattern(&pattern, g_unique_pad_ids[i]);
		}
		g_led_state = true;
		printf("LED turned on with pattern: %d\n", patternType);
	}
	else {
		printf("Failed to set LED pattern. RC: 0x%x, Entries: %d\n", rc, g_total_entries);
	}
}

void turn_led_off() {
	HidsysNotificationLedPattern pattern;
	memset(&pattern, 0, sizeof(pattern)); // Zero pattern turns LED off

	// Always refresh pad IDs to ensure they're current
	padUpdate(&pad);
	g_total_entries = 0;
	memset(g_unique_pad_ids, 0, sizeof(g_unique_pad_ids));

	HidNpadIdType npad_id_type = padIsHandheld(&pad) ? HidNpadIdType_Handheld : HidNpadIdType_No1;
	Result rc = hidsysGetUniquePadsFromNpad(npad_id_type, g_unique_pad_ids, 2, &g_total_entries);

	if (R_SUCCEEDED(rc) && g_total_entries > 0) {
		for (int i = 0; i < g_total_entries; i++) {
			hidsysSetNotificationLedPattern(&pattern, g_unique_pad_ids[i]);
		}
		g_led_state = false;
	}
}

void toggle_led(LedState patternType = LED_SOLID) {
	if (g_led_state) {
		turn_led_off();
	}
	else {
		turn_led_on(patternType);
	}
}

// Is Wi-Fi on and connected to a network? (asks the system's network service, so it also works when Wi-Fi is switched on later)
static bool g_nifmReady = false;
bool wifiConnected() {
	if (!g_nifmReady) return true; // cannot tell: let the server try anyway
	u32 ip = 0;
	return R_SUCCEEDED(nifmGetCurrentIpAddress(&ip)) && ip != 0;
}

bool print_ip_local() {
	int sock = socket(AF_INET, SOCK_DGRAM, 0);
	if (sock < 0) {
		printf("Cannot create socket\n");
		return false;
	}

	// Try connecting to local broadcast address (works even without internet)
	struct sockaddr_in remote = {};
	remote.sin_family = AF_INET;
	remote.sin_port = htons(9);
	remote.sin_addr.s_addr = inet_addr("255.255.255.255");

	// Enable broadcast
	int broadcast = 1;
	if (setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast)) < 0) {
		printf("Setsockopt failed\n");
		close(sock);
		return false;
	}

	if (connect(sock, (struct sockaddr*)&remote, sizeof(remote)) < 0) {
		printf("Local network not available\n");
		close(sock);
		return false;
	}

	// Get the local address
	struct sockaddr_in local;
	socklen_t len = sizeof(local);
	if (getsockname(sock, (struct sockaddr*)&local, &len) == 0) {
		printf("Your Local IP Address: %s\n", inet_ntoa(local.sin_addr));
		close(sock);
		return true;
	}
	else {
		printf("Could not get IP address\n");
	}

	close(sock);
	return false;
}
// === Rescan functions ===
// === Docked / handheld ===
// Heavy shaders go in a folder whose name starts with "Docked" (e.g. Docked, Docked-intensive).
// They are only listed while the console is docked: the GPU runs much slower in handheld mode.
static bool g_docked = false;               // true in TV mode

// === Screen off when idle (Settings: "Screen off when idle") ===
// After a while without any button, stick or touch the picture goes black and the shaders stop being drawn (the music carries
// on). Any button or touch brings it back; that press itself is not used for anything else. Handheld, the backlight can be
// switched off too (Settings), which is what really saves the battery.
static bool g_screenBlank = false;       // black picture, nothing is drawn
static bool g_inputSwallow = false;      // the press or touch that woke the screen is ignored until everything is released again
static bool g_lblReady = false;          // the backlight service could be started
static bool g_backlightOff = false;
static uint32_t g_lastInputTick = 0;

static void setBacklight(bool on) {
	if (!g_lblReady) return;
	if (on) lblSwitchBacklightOn(0); else lblSwitchBacklightOff(0);
	g_backlightOff = !on;
}

// the backlight follows the black picture (handheld, if wanted), and always comes back when the app is not in front
static void updateBacklight() {
	const bool want = g_screenBlank && !g_docked && player::configInt("idle_backlight", 0) != 0 && appletGetFocusState() == AppletFocusState_InFocus;
	if (want != g_backlightOff) setBacklight(!want);
}

static bool g_forceShaderScan = true;       // rescan the shader list on the next frame
static bool g_modeToastPending = false;

static bool isDockedOnlyShader(const std::string& path) {
	const size_t fileStart = path.find_last_of('/');
	if (fileStart == std::string::npos) return false;
	size_t pos = 0;
	while (pos < fileStart) { // every folder component, not the file name
		size_t slash = path.find('/', pos);
		if (slash == std::string::npos || slash > fileStart) break;
		if (toLower(path.substr(pos, slash - pos)).compare(0, 6, "docked") == 0) return true;
		pos = slash + 1;
	}
	return false;
}

// Scans one folder and drops the docked-only shaders while handheld
static std::vector<std::string> scanShaderFoldersForMode(const char* dir) {
	std::vector<std::string> list = scanShaderFolders(dir);
	if (!g_docked) {
		list.erase(std::remove_if(list.begin(), list.end(), isDockedOnlyShader), list.end());
	}
	return list;
}

// The test folder, when it has shaders, is used on its own (to try a new shader without all the others). Otherwise the list is the
// built-in shaders (romfs:/shaders) plus the ones added in sdmc:/switch/shaderfun/shaders; one of yours with the same path inside
// its folder as a built-in shader replaces it (see shadermerge.h).
static std::vector<std::string> buildShaderList() {
	std::vector<std::string> list = scanShaderFoldersForMode("sdmc:/switch/shaderfun/test");
	if (!list.empty()) return list;
	// the built-in shaders cannot change while the app runs: scanned once (the list is rebuilt every few seconds)
	static std::vector<std::string> builtinAll;
	static bool builtinScanned = false;
	if (!builtinScanned) { builtinAll = scanShaderFolders("romfs:/shaders"); builtinScanned = true; }
	std::vector<std::string> builtin = builtinAll;
	if (!g_docked) builtin.erase(std::remove_if(builtin.begin(), builtin.end(), isDockedOnlyShader), builtin.end());
	const std::vector<std::string> added = scanShaderFoldersForMode("sdmc:/switch/shaderfun/shaders");
	return shadermerge::merge(builtin, "romfs:/shaders", added, "sdmc:/switch/shaderfun/shaders");
}

// Reads the dock state. Returns true if it changed since the last call.
static bool updateOperationMode() {
	const bool docked = (appletGetOperationMode() == AppletOperationMode_Console);
	const bool changed = (docked != g_docked);
	g_docked = docked;
	return changed;
}
// === end docked ===

// "Shader: name", with a star in front when it is one of your favourites
static std::string shaderToastText(const std::string& path) {
	const bool low = isLowResShader(path), p720 = is720pShader(path);
	return std::string("Shader: ") + (shaderpick::isFavourite(path) ? "\xE2\x98\x85 " : "") + player::baseName(path) +
		(low && p720 ? "  (720p, low res)" : low ? "  (low res)" : p720 ? "  (720p)" : "");
}

// shows the shader name, unless that is switched off in the Settings page
static void announceShader(const std::string& path) {
	if (player::configInt("shader_toast", 1)) ui::toast(shaderToastText(path));
}

// === Smooth shader changes ===
// While a shader plays, the NEXT and PREVIOUS shaders (what R and L would show) are prepared in the background, one small
// step at a time: the file and its images, then compile + link, then one hidden warm-up frame. So L / R only swap in an
// already compiled shader, and the automatic change takes the prepared "next" shader and cross-fades to it over FADE_MS
// (both shaders are drawn into off-screen images and blended). Switch off with Settings > "Smooth shader changes".
static const Uint32 PREP_SETTLE_MS = 1500;    // start preparing this long after a shader change
static const Uint32 FADE_STEP_GAP_MS = 300;   // pause between two preparation steps, so no single frame gets very long
static const Uint32 FADE_MS = 1200;           // length of the cross-fade
static const Uint32 PREP_LATE_MS = 5000;      // an automatic change waits at most this long for its prepared shader

// Image textures can be used by the live shader and by prepared ones at the same time, so they are counted.
static std::map<GLuint, int> g_texRefs;
static void texCreate(GLuint id) { if (id) g_texRefs[id] = 1; }
static void texShare(GLuint id) {
	if (!id) return;
	if (!g_texRefs.count(id)) g_texRefs[id] = 1; // the holder that had it first
	g_texRefs[id]++;
}
static void texRelease(GLuint id) {
	if (!id) return;
	auto it = g_texRefs.find(id);
	if (it == g_texRefs.end() || --it->second <= 0) {
		if (it != g_texRefs.end()) g_texRefs.erase(it);
		glDeleteTextures(1, &id);
	}
}
static void releaseImageSet(ImageTex* set) {
	for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) { texRelease(set[c].id); set[c] = ImageTex(); }
}

// A shader that is being prepared (or is ready) in the background
struct Prep {
	enum Stage { EMPTY, LOADED, COMPILED, READY };
	Stage stage = EMPTY;
	int index = -1;
	std::string path, source;
	time_t mtime = 0;
	ShaderProgram prog;
	ImageTex img[NUM_IMAGE_CHANNELS]; // its images (a channel can share the texture of the live shader)
};
static Prep g_prepNext, g_prepPrev;
static Uint32 g_prepLastStep = 0;

// The cross-fade itself
struct Fade {
	enum Stage { IDLE, FADING };
	Stage stage = IDLE;
	std::string path, source;           // the shader we are fading to
	Uint32 fadeStart = 0;
	bool directivesApplied = false;
	ShaderProgram oldProg;              // the shader we are fading away from
	ImageTex oldImg[NUM_IMAGE_CHANNELS];
};
static Fade g_fade;

static GLuint g_fadeFbo[2] = { 0, 0 };
static GLuint g_fadeTex[2] = { 0, 0 };
static GLuint g_blendProg = 0;
static GLint g_blendLocA = -1, g_blendLocB = -1, g_blendLocMix = -1;
static bool g_fadeResReady = false, g_fadeResFailed = false;

static const char* blendFragmentSrc = R"(
precision mediump float;
varying vec2 vUV;
uniform sampler2D uA;
uniform sampler2D uB;
uniform float uMix;
void main() {
    gl_FragColor = vec4(mix(texture2D(uA, vUV).rgb, texture2D(uB, vUV).rgb, uMix), 1.0);
}
)";

// === Resolution ===
// g_screen = the real size of the picture (the window): 1920x1080 when the app was started docked, otherwise 1280x720.
// g_base   = the size shaders are drawn at: 1920x1080 when docked (Settings: "Resolution when docked") if the screen is that big,
//            otherwise 1280x720. A shader from a "lowres" folder is drawn at half of that, one from a "720p" folder at 1280x720
//            whatever the setting (see rendersize.h). The menus, scroller and models always draw on the full screen, whatever
//            the size of the shader image.
static int g_screenW = 1280, g_screenH = 720;
static int g_baseW = 1280, g_baseH = 720;
static GLuint g_lowFbo = 0, g_lowTex = 0;    // where a "lowres" shader is drawn (half of the base size)
static GLuint g_baseFbo = 0, g_baseTex = 0;  // where a normal shader is drawn when its size is not the size of the target
static int g_fadeW = 0, g_fadeH = 0;         // the size the off-screen images were made at
// For shaders whose size is neither the base size nor half of it (a "720p" shader while docked at 1080p, and a "lowres" one among
// those): made the first time they are needed. There are never more than two such sizes (1280x720 and 640x360).
struct ExtraTarget { GLuint tex = 0, fbo = 0; int w = 0, h = 0; };
static ExtraTarget g_extra[2];

static void setTextureSize(GLuint tex, int w, int h) {
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
}

// a texture + framebuffer to draw into, at this size
static bool makeRenderTarget(GLuint& tex, GLuint& fbo, int w, int h) {
	glGenTextures(1, &tex);
	glGenFramebuffers(1, &fbo);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
	return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

// The off-screen images (fade, half size, base size) and the blend shader, made the first time they are needed.
// false = not possible on this system: shaders then are drawn straight to the screen (no fade, no "lowres").
static bool ensureFadeResources() {
	if (g_fadeResReady) return true;
	if (g_fadeResFailed) return false;
	g_fadeResFailed = true; // stays so unless everything below works

	std::string err;
	GLuint vs = compileShader(GL_VERTEX_SHADER, vertexShaderSrc, &err);
	GLuint fs = vs ? compileShader(GL_FRAGMENT_SHADER, blendFragmentSrc, &err) : 0;
	GLuint prog = 0;
	if (vs && fs) {
		prog = glCreateProgram();
		glAttachShader(prog, vs);
		glAttachShader(prog, fs);
		glBindAttribLocation(prog, 0, "aPos");
		glLinkProgram(prog);
		GLint ok = 0;
		glGetProgramiv(prog, GL_LINK_STATUS, &ok);
		if (!ok) { glDeleteProgram(prog); prog = 0; }
	}
	if (vs) glDeleteShader(vs);
	if (fs) glDeleteShader(fs);
	if (!prog) { printf("Fade: blend shader failed (%s), shaders are drawn straight to the screen\n", err.c_str()); return false; }

	bool good = true;
	for (int i = 0; i < 2 && good; i++) good = makeRenderTarget(g_fadeTex[i], g_fadeFbo[i], g_baseW, g_baseH);
	if (good) good = makeRenderTarget(g_lowTex, g_lowFbo, (g_baseW + 1) / 2, (g_baseH + 1) / 2);
	if (good) good = makeRenderTarget(g_baseTex, g_baseFbo, g_baseW, g_baseH);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (!good) {
		printf("Fade: off-screen buffers are not available, shaders are drawn straight to the screen\n");
		glDeleteProgram(prog);
		glDeleteFramebuffers(2, g_fadeFbo); glDeleteTextures(2, g_fadeTex);
		if (g_lowFbo) glDeleteFramebuffers(1, &g_lowFbo);
		if (g_lowTex) glDeleteTextures(1, &g_lowTex);
		if (g_baseFbo) glDeleteFramebuffers(1, &g_baseFbo);
		if (g_baseTex) glDeleteTextures(1, &g_baseTex);
		g_lowFbo = g_lowTex = g_baseFbo = g_baseTex = 0;
		return false;
	}
	g_fadeW = g_baseW;
	g_fadeH = g_baseH;
	g_blendProg = prog;
	g_blendLocA = glGetUniformLocation(prog, "uA");
	g_blendLocB = glGetUniformLocation(prog, "uB");
	g_blendLocMix = glGetUniformLocation(prog, "uMix");
	g_fadeResReady = true;
	g_fadeResFailed = false;
	printf("Fade: ready (off-screen images %dx%d and %dx%d)\n", g_baseW, g_baseH, (g_baseW + 1) / 2, (g_baseH + 1) / 2);
	return true;
}

// Decides the base size (see above) and resizes the off-screen images when it changed. Cheap: called every frame.
static void updateRenderSizes() {
	int bw = 1280, bh = 720;
	if (g_screenW < 1280 || g_screenH < 720) { bw = g_screenW; bh = g_screenH; }
	else if (g_docked && player::configInt("docked_1080", 0) != 0 && g_screenW >= 1920 && g_screenH >= 1080) { bw = 1920; bh = 1080; }
	if (bw != g_baseW || bh != g_baseH) {
		g_baseW = bw;
		g_baseH = bh;
		printf("Shaders are now drawn at %dx%d (screen %dx%d)\n", g_baseW, g_baseH, g_screenW, g_screenH);
	}
	if (g_fadeResReady && (g_fadeW != g_baseW || g_fadeH != g_baseH)) { // the images follow
		for (int i = 0; i < 2; i++) setTextureSize(g_fadeTex[i], g_baseW, g_baseH);
		setTextureSize(g_lowTex, (g_baseW + 1) / 2, (g_baseH + 1) / 2);
		setTextureSize(g_baseTex, g_baseW, g_baseH);
		glBindTexture(GL_TEXTURE_2D, 0);
		g_fadeW = g_baseW;
		g_fadeH = g_baseH;
	}
}

// Draws one shader over the whole bound framebuffer (the normal frame, or one of the fade buffers).
static void drawShaderPass(const ShaderProgram& sp, const ImageTex* imgs, float time, float dt, int frame, const float* mouse, GLuint vbo, int rw, int rh) {
	glUseProgram(sp.prog);
	glUniform3f(sp.iResolutionLoc, (float)rw, (float)rh, 1.0f);
	glUniform1f(sp.iTimeLoc, time);

	// Optional Shadertoy uniforms (only set if the shader declares them)
	if (sp.iTimeDeltaLoc != -1) glUniform1f(sp.iTimeDeltaLoc, dt);
	// NOTE: declare as "uniform int iFrame;" in the shader
	if (sp.iFrameLoc != -1) glUniform1i(sp.iFrameLoc, frame);
	if (sp.iMouseLoc != -1) { // the touch position is in 1280x720 units: scaled to the size this shader is drawn at
		const float sx = rw / 1280.0f, sy = rh / 720.0f;
		glUniform4f(sp.iMouseLoc, mouse[0] * sx, mouse[1] * sy, mouse[2] * sx, mouse[3] * sy);
	}
	if (sp.iChannelResolutionLoc != -1) {
		float res[12] = {
			(float)FFT_SIZE, 1.0f, 1.0f,
			(float)(FFT_SIZE / 2), 1.0f, 1.0f,
			(float)imgs[0].w, (float)imgs[0].h, 1.0f,
			(float)imgs[1].w, (float)imgs[1].h, 1.0f
		};
		glUniform3fv(sp.iChannelResolutionLoc, 4, res);
	}

	// Bind audio (0,1) and image (2,3) textures to the shader channels
	const GLuint channelTex[4] = { audioTexWaveform, audioTexSpectrum, imgs[0].id, imgs[1].id };
	for (int c = 0; c < 4; c++) {
		if (sp.iChannelLoc[c] != -1) {
			glActiveTexture(GL_TEXTURE0 + c);
			glBindTexture(GL_TEXTURE_2D, channelTex[c]);
			glUniform1i(sp.iChannelLoc[c], c);
		}
	}

	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	// Re-bind the vertex attributes before drawing
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
	glEnableVertexAttribArray(0);

	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// Copies a texture over the whole bound framebuffer (stretching it if the sizes differ)
static void blitTexture(GLuint tex, GLuint vbo) {
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glUseProgram(g_blendProg);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, tex);
	glUniform1i(g_blendLocA, 0);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, tex);
	glUniform1i(g_blendLocB, 1);
	glUniform1f(g_blendLocMix, 0.0f);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
	glEnableVertexAttribArray(0);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
}

// The off-screen image a shader of size w x h is drawn into first (see rendersize::targetFor). false = could not be made.
static bool pickTarget(int w, int h, GLuint& fbo, GLuint& tex) {
	switch (rendersize::targetFor(g_baseW, g_baseH, w, h)) {
	case rendersize::TARGET_BASE: fbo = g_baseFbo; tex = g_baseTex; return true;
	case rendersize::TARGET_HALF: fbo = g_lowFbo; tex = g_lowTex; return true;
	default: break;
	}
	for (ExtraTarget& e : g_extra) {
		if (e.fbo && e.w == w && e.h == h) { fbo = e.fbo; tex = e.tex; return true; }
	}
	for (ExtraTarget& e : g_extra) {
		if (e.fbo) continue; // a free one
		const bool ok = makeRenderTarget(e.tex, e.fbo, w, h);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glBindTexture(GL_TEXTURE_2D, 0);
		if (!ok) {
			glDeleteFramebuffers(1, &e.fbo);
			glDeleteTextures(1, &e.tex);
			e.fbo = e.tex = 0;
			return false;
		}
		e.w = w;
		e.h = h;
		fbo = e.fbo;
		tex = e.tex;
		return true;
	}
	ExtraTarget& e = g_extra[0]; // (cannot happen: only two sizes occur) make the first one fit
	setTextureSize(e.tex, w, h);
	glBindTexture(GL_TEXTURE_2D, 0);
	e.w = w;
	e.h = h;
	fbo = e.fbo;
	tex = e.tex;
	return true;
}

// Draws a shader into the framebuffer "targetFbo" (0 = the screen) of size tw x th, at the size that fits the shader:
// the base size, half of it for a "lowres" shader, 1280x720 for a "720p" shader (see rendersize.h). When that is not the
// size of the target, the shader is drawn into an off-screen image of its own size first and that is stretched over the target.
static void drawShaderTo(GLuint targetFbo, int tw, int th, const ShaderProgram& sp, const ImageTex* imgs, float time, float dt, int frame, const float* mouse, GLuint vbo) {
	int rw, rh;
	rendersize::sizeFor(g_baseW, g_baseH, sp.lowres, sp.res720, rw, rh);
	const bool sameSize = (rw == tw && rh == th);
	GLuint midFbo = 0, midTex = 0;
	if (sameSize || !ensureFadeResources() || !pickTarget(rw, rh, midFbo, midTex)) { // straight into the target (without off-screen images: at the target's own size)
		const int w = sameSize ? rw : tw, h = sameSize ? rh : th;
		glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
		glViewport(0, 0, w, h);
		drawShaderPass(sp, imgs, time, dt, frame, mouse, vbo, w, h);
	}
	else {
		glBindFramebuffer(GL_FRAMEBUFFER, midFbo);
		glViewport(0, 0, rw, rh);
		drawShaderPass(sp, imgs, time, dt, frame, mouse, vbo, rw, rh);
		glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
		glViewport(0, 0, tw, th);
		blitTexture(midTex, vbo);
	}
	glViewport(0, 0, g_screenW, g_screenH); // the rest of the frame (scroller, menus, models) is drawn at the full size
}

// The images a shader asks for with //!iChannel2 / //!iChannel3 (or the X-button image), loaded into fresh textures
// so the shader that is still on screen keeps its own. Channels the new shader does not set keep the live texture.
static void loadImageFresh(const std::string& path, ImageTex& slot) {
	for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) {
		if (g_img[c].id != 0 && g_img[c].path == path) { // already loaded: share it
			if (slot.id != g_img[c].id) { texRelease(slot.id); slot = g_img[c]; texShare(slot.id); }
			return;
		}
	}
	ImageTex t;
	if (loadImageTexture(path, t)) { texRelease(slot.id); slot = t; texCreate(t.id); }
}

static void prepareNextImages(const std::string& fragSource, ImageTex* out) {
	bool set[NUM_IMAGE_CHANNELS] = { false, false };
	std::istringstream in(fragSource);
	std::string line;
	int lineNo = 0;
	while (std::getline(in, line) && lineNo++ < 40) {
		for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) {
			const std::string key = "//!iChannel" + std::to_string(c + 2);
			const size_t p = line.find(key);
			if (p == std::string::npos) continue;
			const size_t q1 = line.find('"', p);
			const size_t q2 = (q1 == std::string::npos) ? std::string::npos : line.find('"', q1 + 1);
			if (q2 == std::string::npos) continue;
			const std::string name = line.substr(q1 + 1, q2 - q1 - 1);
			std::string full = name;
			if (name.find(':') == std::string::npos) {
				struct stat ist;
				full = "sdmc:/switch/shaderfun/images/" + name;
				if (stat(full.c_str(), &ist) != 0) full = "romfs:/images/" + name;
			}
			loadImageFresh(full, out[c]);
			set[c] = true;
		}
	}
	if (!set[0] && !g_imageFiles.empty()) loadImageFresh(g_imageFiles[g_imageIndex % g_imageFiles.size()], out[0]);
}

// --- prepared shaders ---
static void prepFree(Prep& p) {
	if (p.stage == Prep::EMPTY) return;
	if (p.prog.prog) glDeleteProgram(p.prog.prog);
	releaseImageSet(p.img);
	p = Prep();
}

// Does one small preparation step for the shader with this index (-1 = none wanted). true = it used this frame's step.
static bool prepStep(Prep& p, const std::vector<std::string>& files, int wantIndex, Uint32 now, float time, const float* mouse, GLuint vbo, int frame) {
	if (wantIndex < 0 || wantIndex >= (int)files.size()) { prepFree(p); return false; }
	if (p.stage != Prep::EMPTY && (p.index != wantIndex || p.path != files[wantIndex])) prepFree(p); // not what is wanted any more
	switch (p.stage) {
	case Prep::EMPTY: {
		p.index = wantIndex;
		p.path = files[wantIndex];
		struct stat st;
		p.mtime = (stat(p.path.c_str(), &st) == 0) ? st.st_mtime : 0;
		p.source = loadFile(p.path.c_str());
		for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) { p.img[c] = g_img[c]; texShare(p.img[c].id); } // shared with the live shader until the new one brings its own
		if (!p.source.empty()) prepareNextImages(p.source, p.img);
		p.stage = Prep::LOADED;
		g_prepLastStep = now;
		return true;
	}
	case Prep::LOADED:
		p.prog = p.source.empty() ? loadShaderProgram(fallbackFragmentShader, p.path + " (empty)", true)
		                          : loadShaderProgram(p.source.c_str(), p.path); // the slow compile + link
		if (!p.prog.prog) { prepFree(p); g_prepLastStep = now; return true; }
		p.stage = Prep::COMPILED;
		g_prepLastStep = now;
		return true;
	case Prep::COMPILED:
		// one hidden frame, so the driver finishes its work for this shader now and not when it is shown
		drawShaderTo(g_fadeFbo[1], g_fadeW, g_fadeH, p.prog, p.img, time, 0.016f, frame, mouse, vbo);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		//glFinish();
		p.stage = Prep::READY;
		g_prepLastStep = now;
		return true;
	case Prep::READY:
		return false;
	}
	return false;
}

// Keeps the next and previous shader prepared. Called every frame while smooth changes are on.
static void prepUpdate(const std::vector<std::string>& files, int currentShader, Uint32 now, float time, const float* mouse, GLuint vbo, int frame) {
	if (files.size() < 2) { prepFree(g_prepNext); prepFree(g_prepPrev); return; }
	if (now - g_prepLastStep < FADE_STEP_GAP_MS) return;
	int wantNext = shaderpick::peekIndex(files, currentShader, +1);
	int wantPrev = shaderpick::peekIndex(files, currentShader, -1);
	if (wantNext == currentShader) wantNext = -1;
	if (wantPrev == currentShader) wantPrev = -1;
	if (prepStep(g_prepNext, files, wantNext, now, time, mouse, vbo, frame)) return; // (next first: it is also used by the automatic change)
	//prepStep(g_prepPrev, files, wantPrev, now, time, mouse, vbo, frame); //we don't really need this because we will be going forward...
}

// The prepared shader becomes the live one. false = it is not (or no longer) usable; the caller loads the shader the slow way.
static bool prepIsUsable(const Prep& p, const std::vector<std::string>& files, int index) {
	if (p.stage != Prep::READY || p.index != index || index < 0 || index >= (int)files.size() || p.path != files[index]) return false;
	struct stat st;
	const time_t mt = (stat(p.path.c_str(), &st) == 0) ? st.st_mtime : 0;
	return mt == p.mtime; // the file was not changed meanwhile (for example uploaded again by FTP)
}

static bool prepAdopt(Prep& p, const std::vector<std::string>& files, int index, ShaderProgram& shader) {
	if (!prepIsUsable(p, files, index)) return false;
	glDeleteProgram(shader.prog);
	ImageTex old[NUM_IMAGE_CHANNELS];
	for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) { old[c] = g_img[c]; g_img[c] = p.img[c]; }
	shader = p.prog;
	g_shaderMtime = p.mtime;
	releaseImageSet(old);
	applyChannelDirectives(p.source, p.path, false); // scroller / model / audio flags (the images are already in place)
	p = Prep(); // everything it held now belongs to the live shader
	return true;
}

struct PendingDelete {
    GLuint prog = 0;
    ImageTex img[NUM_IMAGE_CHANNELS];
    int framesLeft = 0;
};
static std::vector<PendingDelete> g_pendingDeletes;

static void queueDelete(ShaderProgram& sp, ImageTex* imgs, int delayFrames = 4) {
    PendingDelete d;
    d.prog = sp.prog;
    for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) d.img[c] = imgs[c];
    d.framesLeft = delayFrames;
    sp.prog = 0;                     // caller no longer owns it
    for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) imgs[c] = ImageTex();
    g_pendingDeletes.push_back(d);
}

static void processPendingDeletes() {
    for (size_t i = 0; i < g_pendingDeletes.size(); ) {
        if (--g_pendingDeletes[i].framesLeft > 0) { ++i; continue; }
        if (g_pendingDeletes[i].prog) glDeleteProgram(g_pendingDeletes[i].prog);
        releaseImageSet(g_pendingDeletes[i].img);
        g_pendingDeletes[i] = g_pendingDeletes.back();
        g_pendingDeletes.pop_back();
    }
}

// Throws away a fade in progress (manual switches, list changes...): the live shader stays.
static void fadeCancel() {
	Fade& f = g_fade;
	if (f.stage == Fade::IDLE) return;
	if (f.oldProg.prog) queueDelete(f.oldProg, f.oldImg, 4); //glDeleteProgram(f.oldProg.prog);
	//releaseImageSet(f.oldImg);
	f.oldProg = ShaderProgram();
	f.source.clear();
	f.path.clear();
	f.directivesApplied = false;
	f.stage = Fade::IDLE;
}

// halfway through the fade the new shader's scroller / model / audio settings take over
static void fadeApplyDirectives() {
	g_fade.directivesApplied = true;
	applyChannelDirectives(g_fade.source, g_fade.path, false); // (its images were loaded earlier)
}

static void fadeFinish() {
	Fade& f = g_fade;
	if (f.stage != Fade::FADING) return;
	if (!f.directivesApplied) fadeApplyDirectives();
	if (f.oldProg.prog) queueDelete(f.oldProg, f.oldImg, 4); //glDeleteProgram(f.oldProg.prog);
	//releaseImageSet(f.oldImg);
	f.oldProg = ShaderProgram();
	f.source.clear();
	f.path.clear();
	f.stage = Fade::IDLE;
}

// One frame of the cross-fade: old shader and new shader each into their own image, then blend them onto the screen.
static void drawFadeFrame(float p, const ShaderProgram& live, float time, float dt, int frame, const float* mouse, GLuint vbo) {
	drawShaderTo(g_fadeFbo[0], g_fadeW, g_fadeH, g_fade.oldProg, g_fade.oldImg, time, dt, frame, mouse, vbo);
	drawShaderTo(g_fadeFbo[1], g_fadeW, g_fadeH, live, g_img, time, dt, frame, mouse, vbo);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	const float s = p * p * (3.0f - 2.0f * p); // smoothstep
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glUseProgram(g_blendProg);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, g_fadeTex[0]);
	glUniform1i(g_blendLocA, 0);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, g_fadeTex[1]);
	glUniform1i(g_blendLocB, 1);
	glUniform1f(g_blendLocMix, s);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
	glEnableVertexAttribArray(0);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	// let go of the fade images so they are never both sampled and drawn into
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
}

// The automatic change, when it is due: fade to the prepared "next" shader (instead of loading it the slow way).
static void fadeAutoStep(const std::vector<std::string>& files, int& currentShader, ShaderProgram& shader, Uint32& lastShaderChange,
	Uint32 elapsedMs, Uint32 intervalMs) {
	Fade& f = g_fade;
	if (f.stage == Fade::FADING || elapsedMs < intervalMs) return;
	const Uint32 now = SDL_GetTicks();
	Prep& p = g_prepNext;
	if (p.stage != Prep::READY && elapsedMs < intervalMs + PREP_LATE_MS) return; // wait for it (it is being prepared)

	const int before = currentShader;
	const int idx = shaderpick::pickIndex(files, currentShader, +1); // follows "Shader order" and "Shader list"; agrees with the prepared one
	if (shaderpick::consumeFallbackNotice()) ui::toast("No favourites for this mode yet - using all shaders");
	if (idx == before) { lastShaderChange = now; return; }
	currentShader = idx;

	if (!prepIsUsable(p, files, idx)) { // not prepared in time (or the file changed): the slow way, as without smooth changes
		prepFree(p);
		glDeleteProgram(shader.prog);
		shader = loadShaderFromFile(files[idx]);
		announceShader(files[idx]);
		lastShaderChange = now;
		return;
	}

	// start the fade: the prepared shader becomes the live one, the old one stays until the fade is over
	f.oldProg = shader;
	for (int c = 0; c < NUM_IMAGE_CHANNELS; c++) { f.oldImg[c] = g_img[c]; g_img[c] = p.img[c]; }
	shader = p.prog;
	g_shaderMtime = p.mtime;
	f.path = p.path;
	f.source = p.source;
	f.directivesApplied = false;
	f.fadeStart = now;
	f.stage = Fade::FADING;
	p = Prep(); // everything it held now belongs to the fade / the live shader
	lastShaderChange = now;
	announceShader(f.path);
}

void rescanShaders(std::vector<std::string>& shaderFiles, int& currentShader) {
	printf("Rescanning shaders...\n");

	// Clear current list
	shaderFiles.clear();

	shaderFiles = buildShaderList();

	// Reset to first shader if current is out of bounds
	if (currentShader >= (int)shaderFiles.size()) {  // Cast to int for comparison
		currentShader = 0;
	}

	printf("Rescan complete: Found %zu shaders\n", shaderFiles.size());
}

// Remembers what is on screen so the next launch starts where this one ended (the player saves the music side itself)
static void saveVisualState(const std::vector<std::string>& shaderFiles, int currentShader) {
	player::setConfigString("last_shader",
		(currentShader >= 0 && currentShader < (int)shaderFiles.size()) ? shaderFiles[currentShader] : std::string(), false);
	player::setConfigString("last_image",
		g_imageFiles.empty() ? std::string() : g_imageFiles[g_imageIndex % (int)g_imageFiles.size()], false);
	player::setConfigString("last_model", model3d::currentFileName(), false);
	player::setConfigString("last_material", model3d::materialName(), false);
	player::setConfigInt("last_scroller", g_scrollerEnabled ? 1 : 0); // saves config.ini too
}

static void radioLog(const char* line) { smbnet::trace("radio: %s", line); }

int main(int argc, char* argv[]) {
	// An update that was downloaded but could not be installed when the app last closed (it closed in an unexpected way) is installed
	// now, before romfsInit(): nothing has the .nro open yet. When it worked, the new version is started and this one ends at once.
	if (updatecheck::applyPendingAtStartup(argc > 0 ? argv[0] : nullptr)) return 0;
	atexit(exitLogAtExit);

	nxlinkStdio(); // log to nxlink if running
	appletSetMediaPlaybackState(true); // Set media playback state to prevent switch sleeping

	//Toggle FTP Server Button vars
	Uint32 startTicks = SDL_GetTicks();
	bool running = true;
	Uint32 lastShaderChange = 0;
	int frameCount = 0;
	//

	// Initialize ROMFS
	Result rc = romfsInit();
	if (R_FAILED(rc)) {
		printf("Failed to initialize ROMFS: 0x%x\n", rc);
	}
	else {
		printf("ROMFS initialized successfully\n");
	}


	padConfigureInput(1, HidNpadStyleSet_NpadStandard);
	padInitializeDefault(&pad);
	hidInitializeTouchScreen();
	hidsysInitialize();
	g_nifmReady = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
	g_lblReady = R_SUCCEEDED(lblInitialize()); // (only used for "backlight off" when the screen is idle)

	bool network_available = false;

	// Keep the socket service alive for the whole lifetime of the app.
	// (SMB, last.fm, scrobble, remote and FTP all share it.)
	if (R_FAILED(socketInitializeDefault())) {
		printf("Network unavailable\n");
		network_available = false;
	} else {
		network_available = print_ip_local();
	}

	// FTP only needs its config + tracking arrays; it no longer owns the socket service.
	bool ftpReady = false;
	if (network_available) {
		if (!ftp_init()) {
			printf("Failed to initialize FTP server\n");
		} else {
			ftpReady = true;
			printf("FTP server initialized - Press Minus to start/stop\n");
		}
	}

	// Initialize SDL with audio support
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
		printf("SDL_Init failed: %s\n", SDL_GetError());
		return -1;
	}

	if ((IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG) & (IMG_INIT_PNG | IMG_INIT_JPG)) == 0) {
		printf("IMG_Init failed: %s\n", IMG_GetError());
	}
	if (TTF_Init() < 0) {
		printf("TTF_Init failed: %s\n", TTF_GetError());
	}

	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24); // needed for 3D models

	// Docked the picture is 1920x1080, handheld 1280x720: the window gets the size of the mode the app is started in
	const bool dockedAtStart = (appletGetOperationMode() == AppletOperationMode_Console);
	SDL_Window* window = SDL_CreateWindow("Shaderfun Switch - Audio Reactive",
		SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		dockedAtStart ? 1920 : 1280, dockedAtStart ? 1080 : 720, SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
	if (!window && dockedAtStart) { // (the usual size, if that was not possible)
		window = SDL_CreateWindow("Shaderfun Switch - Audio Reactive",
			SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
			1280, 720, SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
	}

	if (!window) {
		printf("Failed to create window: %s\n", SDL_GetError());
		return -1;
	}

	SDL_GLContext glContext = SDL_GL_CreateContext(window);
	if (!glContext) {
		printf("Failed to create OpenGL context: %s\n", SDL_GetError());
		return -1;
	}

	// Initialize audio system
	bool audioInitialized = initAudio();
	printf("Audio system %s\n", audioInitialized ? "initialized successfully" : "failed to initialize");

	// Register audio effect callback
	Mix_RegisterEffect(MIX_CHANNEL_POST, audioEffectCallback, NULL, NULL);

	// Test OpenGL functionality
	printf("OpenGL vendor: %s\n", glGetString(GL_VENDOR));
	printf("OpenGL renderer: %s\n", glGetString(GL_RENDERER));
	printf("OpenGL version: %s\n", glGetString(GL_VERSION));

	// Critical OpenGL setup
	{ // the real size of the picture (the system may not give the size that was asked for)
		int w = 0, h = 0;
		SDL_GL_GetDrawableSize(window, &w, &h);
		if (w <= 0 || h <= 0) SDL_GetWindowSize(window, &w, &h);
		if (w > 0 && h > 0) { g_screenW = w; g_screenH = h; }
		printf("Screen: %dx%d\n", g_screenW, g_screenH);
	}
	glViewport(0, 0, g_screenW, g_screenH);

	// Test OpenGL rendering with a simple color
	glClearColor(1.0f, 0.0f, 0.0f, 1.0f); // Red
	glClear(GL_COLOR_BUFFER_BIT);
	SDL_GL_SwapWindow(window);
	SDL_Delay(500); // Show red for half second

	glClearColor(0.0f, 1.0f, 0.0f, 1.0f); // Green
	glClear(GL_COLOR_BUFFER_BIT);
	SDL_GL_SwapWindow(window);
	SDL_Delay(500); // Show green for half second

	glClearColor(0.0f, 0.0f, 0.0f, 1.0f); // Back to black
	glClear(GL_COLOR_BUFFER_BIT);
	SDL_GL_SwapWindow(window);

	printf("OpenGL state test completed.\n");

	// Quad vertices
	GLfloat vertices[] = {
		-1.0f, -1.0f,
		 1.0f, -1.0f,
		-1.0f,  1.0f,
		 1.0f,  1.0f
	};

	// Create VBO (Vertex Buffer Object)
	GLuint vbo;
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);

	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
	glEnableVertexAttribArray(0);

	// Initialize audio textures
	glGenTextures(1, &audioTexWaveform);
	glBindTexture(GL_TEXTURE_2D, audioTexWaveform);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	glGenTextures(1, &audioTexSpectrum);
	glBindTexture(GL_TEXTURE_2D, audioTexSpectrum);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	// Check directories first
	checkDirectories();

	// Image textures for iChannel2/iChannel3 (must run before the first shader loads)
	initImageTextures();

	// Sinus scroller overlay: font from the SD card first (so you can swap it), then the built-in one
	{
		const char* fontCandidates[] = { "sdmc:/switch/shaderfun/font.ttf", "romfs:/font.ttf" };
		bool scrollerOk = false;
		for (const char* p : fontCandidates) {
			if (!scrollerOk) scrollerOk = scroller_init(p, 1280, 720);
		}
		if (scrollerOk) scroller_poll_text_file("sdmc:/switch/shaderfun/scroller.txt");
		else printf("Scroller disabled: no usable font found\n");
	}

	// Music player core + overlay UI
	mkdir("sdmc:/switch/shaderfun", 0777); // make sure the config folder exists
	usbdrive::start(); // USB drives in the dock (needs libusbhsfs); fails quietly when it is not available
	player::init("sdmc:/switch/shaderfun/config.ini");
	if (audioInitialized) restoreEqualizerSettings(); // (needs the settings player::init just loaded)
	db::init("sdmc:/switch/shaderfun/library.db"); // the music catalogue (see db.h)
	smblib::init();                                // loads the network library from it (see smblib.h)
	usblib::init();                                // ... and the USB libraries (see usblib.h)
	history::init();                               // the play history (its own file, see history.h)
	scrobble::init();                              // sends the plays to ListenBrainz (see scrobble.h)
	lastfm::init();                                // ... and to Last.fm (see lastfm.h)
	remote::init();                                // the phone remote, when it is switched on (see remote.h)
	radio::setLogger(radioLog);                    // internet radio (see radio.h): its log lines go to smb.log
	radiolist::init();                             // ... and the list of stations (radio.txt)
	library::init("sdmc:/switch/shaderfun/library.idx");
	library::startScan(player::musicFolder()); // indexes the music folder in the background (cached after the first run)
	bool plReady = false;
	ui::addFontFile("sdmc:/switch/shaderfun/ui_font.ttf"); // optional user font
	ui::addFontFile("romfs:/ui_font.ttf");                 // bundled font (Latin, Greek, Cyrillic)
	// The Switch system fonts supply characters the bundled font doesn't have (Japanese, Korean, Chinese...)
	if (R_SUCCEEDED(plInitialize(PlServiceType_User))) {
		plReady = true;
		const PlSharedFontType fontTypes[] = { PlSharedFontType_Standard, PlSharedFontType_ChineseSimplified,
			PlSharedFontType_ChineseTraditional, PlSharedFontType_KO };
		for (PlSharedFontType ft : fontTypes) {
			PlFontData fd;
			if (R_SUCCEEDED(plGetSharedFontByType(&fd, ft)) && fd.address) ui::addFontMemory(fd.address, fd.size);
		}
	}
	if (!ui::init(1280, 720)) printf("Player UI disabled\n");

	// 3D model layer (OBJ files from sdmc:/switch/shaderfun/models/)
	if (!model3d::init()) printf("3D model support disabled\n");

	// Scan shader directories with fallback logic
	std::vector<std::string> shaderFiles;

	g_docked = (appletGetOperationMode() == AppletOperationMode_Console);
	printf("Console is %s\n", g_docked ? "docked (TV mode)" : "in handheld mode");
	shaderFiles = buildShaderList();
	g_forceShaderScan = false;

	// If both directories are empty or don't exist, use fallback
	if (shaderFiles.empty()) {
		printf("No .frag files found in any directory. Using fallback shader.\n");
	}

	int currentShader = 0;
	shaderpick::load();                                   // favourites and the order / list settings
	ui::bindShaders(&shaderFiles, &currentShader);       // the menu's Shaders page shows this list

	// Pick up where the last session ended: same shader and image
	{
		const std::string lastShader = player::configString("last_shader");
		for (size_t i = 0; i < shaderFiles.size() && !lastShader.empty(); i++)
			if (shaderFiles[i] == lastShader) { currentShader = (int)i; break; }
		const std::string lastImage = player::configString("last_image");
		for (size_t i = 0; i < g_imageFiles.size() && !lastImage.empty(); i++)
			if (g_imageFiles[i] == lastImage) { g_imageIndex = (int)i; break; }
	}

	ShaderProgram shader = shaderFiles.empty() ?
		loadShaderProgram(fallbackFragmentShader) :
		loadShaderFromFile(shaderFiles[currentShader]);

	// ...and the same model, material and scroller (after the shader, whose directives may have set their own)
	{
		const std::string lastModel = player::configString("last_model");
		if (!lastModel.empty() && model3d::count() > 0) model3d::selectByName(lastModel);
		const std::string lastMaterial = player::configString("last_material");
		if (!lastMaterial.empty()) model3d::setMaterialByName(lastMaterial);
		const int lastScroller = player::configInt("last_scroller", -1);
		if (lastScroller >= 0 && scroller_ready()) g_scrollerEnabled = (lastScroller != 0);
	}

	// Add FTP state variable
	bool ftpEnabled = false;
	Uint32 lastFtpToggle = 0;

	while (running) {
		// Lets libnx process system messages (dock/undock, HOME menu, close request)
		if (!appletMainLoop()) break;
		if (updateOperationMode()) {
			printf("Operation mode changed: now %s\n", g_docked ? "docked" : "handheld");
			g_forceShaderScan = true;
			g_modeToastPending = true;
		}

		{ // the picture can change size (docking): follow it, and decide what size the shaders are drawn at
			int w = 0, h = 0;
			SDL_GL_GetDrawableSize(window, &w, &h);
			if (w > 0 && h > 0 && (w != g_screenW || h != g_screenH)) {
				g_screenW = w;
				g_screenH = h;
				glViewport(0, 0, w, h);
				printf("Screen is now %dx%d\n", w, h);
			}
			updateRenderSizes();
		}

		frameCount++;

		smbscan::poll(); // shows a message when the SMB scan has finished
		usbscan::poll(); // ... and the USB drive scan
		radiolist::poll(); // the station list, when radio.txt was edited from outside
		smbprobe::poll(); // is the network share reachable? (checked in the background)
		scrobble::poll(); // plays that wait to be sent to ListenBrainz
		lastfm::poll();   // ... and to Last.fm
		remote::poll();   // commands from the phone remote, and what is playing for its page
		{ // the play history counts how long you really listen to a song
			static uint32_t lastHistTick = SDL_GetTicks();
			const uint32_t nowHist = SDL_GetTicks();
			history::update((nowHist - lastHistTick) / 1000.0f);
			lastHistTick = nowHist;
		}
		alllib::poll();  // keeps the main menu library up to date with what is connected

		// Save the state every 20 s, so a crash or a power-off loses very little
		{
			static Uint32 lastStateSave = SDL_GetTicks();
			if (SDL_GetTicks() - lastStateSave > 20000) {
				lastStateSave = SDL_GetTicks();
				saveVisualState(shaderFiles, currentShader);
				player::saveState();
			}
		}

		padUpdate(&pad);
		u64 kDown = padGetButtonsDown(&pad);

		// Idle screen: any input resets the timer; after the set time the picture goes black until the next press or touch
		bool inputBlocked = false;
		{
			const u64 heldNow = padGetButtons(&pad);
			HidTouchScreenState touchProbe = {};
			hidGetTouchScreenStates(&touchProbe, 1);
			const HidAnalogStickState stL = padGetStickPos(&pad, 0), stR = padGetStickPos(&pad, 1);
			const bool stickMoved = abs(stL.x) > 12000 || abs(stL.y) > 12000 || abs(stR.x) > 12000 || abs(stR.y) > 12000;
			const bool anyInput = heldNow != 0 || touchProbe.count > 0 || stickMoved;
			const uint32_t nowT = SDL_GetTicks();
			if (anyInput) g_lastInputTick = nowT;
			const int idleSecs = player::configInt("idle_secs", 0);
			if (!g_screenBlank && idleSecs > 0 && nowT - g_lastInputTick >= (uint32_t)idleSecs * 1000u) {
				g_screenBlank = true;
				printf("Screen: idle for %d s, black\n", idleSecs);
			}
			else if (g_screenBlank && (anyInput || idleSecs <= 0)) {
				g_screenBlank = false;
				g_inputSwallow = anyInput; // that press only wakes the screen
				printf("Screen: back on\n");
			}
			if (g_inputSwallow && !anyInput) g_inputSwallow = false;
			inputBlocked = g_screenBlank || g_inputSwallow;
			updateBacklight();
		}
		if (inputBlocked) kDown = 0;

		// Music player overlay: it takes the buttons/touches it uses; the rest continue below
		ui::Result uiRes;
		{
			static const struct { u64 pad; uint32_t ui; } uiMap[] = {
				{ HidNpadButton_Up, ui::BTN_UP }, { HidNpadButton_Down, ui::BTN_DOWN },
				{ HidNpadButton_Left, ui::BTN_LEFT }, { HidNpadButton_Right, ui::BTN_RIGHT },
				{ HidNpadButton_A, ui::BTN_A }, { HidNpadButton_B, ui::BTN_B },
				{ HidNpadButton_X, ui::BTN_X }, { HidNpadButton_Y, ui::BTN_Y },
				{ HidNpadButton_L, ui::BTN_L }, { HidNpadButton_R, ui::BTN_R },
				{ HidNpadButton_ZL, ui::BTN_ZL }, { HidNpadButton_ZR, ui::BTN_ZR },
				{ HidNpadButton_StickR, ui::BTN_R3 }, { HidNpadButton_StickL, ui::BTN_L3 },
				{ HidNpadButton_StickLUp, ui::BTN_LS_UP }, { HidNpadButton_StickLDown, ui::BTN_LS_DOWN },
				{ HidNpadButton_StickLLeft, ui::BTN_LS_LEFT }, { HidNpadButton_StickLRight, ui::BTN_LS_RIGHT },
				{ HidNpadButton_StickRLeft, ui::BTN_RS_LEFT }, { HidNpadButton_StickRRight, ui::BTN_RS_RIGHT },
				{ HidNpadButton_StickRUp, ui::BTN_RS_UP }, { HidNpadButton_StickRDown, ui::BTN_RS_DOWN } };
			static Uint32 lastUiTicks = SDL_GetTicks();
			const Uint32 nowUiTicks = SDL_GetTicks();
			const u64 kHeld = padGetButtons(&pad);
			ui::Input uin;
			uin.dt = (nowUiTicks - lastUiTicks) / 1000.0f;
			lastUiTicks = nowUiTicks;
			for (const auto& m : uiMap) {
				if (kDown & m.pad) uin.down |= m.ui;
				if (!inputBlocked && (kHeld & m.pad)) uin.held |= m.ui;
			}
			HidTouchScreenState uiTouch = {};
			if (!inputBlocked) hidGetTouchScreenStates(&uiTouch, 1);
			if (uiTouch.count > 0) {
				uin.touching = true;
				uin.touchX = (float)uiTouch.touches[0].x;
				uin.touchY = (float)uiTouch.touches[0].y;
			}
			uiRes = ui::update(uin);
			for (const auto& m : uiMap) {
				if (uiRes.consumedButtons & m.ui) kDown &= ~m.pad;
			}
		}

		if (kDown & HidNpadButton_Plus) running = false;
		if (uiRes.requestQuit) running = false; // sleep timer: close the app (state is saved on the way out)

		// FTP server toggle with Minus button (with debouncing)
		{ // (the FTP part: Minus checks for Wi-Fi itself)

			/*
			if (kDown & HidNpadButton_X && ftpEnabled) {
				static LedState testPattern = LED_SOLID;
				toggle_led(testPattern);
				testPattern = static_cast<LedState>((testPattern + 1) % 5); // Cycle through patterns
				printf("LED pattern: %d\n", testPattern);
			}
			*/

			bool ftpBlocked = false; // Minus pressed to start the server, but it cannot be started
			if ((kDown & HidNpadButton_Minus) && (SDL_GetTicks() - lastFtpToggle > 500) && !ftpEnabled) {
				if (!wifiConnected()) {
					ftpBlocked = true;
					ui::toast("Wi-Fi is off or not connected. Turn Wi-Fi on first, then press Minus again");
				}
				else if (!ftpReady) { // Wi-Fi was off when the app started: set the server up now
					ftpReady = ftp_init();
					if (!ftpReady) {
						ftpBlocked = true;
						ui::toast("The FTP server could not be set up");
					}
				}
				if (ftpBlocked) lastFtpToggle = SDL_GetTicks();
			}

			if (!ftpBlocked && (kDown & HidNpadButton_Minus) && (SDL_GetTicks() - lastFtpToggle > 500)) {
				ftpEnabled = !ftpEnabled;
				lastFtpToggle = SDL_GetTicks();

				if (ftpEnabled) {
					ftp_start(&pad);
					printf("FTP server started\n");
					ui::toast("FTP server started (port " + std::to_string(ftp_get_port()) + ", user " + ftp_get_username() + ")");
					turn_led_on(LED_BREATHING);  // Start with breathing pattern
					wasClientConnected = false;   // Reset connection state
					currentLedPatternSet = true;
					ftpEnabled = true;
				}
				else {
					ftp_stop(&pad);
					printf("FTP server stopped\n");
					ui::toast("FTP server stopped");
					turn_led_off();
					ftpEnabled = false;
					// No re-init needed — tracking arrays and the process-wide
					// socket service stay alive so enable/disable is cheap and safe.
				}
			}

			// Update FTP server if running
			if (ftp_is_running()) {
				ftp_update();
			}


			if (ftpEnabled && ftp_is_running()) {
				bool isClientConnected = user_connected();

				// Only change LED pattern when connection state changes
				if (isClientConnected != wasClientConnected) {
					if (isClientConnected) {
						// Client just connected - set solid pattern
						turn_led_on(LED_SOLID);
						printf("FTP client connected - LED set to SOLID\n");
					}
					else {
						// Client just disconnected - set breathing pattern
						turn_led_on(LED_BREATHING);
						printf("FTP client disconnected - LED set to BREATHING\n");
					}
					wasClientConnected = isClientConnected;
					currentLedPatternSet = true;
				}
			}
			else if (currentLedPatternSet) {
				// FTP is not running, ensure LED is off and reset state
				if (g_led_state) {
					turn_led_off();
				}
				wasClientConnected = false;
				currentLedPatternSet = false;
			}
		}

		// B: show/hide the sinus scroller
		if ((kDown & HidNpadButton_B) && scroller_ready()) g_scrollerEnabled = !g_scrollerEnabled;

		// X: cycle the image shown on iChannel2
		if ((kDown & HidNpadButton_X) && !g_imageFiles.empty()) {
			g_imageIndex = (g_imageIndex + 1) % (int)g_imageFiles.size();
			loadImageTexture(g_imageFiles[g_imageIndex], g_img[0]);
		}
		
		// 3D model controls (right stick)
		//  - Horizontal flick: right = show lyrics, left = hide them
		//  - Vertical: zoom (or free-look pitch when ZL held)
		//  - Hold ZL + right stick: free-look orbit (disables auto-rotate)
		//  - Hold ZR + horizontal flick: cycle material preset
		{
			static Uint32 lastMatSwitch = 0;
			static Uint32 lastCamTicks = SDL_GetTicks();
			const Uint32 nowCam = SDL_GetTicks();
			const float camDt = (nowCam - lastCamTicks) / 1000.0f;
			lastCamTicks = nowCam;

			HidAnalogStickState stick = padGetStickPos(&pad, 1); // right stick
			if (inputBlocked) { stick.x = 0; stick.y = 0; }
			const s32 DEAD = 18000;
			const u64 kHeld = inputBlocked ? 0 : padGetButtons(&pad);
			const bool lookHeld = (kHeld & HidNpadButton_ZL) != 0;
			const bool matHeld  = (kHeld & HidNpadButton_ZR) != 0;

			float sx = 0.0f, sy = 0.0f;
			const bool menuOpen = ui::libraryOpen(); // the right stick browses letters in the library
			if (menuOpen) { stick.x = 0; stick.y = 0; }
			if (abs(stick.x) > DEAD) sx = stick.x / 32767.0f;
			if (abs(stick.y) > DEAD) sy = stick.y / 32767.0f;

			model3d::updateCamera(camDt, sx, sy, lookHeld);

			// Right stick right / left = show / hide the lyrics (one flick each; it has to return to the middle first)
			{
				static bool lyricsArmed = true;
				if (abs(stick.x) < DEAD / 2) lyricsArmed = true;
				if (lyricsArmed && !lookHeld && !matHeld && !menuOpen) {
					const bool queueMode = player::configInt("rs_queue", 0) != 0; // Settings: "Right stick left / right"
					if (stick.x > DEAD) { lyricsArmed = false; if (queueMode) ui::queueShow(true); else ui::lyricsShow(true); }
					else if (stick.x < -DEAD) { lyricsArmed = false; if (queueMode) ui::queueShow(false); else ui::lyricsShow(false); }
				}
			}

			if (matHeld && SDL_GetTicks() - lastMatSwitch > 350) {
				if (stick.x > DEAD) {
					ui::toast("Material: " + model3d::nextMaterial());
					lastMatSwitch = SDL_GetTicks();
				} else if (stick.x < -DEAD) {
					ui::toast("Material: " + model3d::prevMaterial());
					lastMatSwitch = SDL_GetTicks();
				}
			}
		}

		// Periodic model folder rescan (FTP uploads of new .obj files)
		{
			static Uint32 lastModelScan = 0;
			if (SDL_GetTicks() - lastModelScan > 4000) {
				lastModelScan = SDL_GetTicks();
				int prev = model3d::count();
				model3d::rescan();
				if (model3d::count() != prev) {
					ui::toast("Models: " + std::to_string(model3d::count()) + " found");
				}
			}
		}

		// Auto-reload the current shader when its file changes (e.g. after an FTP upload)
		{
			static Uint32 lastMtimeCheck = 0;
			if (!shaderFiles.empty() && SDL_GetTicks() - lastMtimeCheck > 1000) {
				lastMtimeCheck = SDL_GetTicks();
				scroller_poll_text_file("sdmc:/switch/shaderfun/scroller.txt");
				struct stat st;
				if (stat(shaderFiles[currentShader].c_str(), &st) == 0 && st.st_mtime != g_shaderMtime) {
					printf("Shader file changed, reloading\n");
					fadeCancel();
					glDeleteProgram(shader.prog);
					shader = loadShaderFromFile(shaderFiles[currentShader]);
				}
			}
		}

		// Touchscreen -> iMouse (Shadertoy convention: xy = position, zw = click position,
		// zw negative when not pressed; y is measured from the bottom)
		static float mouse[4] = { 0, 0, 0, 0 };
		static bool wasTouching = false;
		{
			HidTouchScreenState touch = {};
			if (!inputBlocked) hidGetTouchScreenStates(&touch, 1);
			if (touch.count > 0 && !uiRes.consumedTouch) {
				float tx = (float)touch.touches[0].x;
				float ty = 720.0f - (float)touch.touches[0].y;
				if (!wasTouching) { mouse[2] = tx; mouse[3] = ty; }
				mouse[0] = tx;
				mouse[1] = ty;
				wasTouching = true;
			}
			else if (wasTouching) {
				mouse[2] = -fabsf(mouse[2]);
				mouse[3] = -fabsf(mouse[3]);
				wasTouching = false;
			}
		}

		// Music player: moves on to the next track when one ends
		player::update();

		// Show the current track in the scroller whenever the track changes
		{
			static uint32_t lastTrackChange = 0;
			if (player::trackChangeCounter() != lastTrackChange) {
				lastTrackChange = player::trackChangeCounter();
				if (scroller_ready()) scroller_set_now_playing(player::nowPlayingText());
			}
		}

		// Update check (Settings: "Check for updates"): starts the GitHub lookup when it is due; when a newer release exists the
		// scroller starts with a message about it (and a toast says so once). Switching the setting off removes the message again.
		{
			static Uint32 lastUpdateTick = 0;
			static bool noticeShown = false;
			if (SDL_GetTicks() - lastUpdateTick > 2000) {
				lastUpdateTick = SDL_GetTicks();
				updatecheck::maintain(wifiConnected());
				const bool want = updatecheck::enabled() && updatecheck::available();
				if (want != noticeShown) {
					noticeShown = want;
					if (scroller_ready()) scroller_set_notice(want ? updatecheck::message() : std::string());
					if (want) ui::toast("Update available: ShaderFun " + updatecheck::latestVersion() + " - see the Releases page on GitHub");
				}
			}
		}

		// Shader updates (Settings: "Check for new shaders"): looks for a newer shader pack on GitHub, and when one was installed
		// the shader and model lists are refreshed at once (no restart is needed: only files in switch/shaderfun were changed).
		{
			static Uint32 lastShaderUpdTick = 0;
			static bool shaderNoticeShown = false;
			if (SDL_GetTicks() - lastShaderUpdTick > 2000) {
				lastShaderUpdTick = SDL_GetTicks();
				shaderupdate::maintain(wifiConnected());
				const bool want = shaderupdate::enabled() && shaderupdate::available();
				if (want && !shaderNoticeShown) ui::toast("New shaders available: " + shaderupdate::latestVersion() + " - Settings > Updates");
				shaderNoticeShown = want;
			}
			std::string installedMsg;
			if (shaderupdate::takeInstalled(installedMsg)) {
				g_forceShaderScan = true; // the shader list is rebuilt on this frame
				model3d::rescan();
				ui::toast(installedMsg);
			}
		}

		// An update was downloaded and unpacked (Settings: "Download and install"): leave the loop. The new files are moved into
		// place at the very end of main(), once the .nro is no longer in use.
		{
			static Uint32 updateReadyAt = 0;
			if (updatecheck::installReady()) {
				if (!updateReadyAt) { updateReadyAt = SDL_GetTicks(); ui::toast(updatecheck::relaunchEnabled() ? "Update ready - ShaderFun is restarting..." : "Update ready - ShaderFun is closing: start it again to use the new version"); }
				else if (SDL_GetTicks() - updateReadyAt > 1500) running = false;
			}
		}

		// Keep the shader list current: picks up shaders added/removed over FTP, and follows docking/undocking
		{
			static Uint32 lastShaderScan = 0;
			if (g_forceShaderScan || SDL_GetTicks() - lastShaderScan > 3000) {
				g_forceShaderScan = false;
				lastShaderScan = SDL_GetTicks();
				g_scanQuiet = true;
				std::vector<std::string> fresh = buildShaderList();
				g_scanQuiet = false;
				const bool listChanged = (fresh != shaderFiles);
				if (listChanged) {
					fadeCancel(); // the prepared shader's number is only valid for the old list
					const std::string curPath = shaderFiles.empty() ? std::string() : shaderFiles[currentShader];
					shaderFiles = fresh;
					bool stillThere = false;
					for (size_t i = 0; i < shaderFiles.size(); i++) {
						if (shaderFiles[i] == curPath) { currentShader = (int)i; stillThere = true; break; }
					}
					if (!stillThere) { // e.g. the current shader is docked-only and we just undocked
						currentShader = 0;
						if (!shaderFiles.empty()) {
							fadeCancel();
							glDeleteProgram(shader.prog);
							shader = loadShaderFromFile(shaderFiles[0]);
						}
					}
					printf("Shader list updated: %zu shaders\n", shaderFiles.size());
				}
				if (g_modeToastPending) {
					g_modeToastPending = false;
					ui::toast(std::string(g_docked ? "Docked: " : "Handheld: ") + std::to_string(shaderFiles.size()) +
						(g_docked ? " shaders (including Docked ones)" : " shaders (Docked ones hidden)"));
				}
				else if (listChanged) {
					ui::toast("Shader list updated: " + std::to_string(shaderFiles.size()) + " shaders");
				}
			}
		}
		
		// Auto-change the visualisation every N seconds (overlay chip or library menu; 0 = stay on this shader)
		{
			static int lastAutoSecs = -1;
			const int autoSecs = ui::autoCycleSeconds();
			if (autoSecs != lastAutoSecs) { // setting changed: restart the countdown
				lastAutoSecs = autoSecs;
				lastShaderChange = SDL_GetTicks();
			}
			const bool previewing = ui::shaderPreviewActive(); // (the Shaders page is trying shaders)
			const bool autoOn = autoSecs > 0 && shaderFiles.size() > 1 && !previewing && !g_screenBlank; // (nothing changes while the screen is black)
			const Uint32 intervalMs = (Uint32)autoSecs * 1000u;
			const Uint32 elapsedMs = SDL_GetTicks() - lastShaderChange;
			// Smooth changes (Settings: "Smooth shader changes"): next / previous shader prepared early, automatic changes fade
			const bool smoothOn = !shaderFiles.empty() && !previewing && !g_screenBlank && player::configInt("shader_fade", 1) != 0 && ensureFadeResources();
			const bool smoothAuto = smoothOn && autoOn && intervalMs >= 10000u;
			if (!smoothOn) { prepFree(g_prepNext); prepFree(g_prepPrev); }
			if (!smoothAuto) fadeFinish(); // (a fade in progress is finished, not thrown away)
			static const Uint32 POST_FADE_QUIET_MS = 800;   // after visual fade ends
			if (smoothOn && g_fade.stage != Fade::FADING && elapsedMs > PREP_SETTLE_MS + POST_FADE_QUIET_MS) {
				prepUpdate(shaderFiles, currentShader, SDL_GetTicks(), (SDL_GetTicks() - startTicks) / 1000.0f, mouse, vbo, frameCount);
			}
			if (smoothAuto) {
				fadeAutoStep(shaderFiles, currentShader, shader, lastShaderChange, elapsedMs, intervalMs);
			}
			else if (autoOn && elapsedMs > intervalMs) {
				const int before = currentShader;
				currentShader = shaderpick::pickIndex(shaderFiles, currentShader, +1); // follows "Shader order" and "Shader list"
				if (shaderpick::consumeFallbackNotice()) ui::toast("No favourites for this mode yet - using all shaders");
				if (currentShader != before) {
					glDeleteProgram(shader.prog);
					shader = loadShaderFromFile(shaderFiles[currentShader]);
					announceShader(shaderFiles[currentShader]);
				}
				lastShaderChange = SDL_GetTicks(); // a manual L/R switch also restarts the countdown
			}
		}

		// A shader picked on the menu's Shaders page (X)
		{
			std::string requested;
			bool preview = false; // the Shaders page is only trying it: no toast and it is not remembered as your choice
			if (ui::takeShaderRequest(requested, preview)) {
				for (size_t i = 0; i < shaderFiles.size(); i++) {
					if (shaderFiles[i] != requested) continue;
					if ((int)i != currentShader) {
						if (!preview) shaderpick::noteJump(shaderFiles[currentShader]);
						currentShader = (int)i;
						fadeCancel();
						glDeleteProgram(shader.prog);
						shader = loadShaderFromFile(shaderFiles[currentShader]);
					}
					lastShaderChange = SDL_GetTicks();
					if (!preview) announceShader(shaderFiles[currentShader]);
					break;
				}
			}
		}

		// Switch shaders with shoulder buttons
		if (SDL_GetTicks() - lastShaderChange > 200) {
			bool changed = false;

			if (kDown & (HidNpadButton_L | HidNpadButton_R)) { // L = previous shader, R = next (following "Shader order" and "Shader list")
				if (!shaderFiles.empty()) {
					const int before = currentShader;
					currentShader = shaderpick::pickIndex(shaderFiles, currentShader, (kDown & HidNpadButton_L) ? -1 : +1);
					if (shaderpick::consumeFallbackNotice()) ui::toast("No favourites for this mode yet - using all shaders");
					changed = (currentShader != before);
					if (changed) printf("%s shader: %s\n", (kDown & HidNpadButton_L) ? "Previous" : "Next", shaderFiles[currentShader].c_str());
				}
			}

			if (changed) {
				if (kDown & (HidNpadButton_L | HidNpadButton_R)) {
					fadeCancel(); // L / R always switch instantly
					Prep& wanted = (kDown & HidNpadButton_L) ? g_prepPrev : g_prepNext;
					if (!prepAdopt(wanted, shaderFiles, currentShader, shader)) { // not prepared (yet): load it the slow way
						glDeleteProgram(shader.prog);
						shader = loadShaderFromFile(shaderFiles[currentShader]);
					}
					announceShader(shaderFiles[currentShader]);
				}
				lastShaderChange = SDL_GetTicks();
			}
		}

		float time = (SDL_GetTicks() - startTicks) / 1000.0f;

		// Process audio data
		computeFFT();
		if (!g_screenBlank) uploadAudioTextures();

		// Debug output every 5 seconds
		if (frameCount % 300 == 0) {
			printf("Frame: %d, Time: %.2f, Shader: %d/%zu, Track: %d/%d %s (%.1fs)\n",
				frameCount, time, currentShader + 1, shaderFiles.size(),
				player::queueIndex() + 1, player::queueSize(),
				player::isPlaying() ? "(Playing)" : "(Stopped)", player::position());
		}

		static float prevTime = 0.0f;
		const float frameDt = time - prevTime;
		prevTime = time;

		if (g_screenBlank) { // idle: black picture, nothing else is drawn
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
			glViewport(0, 0, g_screenW, g_screenH);
			glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		}
		else {
			if (g_fade.stage == Fade::FADING) { // cross-fading from the old shader to the new one
				const float p = (SDL_GetTicks() - g_fade.fadeStart) / (float)FADE_MS;
				if (p >= 0.5f && !g_fade.directivesApplied) fadeApplyDirectives(); // scroller / model / audio flags of the new shader
				if (p >= 1.0f) fadeFinish();
				else drawFadeFrame(p, shader, time, frameDt, frameCount, mouse, vbo);
			}
			if (g_fade.stage != Fade::FADING) {
				drawShaderTo(0, g_screenW, g_screenH, shader, g_img, time, frameDt, frameCount, mouse, vbo);
			}

			// 3D model layer (on top of the background shader, under the scroller)
			{
				float bass = 0.0f, mid = 0.0f, treble = 0.0f;
				const int half = FFT_SIZE / 2;
				for (int b = 1; b <= 6 && b < half; b++) bass += audioSpectrum[b];
				bass = fminf(1.0f, bass / 3.0f);
				for (int b = 8; b <= 24 && b < half; b++) mid += audioSpectrum[b];
				mid = fminf(1.0f, mid / 8.0f);
				for (int b = 28; b <= 48 && b < half; b++) treble += audioSpectrum[b];
				treble = fminf(1.0f, treble / 10.0f);
				model3d::draw(time, bass, mid, treble);
			}

			// Sinus scroller overlay
			if (g_scrollerEnabled && scroller_ready()) {
				static Uint32 lastScrollTicks = SDL_GetTicks();
				const Uint32 nowTicks = SDL_GetTicks();
				const float sdt = (nowTicks - lastScrollTicks) / 1000.0f;
				lastScrollTicks = nowTicks;
				float bass = 0.0f; // low spectrum bins -> 0..1
				for (int b = 1; b <= 4; b++) bass += audioSpectrum[b];
				bass = fminf(1.0f, bass); // (sum of 4 bins == average * 4)
				scroller_update(sdt, wasTouching, mouse[0], 720.0f - mouse[1], bass);
				scroller_draw();
			}

			// Music player overlay (drawn last, on top of the shader and the scroller)
			ui::draw();

		}

		GLenum error = glGetError();
		if (error != GL_NO_ERROR) {
			printf("OpenGL error: %d\n", error);
		}
		
		processPendingDeletes();

		SDL_GL_SwapWindow(window);

		// Small delay to prevent excessive CPU usage
		SDL_Delay(g_screenBlank ? 100 : 16); // (a black screen does not need 60 frames a second)
	}

	// Cleanup
	updatecheck::exitNote("main loop ended");
	if (g_led_state) {
		turn_led_off();
	}
	// Reset when done
	if (g_backlightOff) setBacklight(true); // never leave the screen dark
	if (g_lblReady) lblExit();
	appletSetMediaPlaybackState(false); //allow switch to go back to sleep
	saveVisualState(shaderFiles, currentShader);
	updatecheck::exitNote("ui::shutdown");
	ui::shutdown();
	if (plReady) plExit();
	updatecheck::exitNote("library::shutdown");
	library::shutdown();
	smbnet::trace("exit: stopping the music");
	smbnet::abortStreams(); // never wait for network data while the music is being closed
	updatecheck::exitNote("player::shutdown");
	player::shutdown();    // also saves the last track, position and queue
	smbnet::trace("exit: stopping the network");
	usbscan::shutdown();   // (before the drives are unmounted and the database is closed)
	smbprobe::shutdown();
	scrobble::shutdown();
	lastfm::shutdown();
	remote::shutdown();
	smbscan::cancel();
	updatecheck::exitNote("smbnet::shutdown");
	smbnet::shutdown();    // stop SMB worker first (it may still be using sockets)
	updatecheck::exitNote("db::shutdown");
	db::shutdown();        // (after the network thread has stopped, which may still hand over rows)
	lrclib::shutdown();    // same for the online lyrics lookup
	radio::shutdown();     // internet radio: the station stops, and its thread is waited for a moment (before the network goes)
	updatecheck::exitNote("updatecheck::shutdown");
	shaderupdate::shutdown();
	updatecheck::shutdown(); // ... and the update check
	updatecheck::exitNote("usbdrive::stop");
	usbdrive::stop();      // unmounts the drives
	if (g_nifmReady) nifmExit();
	ftp_cleanup(&pad);     // stops server + frees FTP tracking arrays (does NOT call socketExit)
	smbnet::trace("exit: FTP cleaned up");
	if (exitguard::count() > 0) {
		// A worker thread is stuck in a network call and could not be stopped. This should be rare: the SMB worker first checks that the
		// share answers (tcpprobe.h) so it can always be stopped quickly; what is left is a network that drops in the middle of a
		// transfer. Closing SDL and the socket service under it, or returning from main() with it still running, crashes
		// the app. Everything that matters is saved and closed by now (settings, queue, library, database, drives, FTP), so the process
		// is simply ended here. (A downloaded update that was not installed yet is installed at the next start.)
		smbnet::trace("exit: %d thread(s) could not be stopped: the process is ended here", exitguard::count());
		exitLogLine("exit: a thread could not be stopped: the process is ended");
		svcExitProcess();
	}
	updatecheck::exitNote("cleanupAudio");
	cleanupAudio();
	fadeCancel();
	prepFree(g_prepNext);
	prepFree(g_prepPrev);
	glDeleteTextures(1, &audioTexWaveform);
	glDeleteTextures(1, &audioTexSpectrum);
	updatecheck::exitNote("scroller_shutdown");
	scroller_shutdown();
	model3d::shutdown();
	cleanupImageTextures();
	updatecheck::exitNote("TTF_Quit");
	TTF_Quit();
	IMG_Quit();
	updatecheck::exitNote("graphics cleanup");
	glDeleteProgram(shader.prog);
	glDeleteBuffers(1, &vbo);
	SDL_GL_DeleteContext(glContext);
	SDL_DestroyWindow(window);
	updatecheck::exitNote("SDL_Quit");
	SDL_Quit();
	// Cleanup ROMFS
	updatecheck::exitNote("romfsExit");
	romfsExit();
	updatecheck::exitNote("socketExit");
	socketExit();
	updatecheck::exitNote("installing");
	// A downloaded update is installed last: SDL, the audio and romfs are closed, so the .nro can be replaced (see updatecheck.h).
	// On success hbmenu is asked to start the new version when this app ends.
	if (updatecheck::installReady()) updatecheck::applyStaged(argc > 0 ? argv[0] : nullptr);
	exitLogLine("exit: leaving main");
	return 0;
}