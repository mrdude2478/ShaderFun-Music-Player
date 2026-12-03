#pragma once
// Internet radio. A station is a "radio://" path (radio://http://host:8000/live), so it travels through the queue like a song.
// The engine opens the stream with curl, takes the song titles out of it, decodes the MP3 with libmpg123 (in its "feed" mode, made for
// network streams) and hands the sound to SDL_mixer through Mix_HookMusic: the equalizer, the visualizer and the shaders work on it
// like on any song. One thread per station; stopping never waits for the network, and a stopped station cannot touch the next one.
//
// Not supported: AAC and Ogg streams (the station says so; many have an MP3 address as well) and HLS.

#include <stdint.h>

#include <string>

namespace radio {

// ---- the radio:// path of a station
const char* const PATH_PREFIX = "radio://";
bool isRadioPath(const std::string& path);
std::string pathFor(const std::string& url);   // "http://h/s" -> "radio://http://h/s"
std::string urlOf(const std::string& path);    // and back ("" when it is not a radio path)

// ---- what is going on
enum State {
	IDLE,          // nothing
	CONNECTING,    // looking for the station
	BUFFERING,     // connected, filling the buffer (also after the network was too slow)
	PLAYING,
	RECONNECTING,  // the stream broke off: trying again
	FAILED         // given up: see error()
};

// Starts a station (what was playing stops). false, with error() set, when it cannot even be tried (audio device in an odd format).
bool start(const std::string& url);
void stop();                    // silence at once; does not wait for the network
void poll();                    // once per frame: tidies up threads that have finished

bool active();                  // a station is selected and has not failed
State state();
std::string stationName();      // the name the station gives itself ("" until known)
std::string title();            // the song title from the stream ("" when there is none)
uint32_t titleCounter();        // goes up whenever title() changes
std::string error();            // why it failed (FAILED), or the last trouble (RECONNECTING)
double elapsed();               // seconds of sound played since it started
int bitrateKbps();              // 0 until known
std::string formatText();       // "MP3 128 kbps 44.1 kHz" ("" until known)

void shutdown();                // at exit: stops, waits a moment for the threads, never longer

// ---- for the tests (and nothing else): shorter waits
struct Tuning {
	int prebufferMs = 1500;     // sound collected before it starts
	int resumeMs = 1000;        // ... and after the network ran dry
	int connectTimeoutS = 10;
	int stallSeconds = 20;      // no data for this long: the connection is dropped and tried again
	int retryBaseMs = 1000;     // waits 1, 2, 4, 8 x this between attempts (15 s at most)
	int giveUpNeverConnected = 3;   // attempts before it gives up on a station that never worked
	int giveUpWasWorking = 12;      // ... and on one that played and then broke off
};
Tuning& tuning();
void setLogger(void (*fn)(const char* line));

} // namespace radio
