#pragma once
// Moving one song to another place in the queue (the web remote's up / down buttons), kept apart from the player so it can be tested.
// In order modes the play order IS the queue, so the queue itself changes (and the "chosen" flags move with their songs). In shuffle
// the play order is its own list: only it changes. In both cases the song that is playing stays the current one.

#include <algorithm>
#include <string>
#include <vector>

namespace queuemove {

// the element at 'from' is taken out and put in so that it ends up at 'to'
template <class T>
inline void moveElement(std::vector<T>& v, int from, int to) {
	if (from < to) std::rotate(v.begin() + from, v.begin() + from + 1, v.begin() + to + 1);
	else std::rotate(v.begin() + to, v.begin() + from, v.begin() + from + 1);
}

// from / to = positions in play order. 'pos' = the position of the song that is playing (in play order); it is kept pointing at it.
inline bool apply(std::vector<std::string>& queue, std::vector<char>& chosen, std::vector<int>& order, int& pos, bool shuffle, int from, int to) {
	const int n = (int)order.size();
	if (from < 0 || from >= n || to < 0 || to >= n || from == to) return false;
	if (shuffle) {
		moveElement(order, from, to);
	}
	else {
		if ((int)queue.size() != n) return false; // (cannot happen: in order modes the play order is the queue)
		moveElement(queue, from, to);
		if ((int)chosen.size() == n) moveElement(chosen, from, to);
	}
	if (pos == from) pos = to;
	else if (from < pos && to >= pos) pos--;
	else if (from > pos && to <= pos) pos++;
	return true;
}

} // namespace queuemove
