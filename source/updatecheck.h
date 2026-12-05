#pragma once
// "Check for updates": asks GitHub once per session (on a background thread) whether a newer ShaderFun release exists.
// Only one small request is made (the latest release of mrdude2478/ShaderFun); nothing about the user is sent.
// Switched on / off in Settings ("update_check" in config.ini, on by default). When a newer release is found, main.cpp
// shows a message in the scroller and a toast. The app is never updated by itself: the message points to the Releases page.

#include <string>

namespace updatecheck {

const char* currentVersion();   // the version this app was built as (APP_VERSION in the Makefile)
const char* releasesUrl();      // https://github.com/mrdude2478/ShaderFun-Music-Player/releases

bool enabled();                 // the Settings switch
bool relaunchEnabled();         // after an install, ask hbmenu to start the new version (on by default; config.ini update_relaunch=0 turns it off)
void setEnabled(bool on);       // saved at once; switching it on again looks again

// Call about every second or two from the main loop. Starts the check when it is switched on, Wi-Fi is up and the app has been
// running a few seconds (and retries every few minutes after a failed attempt). Cheap when there is nothing to do.
void maintain(bool online);

bool available();               // a newer release was found this session (even if the switch was turned off since)
std::string latestVersion();    // its tag, e.g. "v1.2.0" ("" until one is found)
std::string message();          // the text for the scroller
std::string status();           // for the Settings row: "off", "on - up to date (1.0.0)", "on - v1.2.0 is available", ...

// ---- Download and install (Settings row "Download and install ..."; only offered when the release has a .zip file)
// 1. (background) the zip is downloaded and unpacked into sdmc:/switch/shaderfun/update/stage/ - nothing live is touched, so a failure
//    at any point leaves the installed app exactly as it was.  2. main.cpp sees installReady() and leaves its loop.
// 3. applyStaged(), called after everything has been shut down (the .nro is no longer in use), moves the staged files into place and
//    asks hbmenu to start the new .nro. Needs cacert.pem (romfs or sdmc:/switch/shaderfun/) so the download is certificate-checked.
bool installVisible();          // show the Settings row (an update with a zip is available, or an install is running / failed)
bool installBusy();             // downloading or unpacking
bool installReady();            // everything is staged: the app should close now (and call applyStaged)
std::string installStatus();    // "", "downloading 40%", "unpacking 70%", "ready - restarting", "failed: ..."
bool startInstall(std::string& error);   // false (with a message) when it cannot start
bool applyStaged(const char* argv0);     // call once at the very end of main(), after romfsExit(). Returns true when files were installed.
// If the app could not finish the install on its way out (it closed abnormally), the staged update waits on the SD card.
// Call this FIRST in main(), before romfsInit(): it installs such an update. When it returns true the new version has been started
// (hbmenu launches it when this process ends), so main() should return at once.
// It returns true when the program file was replaced: main() must return at once (the code running is the old version). The new
// version is started by hbmenu when relaunchEnabled(), otherwise by the user.
bool applyPendingAtStartup(const char* argv0);
void exitNote(const char* text);         // a line in update.log, only while an update is being installed (to see how far shutdown got)

void shutdown();                // never waits long, even when the request is stuck on the network

} // namespace updatecheck
