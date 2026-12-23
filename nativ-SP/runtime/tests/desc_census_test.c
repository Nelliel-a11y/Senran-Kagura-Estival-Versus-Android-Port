/* Host test: descriptor-layout census (no GPU).
 * cc -std=c99 -Wall -Wextra -o /tmp/desc_census_test desc_census_test.c && /tmp/desc_census_test */
#include <stdio.h>
#include <string.h>
#include "../gfx/desc_census.h"

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

int main(void) {
	/* key packing: every field distinguishes, clamps hold, 0 never emitted */
	uint32_t base = desc_layout_key(0, 2, 2, 3, 0, 2, 0, 0);
	CHECK(base != 0);
	CHECK(desc_layout_key(1, 2, 2, 3, 0, 2, 0, 0) != base);
	CHECK(desc_layout_key(0, 1, 2, 3, 0, 2, 0, 0) != base);
	CHECK(desc_layout_key(0, 2, 4, 3, 0, 2, 0, 0) != base);
	CHECK(desc_layout_key(0, 2, 2, 4, 0, 2, 0, 0) != base);
	CHECK(desc_layout_key(0, 2, 2, 3, 1, 2, 0, 0) != base);
	CHECK(desc_layout_key(0, 2, 2, 3, 0, 4, 0, 0) != base);
	CHECK(desc_layout_key(0, 2, 2, 3, 0, 2, 1, 0) != base);
	CHECK(desc_layout_key(0, 2, 2, 3, 0, 2, 0, 1) != base);
	CHECK(desc_layout_key(0, 0, 0, 0, 0, 0, 0, 0) != 0);
	CHECK(desc_layout_key(99, 99, 99, 99, 99, 99, 0, 0) ==
	      desc_layout_key(31, 7, 7, 31, 7, 7, 0, 0));
	CHECK(desc_layout_key(-1, -1, -1, -1, -1, -1, 0, 0) ==
	      desc_layout_key(0, 0, 0, 0, 0, 0, 0, 0));

	/* crowded-battle sim: 345 draws/frame x 60, layout mix like vc202
	 * (pipe binds ~95-130/fr, fsamp bind ~130-170): a dominant character
	 * layout, an effect layout, a UI layout, rare variants */
	static DescCensus c; desc_census_reset(&c);
	uint32_t chr = desc_layout_key(0, 2, 2, 3, 0, 2, 0, 0);
	uint32_t fx  = desc_layout_key(0, 1, 2, 1, 0, 2, 1, 0);
	uint32_t ui  = desc_layout_key(0, 1, 2, 1, 0, 2, 0, 0);
	for (int fr = 0; fr < 60; fr++)
		for (int i = 0; i < 345; i++) {
			uint32_t k = (i % 10 < 6) ? chr : (i % 10 < 8) ? fx : (i % 10 < 9) ? ui
			           : desc_layout_key(0, 2, 2, 1 + (i % 5), 0, 2, 0, 0);
			desc_census_note(&c, k);
		}
	DescCensusSnap s; desc_census_snapshot(&c, &s);
	CHECK(s.draws == 345u * 60u);
	CHECK(s.distinct >= 3 && s.distinct <= 8);
	CHECK(s.top_key[0] == chr && s.top_count[0] > s.draws / 2);
	CHECK(s.same_prev + s.switches == s.draws - 1);
	CHECK(s.overflow == 0);
	printf("sim: draws %llu distinct %d switch/fr %.1f same-prev %.1f%% top1 %.1f%%\n",
	       (unsigned long long)s.draws, s.distinct, s.switches / 60.0,
	       100.0 * (double)s.same_prev / (double)s.draws,
	       100.0 * (double)s.top_count[0] / (double)s.draws);

	/* overflow: >256 distinct layouts counted, table stays bounded */
	desc_census_reset(&c);
	for (int i = 0; i < 400; i++)
		desc_census_note(&c, desc_layout_key(i % 32, (i / 32) % 8, 2, (i / 256) % 32, 0, 2, 0, 0));
	desc_census_snapshot(&c, &s);
	CHECK(s.distinct == DESC_CENSUS_SLOTS);
	CHECK(s.overflow == 400 - DESC_CENSUS_SLOTS);
	CHECK(s.draws == 400);

	/* reset clears prev: first draw after reset is not a switch */
	desc_census_reset(&c);
	desc_census_note(&c, chr); desc_census_note(&c, chr); desc_census_note(&c, fx);
	desc_census_snapshot(&c, &s);
	CHECK(s.draws == 3 && s.same_prev == 1 && s.switches == 1 && s.distinct == 2);

	printf(fails ? "desc_census_test: %d FAIL\n" : "desc_census_test: all ok\n", fails);
	return fails != 0;
}
