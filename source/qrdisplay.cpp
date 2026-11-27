#include "qrdisplay.h"

#include "qrcodegen.h"

#include <stdint.h>

namespace qrdisplay {

bool encode(const std::string& text, Code& out) {
	out.size = 0;
	out.runs.clear();
	if (text.empty()) return false;
	// Version 1..10 at most (57x57 modules): an address like http://192.168.100.123:65535 needs version 3 (29x29), and a larger code
	// would be too small to scan from the screen anyway. Medium error correction: it survives a bit of glare or a dirty screen.
	const int MAX_VERSION = 10;
	std::vector<uint8_t> qr(qrcodegen_BUFFER_LEN_FOR_VERSION(MAX_VERSION)), temp(qrcodegen_BUFFER_LEN_FOR_VERSION(MAX_VERSION));
	if (!qrcodegen_encodeText(text.c_str(), temp.data(), qr.data(), qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN, MAX_VERSION, qrcodegen_Mask_AUTO, true)) return false;
	const int n = qrcodegen_getSize(qr.data());
	for (int y = 0; y < n; y++) {
		int x = 0;
		while (x < n) {
			if (!qrcodegen_getModule(qr.data(), x, y)) { x++; continue; }
			int e = x;
			while (e < n && qrcodegen_getModule(qr.data(), e, y)) e++;
			out.runs.push_back({ x, y, e - x });
			x = e;
		}
	}
	out.size = n;
	return true;
}

} // namespace qrdisplay
