/*
Nintendo Switch FTP Plugin
Created By MrDude
(Updated: safe start/stop that does not tear down the process-wide socket service)
*/

#ifndef FTP_H
#define FTP_H

#include <switch.h>

#ifdef __cplusplus
extern "C" {
#endif

// FTP server control functions
// ftp_init() only loads config + allocates client tracking arrays.
// It does NOT call socketInitializeDefault() — the main program owns the socket service.
bool ftp_init(void);

// Start / stop the listening server. These may be called multiple times.
// The PadState* argument is kept for API compatibility; it is currently unused.
void ftp_start(PadState* pad);
void ftp_stop(PadState* pad);

// Call once on application exit. Frees internal arrays. Does not call socketExit().
void ftp_cleanup(PadState* pad);

bool ftp_is_running(void);
void ftp_update(void);
bool user_connected(void);

// FTP settings (stored in sdmc:/switch/shaderfun/ftp_config.txt)
int ftp_get_port(void);
const char* ftp_get_username(void);
const char* ftp_get_password(void);
// Each setter validates, applies and saves straight away. Returns false when the value is not acceptable.
// Username/password apply to the next login; a new port applies the next time the server is started.
bool ftp_set_port(int port);
bool ftp_set_username(const char* name);
bool ftp_set_password(const char* pass);

#ifdef __cplusplus
}
#endif

#endif // FTP_H
