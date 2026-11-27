#pragma once
// Does something answer on host:port? A plain non-blocking TCP connect that is looked at every 100 ms, so it can be given up at once
// (when the app closes) - unlike smb2_connect_share(), which blocks for about 15 seconds when the server cannot be reached and
// cannot be interrupted. A thread stuck there when the app closes crashes the app, so the network thread asks this first.
//
// The probe only says "down" when it is sure. Anything it cannot judge (a name instead of an address, an unexpected error from the
// socket layer) is PROBE_SKIP: the caller then simply makes the real connection, as it always did.

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <string>

namespace tcpprobe {

enum Result {
	UP,    // something answered
	DOWN,  // nothing answered (refused, unreachable or no reply within the time)
	SKIP,  // could not be judged: make the real connection
	QUIT   // 'quit' became true: stop
};

// Only a numeric IPv4 address is probed: resolving a name cannot be interrupted either.
inline Result check(const std::string& host, int port, int timeoutMs, const volatile bool& quit) {
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons((unsigned short)port);
	if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) return SKIP;

	const int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) return SKIP;
	const int flags = fcntl(fd, F_GETFL, 0);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) { close(fd); return SKIP; }

	Result res = SKIP;
	if (connect(fd, (struct sockaddr*)&addr, sizeof(addr)) == 0) {
		res = UP;
	}
	else {
		const int e = errno;
		if (e == ENETUNREACH || e == EHOSTUNREACH || e == ECONNREFUSED || e == ETIMEDOUT || e == ENETDOWN || e == EHOSTDOWN) {
			res = DOWN; // a clear, immediate "no"
		}
		else if (e == EINPROGRESS || e == EWOULDBLOCK || e == EAGAIN || e == EALREADY) {
			res = DOWN; // unless it answers in time (below)
			for (int waited = 0; waited < timeoutMs; waited += 100) {
				if (quit) { res = QUIT; break; }
				struct pollfd pfd;
				pfd.fd = fd;
				pfd.events = POLLOUT;
				pfd.revents = 0;
				const int pr = poll(&pfd, 1, 100);
				if (pr < 0) {
					if (errno == EINTR) continue;
					res = SKIP; // the socket layer does something unexpected: do not guess
					break;
				}
				if (pr == 0) continue; // nothing yet
				if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) { res = DOWN; break; }
				int soErr = 0;
				socklen_t len = sizeof(soErr);
				if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len) == 0) res = soErr == 0 ? UP : DOWN;
				else res = SKIP;
				break;
			}
		}
		// any other error: SKIP
	}
	close(fd);
	return res;
}

} // namespace tcpprobe
