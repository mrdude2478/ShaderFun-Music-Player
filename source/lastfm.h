#pragma once
// Scrobbling to Last.fm (last.fm): every play the history logs (see history.h: half of the song, or 4 minutes) is sent as a
// scrobble, in the background. It works next to ListenBrainz (scrobble.h): each service keeps its own "sent" mark per play.
//
// Every user brings their own Last.fm API account (free: last.fm/api/account/create, it gives an API key and a shared secret):
// both are typed in Settings with the on-screen keyboard, and so are the user name and password to sign in. The password is
// only used once, for the sign-in request, and is never stored: Last.fm answers with a session key, and only that is kept.
//
//  - Plays made while there is no Wi-Fi (or Last.fm is not reachable) wait in history.db and are sent later.
//  - Only plays made while Last.fm scrobbling is switched on (and signed in) are sent. Last.fm refuses plays older than
//    two weeks, so there is no "send the earlier plays" for Last.fm.
//  - Everything is sent over a connection whose certificate is checked (cacert.pem, see the README).
//
// Settings (config.ini): lfm_enabled (0 / 1), lfm_key, lfm_secret, lfm_session, lfm_user, lfm_now (1 = also tell what is playing now).

#include <stdint.h>
#include <string>

namespace lastfm {

void init();
void poll();                 // main thread, once per frame (it only acts about once a second)
void shutdown();

bool serviceOn();            // Settings: Last.fm scrobbling switched on
std::string apiKey();        // trimmed ("" = none)
std::string apiSecret();
void setApiKey(const std::string& k);
void setApiSecret(const std::string& s);
std::string userName();      // the account that is signed in ("" = nobody)
bool signedIn();
bool signingIn();            // a sign-in request is on its way
// Asks Last.fm for a session. The result comes later (see takeMessage()). false = not started (no key / secret, no Wi-Fi, busy).
bool signIn(const std::string& user, const std::string& password);
void signOut();              // forgets the session (the key and secret stay)
bool readyForNewPlays();     // on, signed in, key and secret known: a play that is logged now is to be sent
std::string status();        // one line for Settings: what it is doing, or what is wrong
int waiting();               // plays that still have to be sent
void kick();                 // a play was logged: look for it soon
void nowPlaying(const std::string& artist, const std::string& title, const std::string& album, int durationSeconds);

// Loves a song on Last.fm (the heart). Sent in the background: the outcome arrives as a message (takeMessage(), loveMessage()).
// false = not started (not signed in, no artist / title, no Wi-Fi).
bool love(const std::string& artist, const std::string& title);
uint32_t loveCount();        // increases each time the outcome of a love is known
std::string loveMessage();   // that outcome, for the web remote (it stays until the next one)

uint32_t changes();          // increases when the state shown in Settings changed (a sign-in finished, a problem appeared...)
std::string takeMessage();   // a message for a toast (the outcome of a sign-in), once; "" = none

} // namespace lastfm
