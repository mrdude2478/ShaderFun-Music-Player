#pragma once
// "Shader updates": the same idea as updatecheck, but for the content (shaders / images / models) instead of the program.
// It asks GitHub once per session (background thread) for the latest release of the shader repository (SHADER_REPO in
// shaderupdate.cpp: mrdude2478/shaderfun-shaders). When its tag differs from the one installed (sdmc:/switch/shaderfun/shaders_version.txt)
// the Settings page offers "Download and install shaders <tag>".
//
// The release's .zip may contain these folders (optionally inside switch/shaderfun/):  shaders/  images/  models/
// Everything else in the zip is ignored, and nothing can land outside those three folders of sdmc:/switch/shaderfun/.
// Files with the same name are replaced; nothing is ever deleted. The program itself is not touched, so there is no restart:
// the shader and model lists pick the new files up straight away.
//
// Switched on / off in Settings ("shader_update_check" in config.ini, on by default). Downloading needs cacert.pem (as for program updates).

#include <string>

namespace shaderupdate {

const char* releasesUrl();          // https://github.com/mrdude2478/shaderfun-shaders/releases
bool enabled();
void setEnabled(bool on);           // saved at once; switching it on again looks again
std::string installedVersion();     // the tag of the pack that was installed last ("" when none was installed through this feature)

// Call about every second or two from the main loop. Starts the check when enabled, Wi-Fi is up and the app has run a few seconds.
void maintain(bool online);

bool available();                   // a different (newer) pack was found this session
std::string latestVersion();
std::string status();               // for the Settings row

bool installVisible();              // show the "Download and install" row
bool installBusy();
std::string installStatus();        // "", "downloading 40%", "unpacking 70%", "installed v1.2 (35 files)", "failed: ..."
bool startInstall(std::string& error);

// main.cpp: true once after an install finished; 'message' is a line for a toast. The shader / model lists should be refreshed then.
bool takeInstalled(std::string& message);

void shutdown();                    // never waits long, even when the request is stuck on the network

} // namespace shaderupdate
