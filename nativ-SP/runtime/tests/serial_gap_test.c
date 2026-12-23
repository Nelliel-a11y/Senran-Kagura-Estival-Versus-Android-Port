/* serial_gap_test.c -- guest/render serial gap counters (gfx/serial_gap.h).
 * cc -O1 -Wall -I ../gfx serial_gap_test.c -o /tmp/serial_gap_test */
#include <stdio.h>
#include <string.h>
#include "serial_gap.h"

static int checks, failed;
#define CHECK(c) do { checks++; if (!(c)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void) {
	SerialGap g; memset(&g, 0, sizeof g);
	char line[256];
	CHECK(sg_format(&g, line, sizeof line) == 0);        /* no frame yet */
	/* frame 1: present 0, first scene +10ms, first submit +25ms, 2 submits */
	sg_present(&g, 1000000);
	sg_scene_begin(&g, 1010000);
	sg_scene_begin(&g, 1015000);                          /* second scene ignored */
	sg_submit(&g, 1025000, 300, 4);
	sg_submit(&g, 1030000, 50, 1);                        /* counts, not record gap */
	/* frame 2: guest 20ms, record 5ms */
	sg_present(&g, 1100000);
	sg_scene_begin(&g, 1120000);
	sg_submit(&g, 1125000, 350, 5);
	sg_present(&g, 1200000);                              /* closes frame 2 */
	CHECK(g.frames == 2);
	CHECK(sg_format(&g, line, sizeof line) == 1);
	CHECK(strstr(line, "guest 15.00 ms avg 20.00 max") != NULL);
	CHECK(strstr(line, "record 10.00 avg 15.00 max") != NULL);
	CHECK(strstr(line, "1.5 submits/frame, 350 draws/frame, 5.0 passes/frame") != NULL);
	CHECK(g.frames == 0 && g.submits == 0);               /* window reset */
	/* a submit before any scene (upload) never fakes a record gap */
	sg_submit(&g, 1210000, 1, 1);
	sg_scene_begin(&g, 1220000);
	sg_submit(&g, 1221000, 10, 1);
	sg_present(&g, 1300000);
	CHECK(sg_format(&g, line, sizeof line) == 1);
	CHECK(strstr(line, "record 1.00 avg 1.00 max") != NULL);
	printf("serial_gap: %d checks, %d failed\n", checks, failed);
	return failed != 0;
}
