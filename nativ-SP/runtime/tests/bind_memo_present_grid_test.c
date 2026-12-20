/*
 * bind_memo_present_grid_test.c -- Senran v91: the negative target_view
 * memo (runtime/gfx/bind_memo.h) and the absolute present slot grid +
 * full-rect snap (runtime/ui/present_grid.h).
 *
 *   cc -O1 -Wall -I ../gfx -I ../ui bind_memo_present_grid_test.c -o /tmp/bmpg_test && /tmp/bmpg_test
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "bind_memo.h"
#include "present_grid.h"
/* v93: call through the named-arg struct exactly as window.c does */
#define DUE(g_,last_,P_,M_,now_) present_grid_due(g_, (PresentGridDueArgs){ .last_submit = (last_), .period = (P_), .margin = (M_), .now = (now_) })

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void test_bind_memo(void) {
	static BindMemoEntry tab[BIND_MEMO_SLOTS];
	uint32_t fmt = 0;
	/* empty / serial 0 / data 0 never hit */
	CHECK(!bind_memo_lookup(tab, 1, 0x1000, 0x0c000000, 64, 64, 0, 0, &fmt));
	bind_memo_store(tab, 0, 0x1000, 0x0c000000, 64, 64, 0, 0, 7);
	CHECK(!bind_memo_lookup(tab, 0, 0x1000, 0x0c000000, 64, 64, 0, 0, &fmt));
	bind_memo_store(tab, 1, 0, 0x0c000000, 64, 64, 0, 0, 7);
	CHECK(!bind_memo_lookup(tab, 1, 0, 0x0c000000, 64, 64, 0, 0, &fmt));
	/* store + hit, dbest_fmt reproduced */
	bind_memo_store(tab, 1, 0x1000, 0x0c000000, 64, 64, 0x20, 0x30, 0x01266000);
	CHECK(bind_memo_lookup(tab, 1, 0x1000, 0x0c000000, 64, 64, 0x20, 0x30, &fmt) && fmt == 0x01266000);
	/* every key field matters: serial (structural change), descriptor */
	CHECK(!bind_memo_lookup(tab, 2, 0x1000, 0x0c000000, 64, 64, 0x20, 0x30, &fmt));
	CHECK(!bind_memo_lookup(tab, 1, 0x2000, 0x0c000000, 64, 64, 0x20, 0x30, &fmt));
	CHECK(!bind_memo_lookup(tab, 1, 0x1000, 0x12005000, 64, 64, 0x20, 0x30, &fmt));
	CHECK(!bind_memo_lookup(tab, 1, 0x1000, 0x0c000000, 128, 64, 0x20, 0x30, &fmt));
	CHECK(!bind_memo_lookup(tab, 1, 0x1000, 0x0c000000, 64, 128, 0x20, 0x30, &fmt));
	CHECK(!bind_memo_lookup(tab, 1, 0x1000, 0x0c000000, 64, 64, 0x00, 0x30, &fmt));  /* layout */
	CHECK(!bind_memo_lookup(tab, 1, 0x1000, 0x0c000000, 64, 64, 0x20, 0x00, &fmt));  /* mips */
	/* many distinct textures coexist; re-store at a new serial replaces */
	for (uint32_t i = 0; i < 500; i++)
		bind_memo_store(tab, 3, 0x10000 + i * 0x1000, 0x0c000000, 64, 64, 0, 0, i);
	int hits = 0;
	for (uint32_t i = 0; i < 500; i++) {
		uint32_t f = 0xffffffff;
		if (bind_memo_lookup(tab, 3, 0x10000 + i * 0x1000, 0x0c000000, 64, 64, 0, 0, &f) && f == i) hits++;
	}
	CHECK(hits > 430);   /* direct-mapped: a few collisions evict, never a wrong hit */
	/* a wrong hit is impossible even after eviction churn */
	for (uint32_t i = 0; i < 500; i++) {
		uint32_t f = 0xffffffff;
		if (bind_memo_lookup(tab, 3, 0x10000 + i * 0x1000, 0x0c000000, 64, 64, 0, 0, &f))
			CHECK(f == i);
	}
}

static void test_present_grid(void) {
	const uint64_t P = 16667;
	const int64_t M = -1000;
	PresentGrid g = {0};
	/* first due = relative v90 due, anchored */
	CHECK(DUE(&g, 100000, P, M, 100000) == 100000 + (int64_t)P + M);
	CHECK(g.resyncs == 1);
	/* submit on slot, jitter +300: next slot unmoved (phase held) */
	present_grid_submitted(&g, 100000 + (int64_t)P + M + 300, M);
	CHECK(DUE(&g, 100000 + (int64_t)P + M + 300, P, M, 100000 + (int64_t)P) ==
	      100000 + 2 * (int64_t)P + M);
	CHECK(g.resyncs == 1);
	/* guest slower than panel (20 ms): due in the past, no wait, no resync churn */
	int64_t last = 100000 + 2 * (int64_t)P + M;
	for (int i = 0; i < 20; i++) {
		int64_t now = last + 20000;
		int64_t due = DUE(&g, last, P, M, now);
		CHECK(due <= now);
		present_grid_submitted(&g, now, M);
		last = now;
	}
	CHECK(g.resyncs <= 8);   /* occasional re-anchor when guest cadence drifts a full slot past: due stays in the past, no wait */
	/* burst: frame ready 5 ms after submit waits for the slot, spacing >= period+margin from anchor */
	{
		PresentGrid b = {0};
		int64_t due0 = DUE(&b, 0, P, M, 0);
		CHECK(due0 == (int64_t)P + M);
		present_grid_submitted(&b, due0, M);
		int64_t due1 = DUE(&b, due0, P, M, due0 + 5000);
		CHECK(due1 == due0 + (int64_t)P);
		CHECK(due1 - due0 >= (int64_t)P + M);
	}
	/* stall > period past slot: resync to relative due (no catch-up) */
	{
		PresentGrid s = {0};
		DUE(&s, 0, P, M, 0);
		present_grid_submitted(&s, (int64_t)P + M, M);
		int64_t now = 500000;
		CHECK(DUE(&s, (int64_t)P + M, P, M, now) == (int64_t)P + M + (int64_t)P + M);
		CHECK(s.resyncs == 2);
	}
	/* period change (framegen output): resync */
	{
		PresentGrid s = {0};
		DUE(&s, 0, P, M, 0);
		CHECK(DUE(&s, 0, 8333, M, 1000) == 8333 + M);
		CHECK(s.resyncs == 2);
	}
	/* stale future slot (overlay pause): resync */
	{
		PresentGrid s = {0};
		s.next_due = 1000000; s.period = P;
		CHECK(DUE(&s, 0, P, M, 0) == (int64_t)P + M);
	}
	/* submitted advances arithmetically over many skipped slots */
	{
		PresentGrid s = {0};
		DUE(&s, 0, P, M, 0);
		present_grid_submitted(&s, 1000000, M);
		CHECK(s.next_due > 1000000 && s.next_due <= 1000000 + (int64_t)P);
		CHECK((s.next_due - ((int64_t)P + M)) % (int64_t)P == 0);   /* still on the anchor phase */
	}
	/* period 0 / nonsense args: submit now, never park the window thread
	 * (v91 black screen: swapped call args made period huge) */
	{
		PresentGrid s = {0};
		CHECK(DUE(&s, 5000, 0, M, 6000) == 6000);
		CHECK(DUE(&s, 6000, (uint64_t)-1000, 16667, -1000) == -1000);
		CHECK(DUE(&s, 999999999, P, M, 6000) == 6000);
	}
	/* v93 bounded wait: due never more than one period ahead of now,
	 * whatever the anchor state (black-screen regression guard) */
	{
		PresentGrid s = {0};
		for (int64_t now = 0; now < 2000000; now += 7331) {
			int64_t due = DUE(&s, now - 5000, P, M, now);
			CHECK(due <= now + (int64_t)P);
			present_grid_submitted(&s, due > now ? due : now, M);
		}
	}
}

static void test_snap(void) {
	float dx, dy, dw, dh;
	/* 1.5x Hor+ float rect: a fraction short of full -> exact full */
	dx = 0.0001f; dy = 0.2f; dw = 2399.9998f; dh = 1079.6f;
	CHECK(present_rect_snap_full(2400, 1080, &dx, &dy, &dw, &dh));
	CHECK(dx == 0 && dy == 0 && dw == 2400 && dh == 1080);
	/* already exact */
	dx = 0; dy = 0; dw = 2400; dh = 1080;
	CHECK(present_rect_snap_full(2400, 1080, &dx, &dy, &dw, &dh));
	/* letterbox / pillar never snaps */
	dx = 247.1f; dy = 0; dw = 1905.9f; dh = 1080;
	CHECK(!present_rect_snap_full(2400, 1080, &dx, &dy, &dw, &dh));
	CHECK(dx == 247.1f && dw == 1905.9f);
	/* 21:9 bars top/bottom never snap */
	dx = 0; dy = 40; dw = 2400; dh = 1000;
	CHECK(!present_rect_snap_full(2400, 1080, &dx, &dy, &dw, &dh));
	/* degenerate */
	dx = 0; dy = 0; dw = 0; dh = 0;
	CHECK(!present_rect_snap_full(0, 0, &dx, &dy, &dw, &dh));
}

int main(void) {
	test_bind_memo();
	test_present_grid();
	test_snap();
	printf("bind_memo_present_grid_test: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
