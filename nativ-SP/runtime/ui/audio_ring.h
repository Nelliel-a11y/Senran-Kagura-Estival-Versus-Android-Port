/* Senran v102: byte ring for the Cubeb callback backend. The producer
 * (guest audio thread) writes real samples only -- never silence top-up;
 * the Cubeb callback reads what is there and fills only its own shortfall
 * with silence. Callers serialise with a mutex; this header is the pure
 * wrap arithmetic so it can be unit-tested on the host. */
#pragma once
#include <stdint.h>
#include <string.h>

typedef struct {
	uint8_t *buf;
	uint32_t cap;   /* bytes, > 0 */
	uint32_t head;  /* read position */
	uint32_t len;   /* bytes held */
} AudioRing;

static inline void audio_ring_init(AudioRing *r, uint8_t *buf, uint32_t cap) {
	r->buf = buf; r->cap = cap; r->head = 0; r->len = 0;
}
static inline void audio_ring_clear(AudioRing *r) { r->head = 0; r->len = 0; }
static inline uint32_t audio_ring_free(const AudioRing *r) { return r->cap - r->len; }

/* Write up to n bytes; returns bytes written (short only when full). */
static inline uint32_t audio_ring_write(AudioRing *r, const void *src, uint32_t n) {
	if (n > audio_ring_free(r)) n = audio_ring_free(r);
	uint32_t tail = r->head + r->len; if (tail >= r->cap) tail -= r->cap;
	uint32_t first = r->cap - tail; if (first > n) first = n;
	memcpy(r->buf + tail, src, first);
	if (n > first) memcpy(r->buf, (const uint8_t *)src + first, n - first);
	r->len += n;
	return n;
}

/* Read up to n bytes into dst; returns bytes read (short = underrun). */
static inline uint32_t audio_ring_read(AudioRing *r, void *dst, uint32_t n) {
	if (n > r->len) n = r->len;
	uint32_t first = r->cap - r->head; if (first > n) first = n;
	memcpy(dst, r->buf + r->head, first);
	if (n > first) memcpy((uint8_t *)dst + first, r->buf, n - first);
	r->head += n; if (r->head >= r->cap) r->head -= r->cap;
	r->len -= n;
	return n;
}
