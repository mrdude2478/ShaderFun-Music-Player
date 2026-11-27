#pragma once
// Web remote: a small web server on the Switch. Open http://<the Switch's address>:<port> in the browser of a phone or laptop
// on the same network to see what is playing, control the player, search the library, browse albums / artists / genres /
// playlists / recently added / history and manage the queue.
//
// There is no password: it is meant for a home network (the connection is plain HTTP). It is off until switched on in Settings.
// The page itself is in remote_page.h. Requests are answered by a background thread; everything that touches the player is
// handed to the main thread (poll()), so the player is only ever used from one thread.
//
// Settings (config.ini): remote_on (0 / 1), remote_port (default 8080).

#include <stdint.h>
#include <string>

namespace remote {

void init();       // starts the server when it is switched on
void poll();       // main thread, once per frame: runs the commands that came in and publishes what is playing
void shutdown();

bool enabled();
void setEnabled(bool on);      // saved; starts or stops the server
int port();
bool setPort(int port);        // 1..65535, saved; the server is restarted
std::string address();         // "http://192.168.1.50:8080" once the server is listening, otherwise ""
std::string status();          // one line for Settings
uint32_t playlistChanges();    // increases when the web page saved a playlist (the Switch then updates its playlist count and page)
uint32_t queueChanges();       // increases when a command from the web page changed the queue (the Switch's queue page then rebuilds itself)

} // namespace remote
