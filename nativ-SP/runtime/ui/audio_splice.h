/* Senran v101: soften silence-pad splices (mode Normal+audio stabil only).
 * A pad used to be pure silence spliced between two real buffers: both edges
 * click. Instead the pad replays the previous buffer's tail with a decaying
 * gain that reaches zero at the pad end, and the next real buffer fades in.
 * Pure s16 helpers so the shape is unit-testable without SDL. */
#ifndef AUDIO_SPLICE_H
#define AUDIO_SPLICE_H
#include <stdint.h>
#include <string.h>

#define AUDIO_SPLICE_TAIL_FRAMES 256
#define AUDIO_SPLICE_FADE_FRAMES 96

/* Fill `frames` interleaved s16 frames by looping the tail (tail_frames long)
 * with gain decaying linearly to 0 across the pad. No tail -> silence. */
static inline void audio_splice_pad(int16_t *out, int frames, int channels,
                                    const int16_t *tail, int tail_frames) {
	if (frames <= 0 || channels <= 0) return;
	if (!tail || tail_frames <= 0) { memset(out, 0, (size_t)frames * channels * sizeof(int16_t)); return; }
	for (int f = 0; f < frames; f++) {
		/* gain 1 -> 0 across the pad; squared for a gentler tail */
		float g = 1.0f - (float)(f + 1) / (float)(frames + 1);
		g *= g;
		const int16_t *src = tail + (size_t)(f % tail_frames) * channels;
		for (int c = 0; c < channels; c++)
			out[(size_t)f * channels + c] = (int16_t)(src[c] * g);
	}
}

/* Fade the first AUDIO_SPLICE_FADE_FRAMES frames of a copy of `in` in from 0.
 * Returns frames faded. Caller passes a scratch copy, never the guest buffer. */
static inline int audio_splice_fade_in(int16_t *buf, int frames, int channels) {
	int n = frames < AUDIO_SPLICE_FADE_FRAMES ? frames : AUDIO_SPLICE_FADE_FRAMES;
	if (n <= 0 || channels <= 0) return 0;
	for (int f = 0; f < n; f++) {
		float g = (float)(f + 1) / (float)(n + 1);
		for (int c = 0; c < channels; c++)
			buf[(size_t)f * channels + c] = (int16_t)(buf[(size_t)f * channels + c] * g);
	}
	return n;
}
#endif
