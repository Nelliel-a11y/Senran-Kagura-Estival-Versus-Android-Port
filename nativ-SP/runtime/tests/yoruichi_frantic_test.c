/* Simulasi keputusan Frantic engine Yoruichi + lifecycle handle
 * persis cabang fn_810caea2 (spawn sekali, tidak respawn selama
 * handle ada, cleanup saat gate mati). Bukan bukti HP. */
#include <stdio.h>
#include <string.h>
#include "yoruichi_frantic.h"

static int fails, checks;
#define CHECK(cond, msg) do { checks++; if (!(cond)) { \
	printf("FAIL %s\n", msg); fails++; } } while (0)

/* Model cabang engine: state efektif yang dilihat fn asli. */
typedef struct { int handles[12]; int active; int spawns; int kills; } Fx;
static void engine_update(Fx *fx, int effective_state) {
	if (effective_state == 3 || effective_state == 4) {
		for (int i = 0; i < 12; i++)
			if (fx->handles[i] <= 0) {
				fx->handles[i] = 100 + i;
				fx->spawns++;
			}
		fx->active = 1;
	} else if (fx->active) {
		for (int i = 0; i < 12; i++)
			if (fx->handles[i] > 0) {
				fx->handles[i] = 0;
				fx->kills++;
			}
		fx->active = 0;
	}
}

int main(void) {
	/* Keputusan: hanya pemain pl31 + gate menyala. */
	CHECK(yoruichi_frantic_engine_decide(1,0,0,1,0,31,0) == 1,
	      "gate+pemain pl31 state0 -> engine");
	CHECK(yoruichi_frantic_engine_decide(1,0,0,1,0,31,5) == 1,
	      "state5 normal -> engine");
	CHECK(yoruichi_frantic_engine_decide(0,0,0,1,0,31,0) == 0,
	      "gate mati -> original");
	CHECK(yoruichi_frantic_engine_decide(1,1,0,1,0,31,0) == 0,
	      "kill-switch -> original");
	CHECK(yoruichi_frantic_engine_decide(1,0,1,1,0,31,0) == 0,
	      "re-entry hook -> original (anti rekursi)");
	CHECK(yoruichi_frantic_engine_decide(1,0,0,1,1,31,0) == 0,
	      "musuh pl31 aidata -> original");
	CHECK(yoruichi_frantic_engine_decide(1,0,0,2,0,31,0) == 0,
	      "zako type2 -> original");
	CHECK(yoruichi_frantic_engine_decide(1,0,0,1,0,30,0) == 0,
	      "pl lain -> original");
	CHECK(yoruichi_frantic_engine_decide(1,0,0,1,0,31,3) == 0,
	      "sudah Frantic asli -> original tanpa spoof");
	CHECK(yoruichi_frantic_engine_decide(1,0,0,1,0,31,4) == 0,
	      "state4 asli -> original tanpa spoof");

	/* Varian cue decode vtable+0x464. */
	CHECK(yoruichi_frantic_variant(2) == 1, "ret2 varian1");
	CHECK(yoruichi_frantic_variant(12) == 2, "ret12 varian2");
	CHECK(yoruichi_frantic_variant(0) == 0, "ret0 varian0");
	CHECK(yoruichi_frantic_variant(31) == 0, "ret31 varian0");

	/* Lifecycle: spoof hanya selama panggilan engine, state
	 * asli dipulihkan; 12 emitter spawn sekali, frame berikut
	 * nol respawn, gate mati -> cleanup engine kill 12. */
	Fx fx; memset(&fx, 0, sizeof fx);
	int state = 0;
	for (int frame = 0; frame < 120; frame++) {
		int decide = yoruichi_frantic_engine_decide(
			1, 0, 0, 1, 0, 31, state);
		int effective = decide ? YORUICHI_FRANTIC_SPOOF_STATE
		                       : state;
		engine_update(&fx, effective);
		CHECK(state == 0, "state asli tetap 0 sesudah panggilan");
	}
	CHECK(fx.spawns == 12, "spawn tepat 12 emitter");
	CHECK(fx.active == 1, "flag aktif engine set");
	engine_update(&fx, state); /* gate mati: cabang cleanup asli */
	CHECK(fx.kills == 12 && fx.active == 0,
	      "cleanup engine kill 12 + flag bersih");
	/* Spawn ulang sesudah cleanup sah (battle berikutnya). */
	engine_update(&fx, YORUICHI_FRANTIC_SPOOF_STATE);
	CHECK(fx.spawns == 24 && fx.active == 1, "respawn generasi baru");

	printf("yoruichi_frantic_test: %d checks, %d failed\n",
	       checks, fails);
	return fails != 0;
}
