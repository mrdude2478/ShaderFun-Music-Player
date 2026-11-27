#pragma once
// A worker thread that is stuck in a network call (for example a connection to a share that cannot be reached) cannot be stopped.
// The modules that wait for their thread when the app closes record here when they had to give up and leave one behind
// (leftBehind()). main() then does not return into hbloader / close SDL and the socket service under a running thread (that
// crashes the app): once everything important is saved it ends the process instead (see the end of main).

namespace exitguard {

inline volatile int& counter() {
	static volatile int n = 0;
	return n;
}

inline void leftBehind() { counter() = counter() + 1; }
inline int count() { return counter(); }

} // namespace exitguard
