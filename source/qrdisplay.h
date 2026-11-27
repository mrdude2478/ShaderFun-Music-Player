#pragma once
// A QR code for a short text (the address of the web remote), ready to be drawn: the dark squares as horizontal runs.
// Made with Nayuki's QR Code generator (qrcodegen.c / qrcodegen.h, MIT licence: the notice at the top of those files stays).

#include <string>
#include <vector>

namespace qrdisplay {

struct Run {
	int x, y; // position in modules (0,0 = top left of the code itself, without the white border)
	int w;    // a run of w dark modules, one module high
};

struct Code {
	int size = 0;          // the code is size x size modules
	std::vector<Run> runs; // all the dark modules
};

// false when the text is too long for a code of a size that can be drawn legibly (or the text is empty)
bool encode(const std::string& text, Code& out);

} // namespace qrdisplay
