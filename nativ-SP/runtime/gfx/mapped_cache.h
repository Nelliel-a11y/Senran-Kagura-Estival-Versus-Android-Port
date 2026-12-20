/* Senran v99 stage 1: pure key/hash/budget rules for the persistent SDL_GPU
 * index-buffer cache. Content hash is the generation: same guest address with
 * different bytes is a different entry, so no mprotect/dirty faulting is used. */
#ifndef MAPPED_CACHE_H
#define MAPPED_CACHE_H
#include <stdint.h>
#include <string.h>

#define MAPPED_CACHE_SMALL_BYTES (12u * 1024u) /* Vita3K DoubleBuffer small-buffer threshold */
#define MAPPED_CACHE_MIN_BYTES 4096u /* v106: small index buffers stay on ring; protect/admission cost ate saving */
#define MAPPED_CACHE_MAX_BYTES (1024u * 1024u)

static inline uint64_t mapped_cache_mix64(uint64_t x) {
	x ^= x >> 33; x *= 0xff51afd7ed558ccdull; x ^= x >> 33;
	x *= 0xc4ceb9fe1a85ec53ull; x ^= x >> 33; return x;
}
/* v101: eight independent lanes, 64 bytes/iteration (the v99/v100 serial
 * mix64-per-8-bytes cost 0.7-1.44 ms/frame on T612, more than the index copy
 * it saved, so cache ON was slower). Lanes fold into the same 128-bit key;
 * any changed word changes its lane for good. Unaligned-safe. */
static inline uint64_t mapped_cache_step(uint64_t h, uint64_t w) {
	h = (h ^ w) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; return h;
}
static inline void mapped_cache_hash(const void *data, uint32_t bytes, uint64_t *h0, uint64_t *h1) {
	const uint8_t *p = (const uint8_t *)data;
	uint64_t l0 = 0x243F6A8885A308D3ull ^ bytes, l1 = 0x13198A2E03707344ull,
	         l2 = 0xA4093822299F31D0ull, l3 = 0x082EFA98EC4E6C89ull,
	         l4 = 0x452821E638D01377ull, l5 = 0xBE5466CF34E90C6Cull,
	         l6 = 0xC0AC29B7C97C50DDull, l7 = 0x3F84D5B5B5470917ull;
	uint32_t i = 0;
	for (; i + 64 <= bytes; i += 64) {
		uint64_t w[8]; memcpy(w, p + i, 64);
		l0 = mapped_cache_step(l0, w[0]); l1 = mapped_cache_step(l1, w[1]);
		l2 = mapped_cache_step(l2, w[2]); l3 = mapped_cache_step(l3, w[3]);
		l4 = mapped_cache_step(l4, w[4]); l5 = mapped_cache_step(l5, w[5]);
		l6 = mapped_cache_step(l6, w[6]); l7 = mapped_cache_step(l7, w[7]);
	}
	for (; i + 8 <= bytes; i += 8) { uint64_t w; memcpy(&w, p + i, 8); l0 = mapped_cache_step(l0, w); }
	if (i < bytes) { uint64_t w = 0; memcpy(&w, p + i, bytes - i); l1 = mapped_cache_step(l1, w); }
	uint64_t a = l0, b = l4;
	a = mapped_cache_step(a, l1); a = mapped_cache_step(a, l2); a = mapped_cache_step(a, l3);
	b = mapped_cache_step(b, l5); b = mapped_cache_step(b, l6); b = mapped_cache_step(b, l7);
	*h0 = a; *h1 = b;
}
/* v106 sampled fingerprint for first-sighting admission: three 64-byte
 * windows (head/middle/tail), cheap enough for dynamic candidates and only
 * an admission gate -- admitted bytes are protected/generation-validated. */
static inline uint64_t mapped_cache_fingerprint(const void *data, uint32_t bytes) {
	const uint8_t *p = (const uint8_t *)data; uint64_t h = 0x243F6A8885A308D3ull ^ bytes;
	uint32_t offs[3] = {0, bytes > 64 ? (bytes - 64) / 2 : 0, bytes > 64 ? bytes - 64 : 0};
	for (int k = 0; k < 3; k++) { uint32_t n = bytes - offs[k] < 64 ? bytes - offs[k] : 64;
		for (uint32_t i = 0; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, p + offs[k] + i, 8); h = mapped_cache_step(h, w); } }
	return h;
}
static inline int mapped_cache_candidate(uint32_t bytes) {
	return bytes >= MAPPED_CACHE_MIN_BYTES && bytes <= MAPPED_CACHE_MAX_BYTES;
}
static inline int mapped_cache_key_eq(uint32_t addr0, uint32_t bytes0, int isize0, uint64_t a0, uint64_t b0,
                                      uint32_t addr1, uint32_t bytes1, int isize1, uint64_t a1, uint64_t b1) {
	return addr0 == addr1 && bytes0 == bytes1 && isize0 == isize1 && a0 == a1 && b0 == b1;
}
#endif
