#include <stdio.h>
#include <string.h>
#include "../ui/audio_latency.h"
static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
int main(void) {
	/* profiles: Rendah = v102 shape, Seimbang default, Stabil for Lowest */
	CHECK(audio_latency_profile(0).stream_ms == 20 && audio_latency_profile(0).bank_ms == 60);
	CHECK(audio_latency_profile(1).stream_ms == 40 && audio_latency_profile(1).bank_ms == 90);
	CHECK(audio_latency_profile(2).stream_ms == 40 && audio_latency_profile(2).bank_ms == 120);
	CHECK(audio_latency_profile(-5).bank_ms == 60 && audio_latency_profile(99).bank_ms == 120);
	/* frames: profile wins over a smaller device minimum, minimum wins
	 * over a smaller profile, 80 ms cap holds */
	CHECK(audio_latency_frames(48000, 1, 960) == 1920);
	CHECK(audio_latency_frames(48000, 0, 960) == 960);
	CHECK(audio_latency_frames(48000, 0, 2400) == 2400);
	CHECK(audio_latency_frames(48000, 2, 960) == 1920);
	/* fade-out tail: last frame ~0, earlier frames untouched, monotone */
	int16_t sm[8] = { 1000, -1000, 1000, -1000, 1000, -1000, 1000, -1000 };
	audio_fade_out_tail(sm, 4, 2, 2);
	CHECK(sm[0] == 1000 && sm[2] == 1000);
	CHECK(sm[4] == 500 && sm[5] == -500);
	CHECK(sm[6] == 0 && sm[7] == 0);
	/* fade longer than buffer clamps */
	int16_t sm2[2] = { 800, 800 };
	audio_fade_out_tail(sm2, 1, 2, 240);
	CHECK(sm2[0] == 0 && sm2[1] == 0);
	/* fade-in head: first frame small, full gain at fade end, remainder */
	int16_t sm3[8] = { 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000 };
	CHECK(audio_fade_in_head(sm3, 4, 2, 4) == 0);
	CHECK(sm3[0] == 250 && sm3[2] == 500 && sm3[4] == 750 && sm3[6] == 1000);
	int16_t sm4[4] = { 1000, 1000, 1000, 1000 };
	CHECK(audio_fade_in_head(sm4, 2, 2, 4) == 2);
	CHECK(sm4[0] == 250 && sm4[2] == 500);
	CHECK(audio_fade_in_head(sm4, 2, 2, 0) == 0);
	printf("audio_latency: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
