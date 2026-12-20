/* Senran startup timing (v174, arahan Nelliel: buka game
 * seringan mungkin). Log v173 tidak punya timestamp absolut
 * sebelum frame pertama (frame clock mulai 0 di frame 1, scene
 * transition-age kebanyakan dwell pengguna di title/movie),
 * jadi biaya startup Main->title/menu belum terukur dan
 * deferral apa pun belum boleh dibundle tanpa bukti.
 * Header ini hanya instrumentasi log-only, terpisah dari fix
 * kamera: t0 = masuk main() (sesudah launcher Main, sebelum
 * addon summary/settings/load image), milestone dicatat di
 * addon-summary selesai, settings selesai, image+module
 * selesai, window_run mulai, frame pertama submit, dan scene
 * berubah (hooks.c, termasuk scene12 Dojo pertama = menu bisa
 * dipakai). Nol perubahan visual/gameplay/save/urutan init.
 * Kandidat deferral dinilai dari selisih milestone log HP
 * berikutnya, satu per build, rute sama. */
#ifndef STARTUP_TIMING_H
#define STARTUP_TIMING_H
#include <stdint.h>
#include <stdio.h>
#include <time.h>

__attribute__((weak)) uint64_t startup_t0_us_shared;

static inline uint64_t startup_now_us(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000ull + (uint64_t)t.tv_nsec / 1000;
}
static inline void startup_timing_begin(void) {
	__atomic_store_n(&startup_t0_us_shared, startup_now_us(),
	                 __ATOMIC_RELEASE);
}
static inline double startup_elapsed_s(void) {
	const uint64_t t0 = __atomic_load_n(&startup_t0_us_shared,
	                                    __ATOMIC_ACQUIRE);
	if (!t0) return -1.0;
	return (double)(startup_now_us() - t0) / 1e6;
}
static inline void startup_milestone(const char *name) {
	fprintf(stderr, "    startup: %s at %.3f s sejak main (v174 timing log-only)\n",
	        name, startup_elapsed_s());
}
#endif
