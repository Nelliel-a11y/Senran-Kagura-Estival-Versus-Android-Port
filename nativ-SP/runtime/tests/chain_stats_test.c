/* chain_stats_test.c: vc215-fix2 frame-chain instrumentation (pure logic).
 *   cc -O1 -g -Wall chain_stats_test.c -o /tmp/chain_stats_test && /tmp/chain_stats_test */
#include <stdio.h>
#include <string.h>
#include "../gfx/chain_stats.h"
static int checks, fails;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
int main(void) {
	ChainStats s; memset(&s, 0, sizeof s);
	char line[256];
	CHECK(chain_format(&s, 300, line, sizeof line) == 0);   /* nothing sampled: no line */
	CHECK(chain_format(&s, 0, line, sizeof line) == 0);
	/* G85-like window: 300 presents, drains mostly waiting on a deep queue */
	for (int i = 0; i < 600; i++) chain_drain(&s, 120, 1, 9000);
	for (int i = 0; i < 300; i++) chain_drain(&s, 0, 0, 0);
	for (int i = 0; i < 780; i++) chain_batch(&s, 140, 11000);
	chain_batch(&s, 367, 47000);
	CHECK(s.drains == 900 && s.waited == 600 && s.depth_max == 120);
	CHECK(s.batches == 781 && s.batch_hold_max_us == 47000);
	CHECK(chain_format(&s, 300, line, sizeof line) == 1);
	CHECK(strstr(line, "drains 3.0/fr waited 2.0/fr drain-wait 18.00 ms/fr") != 0);
	CHECK(strstr(line, "depth avg 80.0 max 120") != 0);
	CHECK(strstr(line, "hold") != 0 && strstr(line, "max 47.00 ms") != 0);
	/* T820-like window: queue empty at drain, no wait */
	memset(&s, 0, sizeof s);
	for (int i = 0; i < 300; i++) { chain_drain(&s, 0, 0, 0); chain_batch(&s, 130, 4000); }
	CHECK(chain_format(&s, 300, line, sizeof line) == 1);
	CHECK(strstr(line, "waited 0.0/fr drain-wait 0.00 ms/fr depth avg 0.0 max 0") != 0);

	AcqSplit a; memset(&a, 0, sizeof a);
	double avg[5];
	acq_split_avg_ms(&a, avg);
	CHECK(avg[0] == 0 && avg[4] == 0);   /* no samples: zeros, no div-by-zero */
	/* G85 acquire_ms 6.6 median split hypothetically: fence+lock dominate */
	for (int i = 0; i < 100; i++) acq_split_add(&a, 3000, 2000, 100, 1000, 500);
	acq_split_avg_ms(&a, avg);
	CHECK(avg[0] == 3.0 && avg[1] == 2.0 && avg[2] == 0.1 && avg[3] == 1.0 && avg[4] == 0.5);
	CHECK(a.n == 100);
	printf("chain_stats: %d checks, %d failed\n", checks, fails);
	return fails != 0;
}
