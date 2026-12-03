#pragma once
// Turns the decoded stream (any sample rate: 22050, 32000, 44100, 48000...) into the rate the audio device runs at, in S16 stereo.
// Linear interpolation: plenty for radio, cheap, and it keeps its place between calls, so the stream can be fed in pieces of any size.

#include <stdint.h>

#include <vector>

namespace pcm {

class Resampler {
public:
	void configure(int inRate, int outRate) {
		inRate_ = inRate > 0 ? inRate : outRate;
		outRate_ = outRate > 0 ? outRate : inRate_;
		step_ = (double)inRate_ / (double)outRate_;
		t_ = 0.0;
		prev_[0] = prev_[1] = 0;
	}

	bool passThrough() const { return inRate_ == outRate_; }

	// 'frames' frames of interleaved S16 stereo at the input rate; the converted frames are appended to 'out'
	void process(const int16_t* in, size_t frames, std::vector<int16_t>& out) {
		if (frames == 0) return;
		if (passThrough()) { out.insert(out.end(), in, in + frames * 2); return; }
		// t_ is the position of the next output sample in this piece's own numbering: 0 = its first frame, -1 = the last frame of
		// the piece before (kept in prev_)
		const double limit = (double)frames - 1.0;
		while (t_ < limit) {
			const long i = t_ < 0.0 ? -1 : (long)t_;
			const double frac = t_ - (double)i;
			for (int ch = 0; ch < 2; ch++) {
				const double a = i < 0 ? (double)prev_[ch] : (double)in[(size_t)i * 2 + (size_t)ch];
				const double b = (double)in[(size_t)(i + 1) * 2 + (size_t)ch];
				double v = a + (b - a) * frac;
				v += v >= 0.0 ? 0.5 : -0.5;
				if (v > 32767.0) v = 32767.0;
				if (v < -32768.0) v = -32768.0;
				out.push_back((int16_t)v);
			}
			t_ += step_;
		}
		t_ -= (double)frames;
		prev_[0] = in[(frames - 1) * 2];
		prev_[1] = in[(frames - 1) * 2 + 1];
	}

private:
	int inRate_ = 44100, outRate_ = 44100;
	double step_ = 1.0, t_ = 0.0;
	int16_t prev_[2] = { 0, 0 };
};

} // namespace pcm
