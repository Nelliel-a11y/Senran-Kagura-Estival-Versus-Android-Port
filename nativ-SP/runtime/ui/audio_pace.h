/* audio_pace.h -- how far ahead of the device an output port's queue is kept (window.c audio_output).
 *
 * The pacing returns to the game once the port's queue holds at most `margin` bytes beyond the A/V-sync
 * delay it keeps queued; below that delay the queue is topped up with silence (a gap in the sound). The
 * device takes its buffer from the queue in one piece -- its real size, not the size asked for (Windows'
 * shared mode: 480 frames, 10 ms, for a request of 256) -- so a margin smaller than one device buffer lets
 * every pull drop the queue under the delay: with a game's 256-sample buffers (5.3 ms) that was ~50
 * silence inserts a second, a constant crackle, while 1024-sample buffers (21 ms) stayed clean.
 * The margin: `depth` of the game's buffers, and at least one device buffer plus one game buffer. */
#ifndef RECOMP_AUDIO_PACE_H
#define RECOMP_AUDIO_PACE_H
static inline int audio_pace_margin(int depth, int buffer_bytes, int device_bytes) {
	int m = depth * buffer_bytes;
	if (m < device_bytes + buffer_bytes) m = device_bytes + buffer_bytes;
	return m;
}
/* How long the pacing wait may sleep before re-checking the queue, instead
 * of polling every 1 ms (CRI audit, G85: the Atom thread shares cpu7 with
 * window/CpuFunc at nice -16, so ~1000 wakeups/s preempt them for nothing;
 * a 256-sample grain at 48 kHz only needs a decision every 5.3 ms). The
 * device drains in real time, so the queue crosses `target` after
 * excess/bytes_per_ms; sleeping to that crossing (then 1 ms polls if the
 * device pulls in chunks) returns no later than the old 1 ms poll did, and the queue target
 * itself is unchanged -- continuity and A/V delay are exactly as before,
 * only the wakeup count drops (~5x per grain). Capped at 5 ms so a pause
 * or a stalled device is still noticed promptly; never below the old 1 ms. */
static inline int audio_pace_sleep_ms(int queued, int target, int bytes_per_ms) {
	if (bytes_per_ms <= 0 || queued <= target) return 1;
	int ms = (queued - target - 1) / bytes_per_ms;   /* wake at the crossing ms, as the 1 ms poll returned then */
	if (ms < 1) ms = 1;
	if (ms > 5) ms = 5;
	return ms;
}
#endif
