#include <stdio.h>
#include <string.h>
#include "../ui/audio_ring.h"
static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
int main(void) {
	uint8_t buf[16]; AudioRing r; audio_ring_init(&r, buf, sizeof buf);
	uint8_t out[16];
	CHECK(audio_ring_write(&r, "abcdefghij", 10) == 10);
	CHECK(audio_ring_read(&r, out, 6) == 6 && !memcmp(out, "abcdef", 6));
	CHECK(audio_ring_write(&r, "klmnopqrst", 10) == 10); /* wraps */
	CHECK(r.len == 14);
	CHECK(audio_ring_read(&r, out, 14) == 14 && !memcmp(out, "ghijklmnopqrst", 14));
	CHECK(audio_ring_read(&r, out, 4) == 0); /* underrun: nothing invented */
	CHECK(audio_ring_write(&r, "0123456789abcdefXYZ", 19) == 16); /* full: short write */
	CHECK(audio_ring_free(&r) == 0);
	audio_ring_clear(&r);
	CHECK(r.len == 0 && audio_ring_write(&r, "ab", 2) == 2);
	printf("audio_ring: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
