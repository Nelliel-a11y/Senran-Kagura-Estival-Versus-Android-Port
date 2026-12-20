/* Senran v103: Cubeb latency profiles + shortfall fades (pure, host-tested).
 * v102 T612 evidence: 20 ms stream latency + 60 ms ring bank still gave
 * 225 short callbacks in crowded combat (crackle, though less severe).
 * Profiles are bounded: Rendah is the exact v102 shape, Seimbang is the
 * default, Stabil (written by Reset ke Lowest) trades a little more delay
 * for a deeper bank on weak devices. No silence is ever invented beyond
 * the callback's own shortfall fill; fades only shape real samples. */
#pragma once
#include <stdint.h>

typedef struct { int stream_ms, bank_ms; } AudioLatencyProfile;

static inline AudioLatencyProfile audio_latency_profile(int mode) {
	if (mode <= 0) return (AudioLatencyProfile){ 20, 60 };   /* Rendah = v102 */
	if (mode == 1) return (AudioLatencyProfile){ 40, 90 };   /* Seimbang (default) */
	return (AudioLatencyProfile){ 40, 120 };                 /* Stabil (Lowest) */
}

/* Requested Cubeb stream latency in frames: the profile's, never below the
 * device minimum, never above 80 ms. */
static inline uint32_t audio_latency_frames(uint32_t freq, int mode, uint32_t min_frames) {
	AudioLatencyProfile p = audio_latency_profile(mode);
	uint32_t want = freq * (uint32_t)p.stream_ms / 1000;
	uint32_t cap = freq * 80 / 1000;
	if (want < min_frames) want = min_frames;
	if (cap && want > cap && min_frames <= cap) want = cap;
	return want;
}

/* Fade the last `fade` frames of s16 interleaved audio toward zero
 * (callback shortfall: the real samples end, silence follows). */
static inline void audio_fade_out_tail(int16_t *sm, uint32_t frames, uint32_t channels, uint32_t fade) {
	if (!sm || !frames || !channels) return;
	if (fade > frames) fade = frames;
	uint32_t start = frames - fade;
	for (uint32_t i = 0; i < fade; i++) {
		/* gain (fade-1-i)/fade: last frame ~0, no step into silence */
		int32_t num = (int32_t)(fade - 1 - i);
		for (uint32_t c = 0; c < channels; c++) {
			int32_t v = sm[(start + i) * channels + c];
			sm[(start + i) * channels + c] = (int16_t)(v * num / (int32_t)fade);
		}
	}
}

/* Fade the first `fade` frames in from zero (resume after a shortfall).
 * Returns frames still to fade in a following buffer (0 when done). */
static inline uint32_t audio_fade_in_head(int16_t *sm, uint32_t frames, uint32_t channels, uint32_t fade) {
	if (!sm || !frames || !channels || !fade) return fade;
	uint32_t n = fade < frames ? fade : frames;
	for (uint32_t i = 0; i < n; i++) {
		int32_t num = (int32_t)(i + 1);
		for (uint32_t c = 0; c < channels; c++) {
			int32_t v = sm[i * channels + c];
			sm[i * channels + c] = (int16_t)(v * num / (int32_t)fade);
		}
	}
	return fade - n;
}
