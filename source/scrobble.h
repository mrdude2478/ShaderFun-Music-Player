#pragma once
// Scrobbling to ListenBrainz (listenbrainz.org, or a compatible server): every play the history logs (see history.h: half of the
// song, or 4 minutes) is sent as a "listen", in the background, with your personal token from listenbrainz.org/settings.
//
//  - Plays made while there is no Wi-Fi (or the server is not reachable) wait in history.db and are sent later.
//  - Only plays made while scrobbling is switched on are sent. The plays that were in the history before can be sent once on
//    request ("Send the plays already in the history" in Settings).
//  - The token is only ever sent over a connection whose certificate is checked (cacert.pem, see the README).
//
// Settings (config.ini): lb_enabled (0 / 1), lb_token, lb_now (1 = also tell what is playing right now), lb_url (default
// https://api.listenbrainz.org, only for another ListenBrainz-compatible server).

#include <string>

namespace scrobble {

void init();
void poll();                 // main thread, once per frame (it only acts about once a second)
void shutdown();

bool serviceOn();            // Settings: scrobbling switched on
std::string token();         // the token, trimmed ("" = none)
void setToken(const std::string& t);
bool readyForNewPlays();     // on, and there is a token: a play that is logged now is to be sent
std::string status();        // one line for Settings: what it is doing, or what is wrong
int waiting();               // plays that still have to be sent
int earlierPlays();          // plays from before scrobbling was on that could still be sent
void kick();                 // a play was logged: look for it soon
void nowPlaying(const std::string& artist, const std::string& title, const std::string& album, int durationSeconds);
void sendEarlier();          // marks the earlier plays to be sent

} // namespace scrobble
