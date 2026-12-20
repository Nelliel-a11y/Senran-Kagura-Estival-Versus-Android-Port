/* v182 delta runtime_patch host harness: exposes the static repatch.h
 * transforms + chunk serve to the Python simulations
 * (mod-uzaki-shirt/simulate_delta.py, mod-break-off-universal/simulate_delta.py)
 * via ctypes, so local proof runs the exact runtime code on real CATs.
 * Build: cc -O2 -fPIC -shared -I ../core runtime_patch_harness.c -lpthread -o /tmp/runtime_patch_harness.so */
#include <string.h>
static int harness_body_normal, harness_body_transform = 1;
static unsigned harness_settings_gen = 1;
int settings_int(const char *key, int def) {
	if (!strcmp(key, "miyabi_body_normal")) return harness_body_normal;
	if (!strcmp(key, "miyabi_body_transform")) return harness_body_transform;
	return def;
}
unsigned settings_gen(void) { return harness_settings_gen; }
#include "repatch.h"
#include <stdlib.h>

/* transform wrappers: malloc'd out (free with rt_harness_free), 0 on failure;
 * *why_out (when given) receives a static reason string */
uint8_t *rt_harness_shirt(const uint8_t *in, size_t in_len,
                          const uint8_t *donor, size_t donor_len,
                          const uint8_t *payload, size_t payload_len, int is_h,
                          size_t *out_len, const char **why_out) {
	uint8_t *out = 0; const char *why = "?";
	if (!repatch_rt_shirt(in, in_len, donor, donor_len, payload, payload_len,
	                      is_h, &out, out_len, &why)) {
		if (why_out) *why_out = why;
		return 0;
	}
	return out;
}
uint8_t *rt_harness_breakoff(const uint8_t *in, size_t in_len,
                             size_t *out_len, const char **why_out) {
	uint8_t *out = 0; const char *why = "?";
	if (!repatch_rt_breakoff(in, in_len, &out, out_len, &why)) {
		if (why_out) *why_out = why;
		return 0;
	}
	return out;
}
void rt_harness_free(void *p) { free(p); }

/* chunk serve wrappers (integration simulation over a synthetic fs) */
void rt_harness_reload(void) { repatch_reload(); }
int rt_harness_chunk_of(const char *fs, const char *host_path, int *src_mod) {
	return repatch_chunk_of_path(fs, host_path, 0, src_mod);
}
int rt_harness_overlay(const char *fs, int chunk, int src_mod,
                       uint64_t read_off, void *buf, size_t n_read) {
	return repatch_chunk_overlay(fs, 0, chunk, src_mod, read_off, buf, n_read);
}
size_t rt_harness_fill(const char *fs, int chunk, int src_mod,
                       uint64_t read_off, void *buf, size_t have, size_t want) {
	return repatch_chunk_fill(fs, 0, chunk, src_mod, read_off, buf, have, want);
}
int rt_harness_bin_overlay(const char *fs, int chunk, int src_mod,
                           uint64_t read_off, void *buf, size_t n_read) {
	return repatch_chunk_bin_overlay(fs, 0, chunk, src_mod, read_off, buf, n_read);
}
uint64_t rt_harness_virtual_size(const char *fs, int chunk, int src_mod, uint64_t real_size) {
	return repatch_chunk_virtual_size(fs, 0, chunk, src_mod, real_size);
}
int rt_harness_entries(void) { return repatch_chunk_n; }
