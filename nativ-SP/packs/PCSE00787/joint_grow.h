/* v166 (log 2026-12-20 07:43 importer165 patch ON, Free Battle
 * Kurumi pl19 vs pl1 bg23): cat-arena pool alloc failed 12/12 CPU
 * (caps 64..3967680, lender=1 offset=0), zero deploy, cat-guard
 * undeployed x24, ptr-guard x8, hair-drive copied=0, call to 0
 * lr 0x810ed3c1 (getTmd guard returned 0, consumer derefed it).
 * Root: fixed type0 CPU pool full at battle load (cap=64 fails =
 * not size), lender placement already failed. Fix: pool alloc
 * first (stock semantics), guest debug malloc fallback with the
 * same alignment (SceLibcMalloc grows; script raw-deploy 5/5 in
 * the same log), registry/unlink/reuse unchanged, src= logged.
 * v165 (heads-only + transform FC root, log 2026-12-20 07:23
 * importer164): CAT arena base never deployed. fn_8105256e(file,raw)
 * sizes the CPU/GPU arenas (entry+0x68/+0x6c) and places them via
 * lender fn_81050972 (entry+0x70/+0x74); over lender capacity the
 * placement returns 0 and constructors bump cursors entry+0x60/+0x64
 * from base 0, so entry+0x38 (TMD array) = 0x20 and entry+0x3c (sub
 * array) = cursor offsets (0x34c9e0/0x99b0...) -- part construction
 * and transform lookup fn_810533ca then deref/blx garbage. Stock
 * deployed entry form verified in recomp: +0x38 = +0x70+cursor,
 * stride 0x738, count s16+0x50; +0x3c = +0x70+cursor, stride 20,
 * count s16+0x52; unload fn_8104faf6 zeroes arena bytes, keeps
 * bases for reuse. v165: after fn_8105256e, a missing arena base
 * with nonzero capacity is pool-allocated exactly like the
 * lender<0 path (fn_810575e6 type0/align16 CPU, type1/align256
 * GPU), zeroed, installed, tracked, and unlinked from the lender
 * list so compaction fn_81052c22 cannot move it back into the
 * over-capacity lender; reuse on second Mulai/reopen is the
 * original base-kept path. Getters fn_81052f34/fn_81052fbe and
 * consumers fn_810533ca/fn_81053048 refuse offset-like bases /
 * non-code vtable slots (return 0, logged, never blx 0); part
 * size-calc returns 0 for offset-like tmd instead of sizing from
 * 0x20. Plain TmoInstance vptr 0x813deb30 accepted beside Blend
 * 0x813deb38 (v164 refused every plain registration, hair-drive
 * copied=0); ptr-guard log cap is per-site.
 * v164 joint-grow (Kurumi spawn crash ptr-guard; v163 raw-deploy
 * preserved): v163 phone logs 2026-12-20 06:49 (manual + Free
 * Battle, importer163) raw-deploy 5/5 OK, body settmo need=455
 * cap=455, hair settmo need=150 cap=455, then segfault before any
 * hair-drive copied log; part-guard zero-sub x14-16 with desc
 * tmd=0x20 sub=offset-like (0x34c9e0/0x1e70/0x8220/0x99b0):
 * chunk entry +0x38/+0x3c are unrelocated offsets (lender base 0),
 * so part descriptors are garbage for Kurumi parts and every
 * pointer downstream (obj/data/hdr/hash array, record buf, joint
 * -map list vtable, blend slots, stale hair pair) must be
 * validated before deref. v164: plausibility-check all of those
 * (guest heap range + alignment, code range for vtable entries),
 * refuse + log instead of dereferencing garbage, clear a stale
 * hair pair, mark cap>need record tail +0x24=-1 at SetTmo entry
 * (cap455/need150 tail was Init identity-mapped with uninitialised
 * curve pointers until joint-map clamp ran), bound transplant
 * slots by actual record capacity. Stock pointers are all in
 * range, so stock behaviour is unchanged. Update-layer/DLC/base
 * interaction: this file reads no repatch/addcont state and
 * writes no files/save; ptr range accepts heap + eboot static
 * so update/DLC objects are not refused; rollback is the
 * existing RECOMP_SENRAN_JOINT_GROW_OFF / HAIR_DRIVE_OFF kill
 * switches and the update layer's own .off toggle, untouched.
 * (v163+complete-patch log 2026-12-20 06:56 cannot-open is
 * upstream: update PRESENT ON, filename.bin malformed/per-entry
 * overlay off, open (null), stuck scene0 before joint-grow
 * armed -- not this path.)
 * v163 joint-grow (raw-deploy repair; v162 reload/donor/part guards
 * preserved): v162 phone log 2026-12-20 01:05 (reopen, pl19 vs pl19)
 * id21 anim/attack/ai + param-enemy/player entries flags=0x6
 * loaded=1 lender=1 data=0 size=148352/80256/75456/1280/1728, but
 * entry+0x14 raw source pointers are nonzero and exactly contiguous
 * by file size (anim 0x2498a9a0 +148352 = attack 0x249aed20,
 * +80256 = param-player 0x249c26a0, +1728 = ai 0x249c2d60,
 * +75456 = param-enemy 0x249d5420): the raw buffers exist, only
 * lender placement fn_81050972(file,lender,size,offset=[entry+0xc])
 * failed (placement base+offset+size over base+capacity
 * fn_81057820(lender,type0), returns 0; loadChunk still sets
 * loaded+size). Donor id2/id3 entries are empty (flags=0x1 size=0
 * raw=0) so donor-construct cannot help, and the EMPTY fallback is
 * not consumable by cast-init (part-guard zero-sub spam, then
 * call to 0 lr=0x8104fbb5). v163: when getChunkData/reload still
 * yields no valid src, validate the raw buffer at entry+0x14
 * (anim 104/397 counts, attack header 0x67 + 10 groups + tail
 * bounded by size, ai count, param size; RLE-decompress via
 * fn_81054a3c/fn_81054a88 when s16 entry+0x5e != 0, plain copy
 * when entry+0x5c type path), guest-alloc a copy, install it as
 * entry+0x18 deployed data (flags loaded, size) so the original
 * SetScript/param memcpy read it unchanged, and track ownership:
 * script-clear undeploys (entry+0x18=0, loaded bit cleared) and
 * frees our alloc exactly once; if lender compaction moved
 * entry+0x18 meanwhile, the entry is left untouched and only our
 * superseded alloc is freed. Duplicate player+enemy share the
 * script slot + deployed copy; second Mulai/reopen re-deploys
 * from the still-resident raw buffer. No EMPTY fallback for a
 * valid raw buffer. Diag logs offset/lender base/cap/type/
 * decompress/raw/size. Kill switch RECOMP_SENRAN_RAW_DEPLOY_OFF.
 * v162 joint-grow (script chunk reload + donor-construct + part
 * vtable guards; v161 attack-header fix preserved):
 * v161 phone log 2026-12-20 00:49 (Free Battle bg23, Kurumi full):
 * prev gen1 pl1 player vs pl19 enemy entered/exited cleanly
 * (enemy Kurumi stiff, hybrid Ryona timing -- mod v0.4, not APK);
 * gen2 pl19 vs pl19 second Mulai crashed in part-create
 * fn_810f1622 virtual [part+0xc4] vtable+0x80=0 (lr 0x810f19a1)
 * after blend-construct 136/67, before any SetScript; reopen
 * pl19 vs pl19 first Mulai: SetScript id21 anim/attack/ai chunk
 * entries flags=0x6 loaded=1 size>0 but data=0, EMPTY fallback,
 * then id0 parse and call to 0 in part size-calc fn_810f11e2
 * ([desc+4] vtable+0x18=0, lr 0x810f1265). loadChunk fn_810526fc
 * sets flags|=4 at the end even when its pool/lender alloc
 * returned 0 (data stored 0, size stored), and early-outs while
 * bit2 is set, so a data-null loaded entry never retries.
 * v162: SetScript guard force-reloads a missing/invalid script
 * or param chunk once per clear cycle (clear bit2, call
 * fn_810526fc, re-check, log script-reload); fallback constructs
 * a real donor script (load+parse id2..) instead of the empty
 * zero-count script that cast-init cannot consume (empty only
 * if donor construction also fails, logged EMPTY-UNSAFE);
 * part-create/size-calc vtable guards skip/zero a broken part
 * instead of call to 0. cap=455 is the Kurumi v0.3 skeleton
 * itself (blend boneCount=455, clip 453/455 <= cap), NOT a
 * missing pre-grow: pregrow=0 is expected, 455 must not be
 * raised to 512 (v160 pool lesson).
 * v161 joint-grow (selective pre-grow + SetScript guard/fallback,
 * attack-header/mapping/param/retry fix after v160 Free Battle log):
 * v160 phone log: pre-grow512 on ALL 219 instances (BlendConstruct
 * raised every boneCount to 512) exhausted the guest pool/cache;
 * SetScript id21 chunk src=0 for anim/attack/ai, size-calc garbage
 * pool allocs (0x474fc580...), guard SKIP x4 left uninitialised
 * action objects, virtual call to 0 (lr 0x810f1265). v161 pre-grows
 * ONLY Kurumi/pl19 skeleton caps 245/82/126 (costume/face/hair;
 * weapon 13 and every stock cap stay stock, on-demand grow covers
 * clip>cap), preflights SetScript chunk provenance, and installs a
 * donor-clone or parser-built empty script instead of skipping into
 * a null vtable. v160: (v159 on-demand + Init pre-grow 512 + diagnostics): grow-on-demand TmoInstance/BlendTmoInstance joint
 * record buffers so a clip with more bones than the skeleton (Kurumi
 * v0.1 body clip 453/455 vs costume 245, face 165 vs 82, hair 150 vs
 * 126, weapon 29 vs 13) does not overflow the 44-byte record buffer.
 * Included by hooks.c (built into libmain alone); host-tested by
 * runtime/tests/joint_grow_test.c with a mock guest arena.
 *
 * Guest facts (eboot.bin.elf, Thumb; verified in recomp parts):
 * - TmoInstance::Init 0x8120c2e2(this, cap, buf): buf!=0 -> [this+8]=buf
 *   ([this+4] untouched); buf==0 -> guest-alloc cap*44, [this+4]=[this+8]
 *   =alloc. [this+0xc]=cap; records[i]+0x24=+0x26=i, +0x28=-1.
 * - SetTmd 0x8120c42e / SetTmo 0x8120c4c6(this, obj): loop over the
 *   object's bone count (s16 at [[obj+8]+4]+2), write record fields
 *   +0..+0x20 only. NO capacity check -> heap/lender overflow when the
 *   clip has more bones than the instance capacity.
 * - SetJointMap 0x8120c618(this, list): loop i<[this+0xc],
 *   record[i]+0x24 = list->find(hash[i]) where hash[] is the current
 *   object's ([this+0x18]) hash array; -1 when absent. Raising the
 *   capacity therefore needs a clamp to the current object's bone
 *   count, or the hash array is read out of bounds.
 * - Identity reset 0x8120c576(this): if [this+0x18] && [this+0x1c],
 *   writes bone-count identity matrices (64 B each) into [this+0x1c]
 *   (skeleton-sized), then clears [this+0x18]. Same latent overflow
 *   with an oversized clip current; clamped to the original capacity.
 * - Per-bone update 0x8120ba2a et al: skip when record+0x24<0 or
 *   record+0x26<0; else write matrix at matrices + index*64 (index =
 *   +0x28 when >=0 else +0x24). Extra clip bones absent from the
 *   skeleton keep +0x24=-1 and are skipped, exactly like missing
 *   physics bones. The matrix buffer stays skeleton-sized (correct).
 * - BlendTmoInstance vptr 0x813deb38 (vtable in eboot: dtor
 *   0x8105b079, update 0x8105b305, identity 0x8120c577, joint map
 *   0x8105b869). BlendConstruct 0x8105b0d0(this, boneCount, maxBlend,
 *   buf) calls Init(this, boneCount, buf) for the base records, then
 *   carves (maxBlend-1) slot record buffers of boneCount*44 from buf
 *   (or its own block at [this+0x44]); [this+0x48]=maxBlend u16,
 *   [this+0x4a]=current blend count u16, [this+0x50]=slot ptr array.
 * - SetTmoBlend 0x8105b60c(this, list): count=[list+0x110], entries
 *   list[i]; clip 0 via SetTmo (base), clips >=1 written into
 *   [this+0x50][i-1], no slot capacity check.
 * - Blend joint map 0x8105b868: base via SetJointMap, slots>=1 loop
 *   i<[this+0xc], lookup only when i<clip bones else +0x24=-1.
 * - Dtor 0x8120c19a frees [this+4] when nonzero. Guest debug alloc
 *   0x812278d2(align, size, file, tag, line@[sp]), free 0x81227a16.
 *   Assert 0x81229a80 is a no-op stub, so capacity asserts never stop
 *   the overflow.
 *
 * Strategy: on SetTmo/SetTmd/SetTmoBlend entry, if need > actual
 * record capacity, guest-alloc a bigger record buffer (32-byte prefix:
 * magic/cap/owner/checksum/orig_cap, records at +32), copy the old
 * records, init the tail (+0x24=-1, +0x26=index like Init, +0x28=-1),
 * point the instance (and every blend slot) at it, set [this+4]=base
 * so the dtor frees it, and raise [this+0xc] to need so SetJointMap
 * maps every clip bone by hash. orig_cap (capacity before the first
 * grow) bounds the identity-matrix clamp. SetJointMap is clamped to
 * the current object's bone count (tail marked -1, capacity restored).
 * Alloc failure is never silent: `joint-grow: ALLOC FAILED` + counter,
 * instance left untouched (the original overflow then happens, as
 * before v159; check the log). RECOMP_SENRAN_JOINT_GROW_OFF=1 disables
 * all of it for bisection (stock behaviour, overflow included).
 *
 * Insertion (hand-inserted into the generated recomp parts, same
 * pattern as dojo/practice hooks; pack.toml HOOKS alone does not
 * insert):
 * - game_part10.c fn_8120c4c6 / fn_8120c42e entry:
 *     recomp_hook_senran_settmo_grow(c);
 * - game_part10.c fn_8120c618 entry:
 *     if (recomp_hook_senran_jointmap_clamp(c)) return;
 * - game_part10.c fn_8120c576 entry:
 *     if (recomp_hook_senran_identity_clamp(c)) return;
 * - game_part1.c fn_8105b60c entry:
 *     recomp_hook_senran_settmoblend_grow(c);
 * - game_part1.c fn_8105b868 entry:
 *     if (recomp_hook_senran_blend_jointmap_grow(c)) return;
 */
void fn_812278d2(Cpu *c);   /* guest debug aligned alloc */
void fn_81227a16(Cpu *c);   /* guest debug free */
void fn_8120c618(Cpu *c);   /* TmoInstance::SetJointMap */
void fn_8105b868(Cpu *c);   /* BlendTmoInstance joint map */
void fn_81052ec6(Cpu *c);   /* getChunkData(fileId, sizeOut) */
void fn_810526fc(Cpu *c);   /* loadChunk(fileId) */
void fn_81078b6c(Cpu *c);   /* CActionCtrl::SetScript(id) original */
void fn_81134db8(Cpu *c);   /* anim size calc */
void fn_81134df4(Cpu *c);   /* anim parser(src,dst,alloc) */
void fn_8113519c(Cpu *c);   /* attack size calc */
void fn_8113520c(Cpu *c);   /* attack parser(src,dst,alloc) */
void fn_810d5b10(Cpu *c);   /* ai size calc */
void fn_810d5b48(Cpu *c);   /* ai parser(100,src,dst,0,[sp]=alloc) */
void fn_8105766c(Cpu *c);   /* pool free(2,ptr,file,tag,line@[sp]) */
void fn_81054a3c(Cpu *c);   /* RLE decompressed size(raw) -> [raw] */
void fn_81054a88(Cpu *c);   /* RLE decompress(raw,dst) */
void fn_81057820(Cpu *c);   /* lender capacity(lender,type) */
void fn_8105256e(Cpu *c);   /* CAT arena size/place(file,raw) */
void fn_810575e6(Cpu *c);   /* pool alloc(type,align,size,file,tag,line) */

#define SENRAN_GROW_MAGIC 0x47524f57u /* 'GROW' */
#define SENRAN_GROW_PREFIX 32u
#define SENRAN_GROW_MAX_NEED 8192
#define SENRAN_GROW_PRECAP 512
#define SENRAN_BLEND_VPTR 0x813deb38u
#define SENRAN_PLAIN_VPTR 0x813deb30u   /* v165: plain TmoInstance (phone log) */
static unsigned senran_grow_count;
static unsigned senran_grow_fail_count;
static unsigned senran_grow_clamp_count;
static unsigned senran_grow_init_count;
static unsigned senran_grow_diag_count;
static unsigned senran_pregrow_skipped_count;
/* v161 selective pre-grow: only Kurumi/pl19 skeleton caps whose clip
 * bone count exceeds the skeleton (costume 245->453/455, face
 * 82->165, hair 126->150). Weapon 13->29 and Miyabi 141->179 are
 * covered by on-demand grow at SetTmo; stock caps (136/141/152/208
 * in the v160 log) must stay stock or the pool/cache exhausts. */
static int senran_pregrow_cap(int cap) {
	return cap == 245 || cap == 82 || cap == 126;
}
static void senran_grow_flush(void) { fflush(stderr); }
static _Thread_local int senran_jointmap_guard;

static int senran_grow_off(void) {
	static int off = -1;
	if (off < 0) {
		const char *e = getenv("RECOMP_SENRAN_JOINT_GROW_OFF");
		off = e && *e && *e != '0';
		if (off)
			fprintf(stderr, "    joint-grow: OFF "
			        "(RECOMP_SENRAN_JOINT_GROW_OFF, stock overflow behaviour)\n");
	}
	return off;
}
static void senran_grow_armed(const char *what, int need, int cap) {
	static unsigned armed;
	if (__atomic_exchange_n(&armed, 1u, __ATOMIC_RELAXED)) return;
	fprintf(stderr, "    joint-grow: armed v166 (%s need=%d cap=%d; "
	        "CAT-arena-deploy(lender-fail pool-or-malloc base, unlink compaction) + plain-vptr hair-register + getter/transform guards + selective pre-grow512 (245/82/126 only, Kurumi skeleton cap455 stays 455) + on-demand SetTmd/SetTmo/SetTmoBlend + joint-map/identity clamp + script-raw-deploy/reload/donor-construct/part-guard + cross-part hair-drive + ptr-guard-per-site/tail-unmap)\n",
	        what, need, cap); senran_grow_flush();
}
/* v164 ptr-guard: guest heap/pool/lender/malloc/stack pointers in
 * every phone log live in [0x08000000,0x40000000); descriptor
 * garbage is offset-like (0x20, 0x1e70) or float-like (0x3f800000).
 * Never dereference a pointer outside the range. Host test
 * overrides the range for its mock arena (same macros raw-deploy
 * already used, now defined early). */
#ifndef SENRAN_RAW_PTR_MIN
#define SENRAN_RAW_PTR_MIN 0x08000000u
#define SENRAN_RAW_PTR_MAX 0x38000000u /* observed heap top ~0x28d00000; float-like 0x3f800000 out */
#endif
static int senran_ptr_ok(uint32_t p) {
	/* heap/pool/lender/malloc/stack, or eboot static data/BSS
	 * (update/DLC/base objects may live there; script table is
	 * 0x8190c010). Offset-like and float-like garbage stays out. */
	return !(p & 3u) &&
	       ((p >= SENRAN_RAW_PTR_MIN && p < SENRAN_RAW_PTR_MAX) ||
	        (p >= 0x81000000u && p < 0x82000000u));
}
static int senran_code_ptr_ok(uint32_t p) {
	p &= ~1u;   /* Thumb bit */
	return p >= 0x80000000u && p < 0x90000000u;
}
static unsigned senran_ptr_refused_count;
/* v165: per-site log cap -- one noisy site (v164 hair-register x24)
 * must not eat the whole budget and hide later sites. */
static struct { const char *what; unsigned n; } senran_ptr_sites[32];
static void senran_ptr_refused(const char *what, uint32_t a, uint32_t b) {
	__atomic_add_fetch(&senran_ptr_refused_count, 1u, __ATOMIC_RELAXED);
	unsigned site_n = 0;
	for (int i = 0; i < 32; i++) {
		if (!senran_ptr_sites[i].what) senran_ptr_sites[i].what = what;
		if (senran_ptr_sites[i].what == what) {
			site_n = __atomic_add_fetch(&senran_ptr_sites[i].n, 1u,
			                            __ATOMIC_RELAXED);
			break;
		}
	}
	if (site_n && site_n <= 8) {
		fprintf(stderr, "    joint-grow: ptr-guard REFUSED %s "
		        "a=%#x b=%#x #%u (garbage descriptor, no deref)\n",
		        what, a, b, site_n);
		senran_grow_flush();
	}
}
static int senran_tmo_vptr_ok(uint32_t v) {
	return v == 0 || v == SENRAN_PLAIN_VPTR || v == SENRAN_BLEND_VPTR;
}
static int senran_obj_bones(uint32_t obj) {
	if (!senran_ptr_ok(obj)) return 0;
	const uint32_t data = RD32(obj + 8u);
	if (!senran_ptr_ok(data)) return 0;
	const uint32_t hdr = RD32(data + 4u);
	if (!senran_ptr_ok(hdr)) return 0;
	const int bones = (int16_t)RD16(hdr + 2u);
	return bones > 0 && bones <= SENRAN_GROW_MAX_NEED ? bones : 0;
}
/* Prefix at buf-32: magic, cap, owner, checksum, orig_cap. */
static int senran_buf_prefix(uint32_t owner, uint32_t buf,
                             int *cap_out, int *orig_out) {
	if (!senran_ptr_ok(buf) || buf < SENRAN_GROW_PREFIX) return 0;
	const uint32_t p = buf - SENRAN_GROW_PREFIX;
	if (!senran_ptr_ok(p)) return 0;
	if (RD32(p) != SENRAN_GROW_MAGIC || RD32(p + 8u) != owner) return 0;
	if (RD32(p + 12u) != (SENRAN_GROW_MAGIC ^ RD32(p + 4u) ^ owner ^
	                      RD32(p + 16u)))
		return 0;
	if ((int)RD32(p + 4u) <= 0 ||
	    (int)RD32(p + 4u) > SENRAN_GROW_MAX_NEED)
		return 0;
	if (cap_out) *cap_out = (int)RD32(p + 4u);
	if (orig_out) *orig_out = (int)RD32(p + 16u);
	return 1;
}
static int senran_buf_cap(uint32_t owner, uint32_t buf, int fallback) {
	int cap;
	return senran_buf_prefix(owner, buf, &cap, NULL) ? cap : fallback;
}
static uint32_t senran_guest_alloc_align(Cpu *c, uint32_t align,
                                         uint32_t size) {
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	uint64_t vsaved[32]; memcpy(vsaved, c->vfp.d, sizeof vsaved);
	c->r[13] -= 16u; WR32(c->r[13], 0x57cu);      /* line arg at [sp] */
	c->r[0] = align; c->r[1] = size;
	c->r[2] = 0x813b2e60u;                          /* Tmo.cpp */
	c->r[3] = 0x813b2e54u;                          /* "Construct" tag */
	c->r[14] = 0x8120c30eu;                         /* return addr like Init */
	fn_812278d2(c);
	const uint32_t p = c->r[0];
	memcpy(c->r, saved, sizeof saved);
	memcpy(c->vfp.d, vsaved, sizeof vsaved);
	return p;
}
static uint32_t senran_guest_alloc(Cpu *c, uint32_t size) {
	return senran_guest_alloc_align(c, 16u, size);
}
static void senran_guest_free(Cpu *c, uint32_t p) {
	if (!p) return;
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	c->r[0] = p; c->r[14] = 0x8120c1a6u;
	fn_81227a16(c);
	memcpy(c->r, saved, sizeof saved);
}
/* Grow one record buffer to need records. owner identifies the prefix;
 * copy_cap = records valid in the old buffer; orig_cap = capacity
 * before the first grow (identity clamp bound). Returns the new
 * records ptr, or 0 on alloc failure (caller leaves everything
 * untouched and the original overflow happens -- logged, never
 * silent). */
static uint32_t senran_grow_buf(Cpu *c, uint32_t owner, uint32_t buf,
                                int copy_cap, int need, int orig_cap,
                                const char *what) {
	const uint32_t base = senran_guest_alloc(
		c, SENRAN_GROW_PREFIX + (uint32_t)need * 44u);
	if (!base) {
		fprintf(stderr, "    joint-grow: ALLOC FAILED #%u %s owner=%#x "
		        "need=%d (instance untouched, original overflow follows)\n",
		        __atomic_add_fetch(&senran_grow_fail_count, 1u,
		                           __ATOMIC_RELAXED),
		        what, owner, need);
		return 0;
	}
	const uint32_t rec = base + SENRAN_GROW_PREFIX;
	WR32(base, SENRAN_GROW_MAGIC); WR32(base + 4u, (uint32_t)need);
	WR32(base + 8u, owner);
	WR32(base + 12u, SENRAN_GROW_MAGIC ^ (uint32_t)need ^ owner ^
	     (uint32_t)orig_cap);
	WR32(base + 16u, (uint32_t)orig_cap);
	WR32(base + 20u, 0); WR32(base + 24u, 0); WR32(base + 28u, 0);
	if (buf && copy_cap > 0)
		memcpy(G(rec), G(buf), (size_t)copy_cap * 44u);
	for (int i = copy_cap; i < need; i++) {
		const uint32_t r = rec + (uint32_t)i * 44u;
		memset(G(r), 0, 44u);
		WR16(r + 0x24u, 0xffffu); WR16(r + 0x26u, (uint16_t)i);
		WR16(r + 0x28u, 0xffffu);
	}
	fprintf(stderr,
	        "    joint-grow #%u: %s owner=%#x records %d->%d buf %#x->%#x\n",
	        __atomic_add_fetch(&senran_grow_count, 1u, __ATOMIC_RELAXED),
	        what, owner, copy_cap, need, buf, rec);
	return rec;
}
/* If self is a BlendTmoInstance, grow every slot buffer to need too:
 * a direct SetTmo on the blend base must not leave slots smaller than
 * the raised capacity (SetTmoBlend and the blend joint map both write
 * up to capacity). fallback_cap is the capacity field before this
 * grow, i.e. the BlendConstruct boneCount for slots with no prefix. */
static void senran_grow_blend_slots(Cpu *c, uint32_t self, int need,
                                    int fallback_cap, int orig_cap) {
	if (!senran_ptr_ok(self) || RD32(self) != SENRAN_BLEND_VPTR) return;
	const int max_blend = RD16(self + 0x48u);
	const uint32_t slots = RD32(self + 0x50u);
	if (!senran_ptr_ok(slots) || max_blend <= 1) return;
	if (max_blend > 16) {
		fprintf(stderr, "    joint-grow: blend header invalid owner=%#x "
		        "maxBlend=%d slots=%#x need=%d (slots not grown)\n",
		        self, max_blend, slots, need);
		return;
	}
	for (int i = 1; i < max_blend; i++) {
		const uint32_t buf = RD32(slots + (uint32_t)(i - 1) * 4u);
		if (!senran_ptr_ok(buf)) {
			senran_ptr_refused("blend-slot buf", self, buf);
			continue;
		}
		const int actual = senran_buf_cap(self, buf, fallback_cap);
		if (need <= actual) continue;
		const uint32_t rec = senran_grow_buf(c, self, buf,
		                                     actual < need ? actual : need,
		                                     need, orig_cap, "blend-slot");
		if (rec) WR32(slots + (uint32_t)(i - 1) * 4u, rec);
		/* old slot memory is inside the BlendConstruct block: never
		 * freed; grown slot allocs leak on blend destruction
		 * (bounded: <=15 slots/instance; free in a fn_8105b078 dtor
		 * hook if mission-reload leak shows in the RAM log). */
	}
}
/* Normal instance (also blend base): [this+4]=owned, [this+8]=records,
 * [this+0xc]=capacity. */
static void senran_grow_instance(Cpu *c, uint32_t self, int need,
                                 const char *what) {
	if (!senran_ptr_ok(self) || need <= 0) return;
	const int cap_field = (int32_t)RD32(self + 0xcu);
	senran_grow_armed(what, need, cap_field);
	if (need > SENRAN_GROW_MAX_NEED) {
		fprintf(stderr, "    joint-grow: REFUSED %s owner=%#x need=%d "
		        "cap=%d (implausible clip, original behaviour)\n",
		        what, self, need, cap_field);
		return;
	}
	const uint32_t buf = RD32(self + 8u);
	int prefix_cap = 0, prefix_orig = 0;
	const int has_prefix = senran_buf_prefix(self, buf, &prefix_cap,
	                                         &prefix_orig);
	const int actual = has_prefix ? prefix_cap : cap_field;
	const int orig_cap = has_prefix ? prefix_orig : cap_field;
	if (need <= actual) {
		if (need > cap_field) WR32(self + 0xcu, (uint32_t)need);
		/* v160: a pre-grown blend base (cap=512, orig=skeleton)
		 * must not leave slots skeleton-sized: blend joint-map
		 * loops to cap_field. Stock cap==orig: slots already
		 * cap-sized, grow_blend_slots is a no-op (no 152->152
		 * realloc like v159). */
		senran_grow_blend_slots(c, self,
		                        need > cap_field ? need : cap_field,
		                        orig_cap, orig_cap);
		return;
	}
	const uint32_t rec = senran_grow_buf(c, self, buf,
	                                     actual < need ? actual : need,
	                                     need, orig_cap, what);
	if (!rec) return;
	const uint32_t owned = RD32(self + 4u);
	WR32(self + 8u, rec);
	WR32(self + 4u, rec - SENRAN_GROW_PREFIX);  /* dtor frees [this+4] */
	if (need > cap_field) WR32(self + 0xcu, (uint32_t)need);
	if (owned && owned != rec - SENRAN_GROW_PREFIX)
		senran_guest_free(c, owned);  /* old owned/grown alloc;
		                               * lender buf itself is kept
		                               * (owned==0 or stale-owned) */
	senran_grow_blend_slots(c, self, need > cap_field ? need : cap_field,
	                        orig_cap, orig_cap);
}
/* v164 tail-unmap: records at/after the clip bone count keep the
 * Init identity +0x24=i and uninitialised curve pointers when
 * cap > need (Kurumi hair cap455/need150). Per-bone update skips
 * +0x24<0 only, so mark the tail unmapped at SetTmo entry, before
 * any update can run ahead of the joint-map clamp. +0x26 is left
 * alone: a later larger clip must not inherit a -1 physics gate.
 * Transplant append overwrites its slots (+0x24/+0x26) as before. */
static void senran_tail_unmap(uint32_t self, int need) {
	if (!senran_ptr_ok(self) || need < 0) return;
	const uint32_t buf = RD32(self + 8u);
	if (!senran_ptr_ok(buf)) return;
	const int cap = senran_buf_cap(self, buf,
	                               (int32_t)RD32(self + 0xcu));
	if (cap <= need || cap > SENRAN_GROW_MAX_NEED) return;
	for (int i = need; i < cap; i++)
		WR16(buf + (uint32_t)i * 44u + 0x24u, 0xffffu);
	if (RD32(self) == SENRAN_BLEND_VPTR) {
		const int max_blend = RD16(self + 0x48u);
		const uint32_t slots = RD32(self + 0x50u);
		if (!senran_ptr_ok(slots) || max_blend <= 1 ||
		    max_blend > 16)
			return;
		for (int s = 1; s < max_blend; s++) {
			const uint32_t sb =
				RD32(slots + (uint32_t)(s - 1) * 4u);
			if (!senran_ptr_ok(sb)) continue;
			const int scap = senran_buf_cap(self, sb, cap);
			if (scap <= need || scap > SENRAN_GROW_MAX_NEED)
				continue;
			for (int i = need; i < scap; i++)
				WR16(sb + (uint32_t)i * 44u + 0x24u,
				     0xffffu);
		}
	}
}
/* ---- v163+ cross-part hair drive (Kurumi v0.4 act, isolated copy) ----
 * Battle hair is a separate part (hr19, skeleton 126) driven by host
 * -name physics; Kurumi hair verts are weighted to Kurumi HairBone/
 * BangsBone names, whose curves live in the BODY clip (453/455
 * bones) and are joint=-1 in the costume skeleton, so battle hair
 * is rigid. Spec (v04-model Route A): copy ONLY the HairBone/
 * BangsBone record fields (+0..+0x20, curve data) from the paired
 * body instance's records into the hair instance's records for the
 * same hashes, preserving the hair joint map (+0x24 = hair skeleton
 * index), clearing the physics gate (+0x26 = record index, never
 * -1), +0x28=-1. The Bip001/Head chain is NEVER copied (hair part
 * is head-attached; copying the chain would double-transform).
 * Host-name chain in the hair part stays physics/bind.
 * Pairing: body instance = clip 453/455 containing >=50 Kurumi
 * hair hashes; hair instance = orig cap 126 or clip 150 containing
 * >=30. Pairs are formed in registration order (parts setup order
 * per character) and reused by instance pointer; every transplant
 * is logged (bounded) so a mispairing is visible in Upload log.
 * Transplant runs after SetJointMap (records + joint map final)
 * on either instance of the pair, base + blend slots (per-slot
 * clip objects captured at SetTmoBlend). If the hair clip has no
 * slot for a hair hash (battle clip without hair bones), the
 * record is appended in the grown tail using the skeleton index
 * captured from an earlier hair joint map; with no captured map
 * it is refused and logged, never guessed. Cutscene _hr clips
 * already carry the same curves; copying the body record (per
 * -frame keys) over the _hr slot is equivalent-or-finer.
 * Unproven on phone: whether the hair instance update time
 * advances in battle, and blend slot clip order. Kill switch
 * RECOMP_SENRAN_HAIR_DRIVE_OFF. */
static const uint32_t senran_kurumi_hair_hashes[90] = {
	0x42a085cfu, 0xc2b2e534u, 0xb5b5d5a2u, 0x2bd14001u, 0xdba9d475u,
	0x5cd67097u, 0xc5df212du, 0xb2d811bbu, 0xacaee4e3u, 0x22670c2au,
	0x55603cbcu, 0x791d7dbu, 0x32ca7140u, 0x7096e74du, 0xe99fb6f7u,
	0x9e988661u, 0x21a184d2u, 0x45cd41d6u, 0x4c7b0dfdu, 0x2cbc8418u,
	0x5bbbb48eu, 0xdcc4106cu, 0x1e8ae69au, 0x698dd60cu, 0xf08487b6u,
	0xabc320fau, 0x0fc13c2cu, 0x77fb2354u, 0xeef272eeu, 0x3b7c3d6bu,
	0x99f54278u, 0x94a5fe9u, 0x7e4d6f7fu, 0x8783b720u, 0x80ee7339u,
	0x10516ea8u, 0x19e72283u, 0x67565e3eu, 0x51cb705du, 0x6ee01215u,
	0x26cc40cbu, 0xbfc51171u, 0xf7e943afu, 0xc8c221e7u, 0x56a6b444u,
	0x278bcc21u, 0x62ba9e35u, 0x15bdaea3u, 0x8cb4ff19u, 0xfbb3cf8fu,
	0x65d75a2cu, 0x12d06abau, 0x8bd93b00u, 0xfcde0b96u, 0x6c611607u,
	0x1b662691u, 0x7ba1af74u, 0xca69fe2u, 0x95afce58u, 0xe2a8feceu,
	0x7ccc6b6du, 0xbcb5bfbu, 0x92c20a41u, 0xe5c53ad7u, 0x757a2746u,
	0x27d17d0au, 0x34e039b3u, 0x43e70925u, 0xdaee589fu, 0xade96809u,
	0x338dfdaau, 0x448acd3cu, 0xbe829d9bu, 0xc985ad0du, 0x57e138aeu,
	0x20e60838u, 0xb9ef5982u, 0xcee86914u, 0x5e577485u, 0x29504413u,
	0x4997cdf6u, 0x3e90fd60u, 0xa799acdau, 0xd09e9c4cu, 0x4efa09efu,
	0x39fd3979u, 0xa0f468c3u, 0xd7f35855u, 0x474c45c4u, 0x304b7552u
};
#define SENRAN_HAIR_PAIRS 8
#define SENRAN_HAIR_BLEND_MAX 16
static struct {
	uint32_t body_self, hair_self;
	uint32_t body_obj, hair_obj;
	uint32_t body_blend[SENRAN_HAIR_BLEND_MAX];
	uint32_t hair_blend[SENRAN_HAIR_BLEND_MAX];
	int body_blend_n, hair_blend_n;
	int16_t skel_idx[90];   /* hair skeleton index per hair hash, -1 unknown */
	int skel_known;
	int hair_mapped;  /* hair joint map ran at least once */
} senran_hair_pairs[SENRAN_HAIR_PAIRS];
static unsigned senran_hair_drive_count, senran_hair_refused_count;
static int senran_hair_drive_off(void) {
	static int off = -1;
	if (off < 0) {
		const char *e = getenv("RECOMP_SENRAN_HAIR_DRIVE_OFF");
		off = e && *e && *e != '0';
		if (off)
			fprintf(stderr, "    joint-grow: hair-drive OFF "
			        "(RECOMP_SENRAN_HAIR_DRIVE_OFF)\n");
	}
	return off;
}
static int senran_hair_hash_idx(uint32_t h) {
	for (int i = 0; i < 90; i++)
		if (senran_kurumi_hair_hashes[i] == h) return i;
	return -1;
}
static uint32_t senran_obj_hashes(uint32_t obj) {
	if (!senran_ptr_ok(obj)) return 0;
	const uint32_t data = RD32(obj + 8u);
	if (!senran_ptr_ok(data)) return 0;
	const uint32_t hashes = RD32(data + 0x18u);
	return senran_ptr_ok(hashes) ? hashes : 0;
}
static int senran_obj_hair_count(uint32_t obj) {
	const int bones = senran_obj_bones(obj);
	const uint32_t hashes = senran_obj_hashes(obj);
	if (!hashes || bones <= 0 || bones > 8192) return 0;
	int n = 0;
	for (int i = 0; i < bones; i++)
		if (senran_hair_hash_idx(RD32(hashes + (uint32_t)i * 4u)) >= 0)
			n++;
	return n;
}
static int senran_orig_cap(uint32_t self) {
	if (!senran_ptr_ok(self)) return 0;
	int cap = 0, orig = 0;
	if (senran_buf_prefix(self, RD32(self + 8u), &cap, &orig) && orig > 0)
		return orig;
	return (int32_t)RD32(self + 0xcu);
}
/* kind: 1 body, 2 hair, 0 other */
static int senran_hair_kind(uint32_t self, uint32_t obj) { (void)self;
	const int bones = senran_obj_bones(obj);
	if (bones == 453 || bones == 455)
		return senran_obj_hair_count(obj) >= 50 ? 1 : 0;
	if (bones == 150)
		return senran_obj_hair_count(obj) >= 30 ? 2 : 0;
	return 0;
}
static int senran_hair_pair_for(uint32_t self, int kind, int create) {
	for (int i = 0; i < SENRAN_HAIR_PAIRS; i++) {
		if (kind == 1 && senran_hair_pairs[i].body_self == self)
			return i;
		if (kind == 2 && senran_hair_pairs[i].hair_self == self)
			return i;
	}
	if (!create) return -1;
	/* first pair missing this side, else first empty pair */
	for (int i = 0; i < SENRAN_HAIR_PAIRS; i++) {
		uint32_t *slot = kind == 1 ? &senran_hair_pairs[i].body_self
		                           : &senran_hair_pairs[i].hair_self;
		if (!*slot) {
			*slot = self;
			if (!senran_hair_pairs[i].skel_known)
				for (int k = 0; k < 90; k++)
					senran_hair_pairs[i].skel_idx[k] = -1;
			return i;
		}
	}
	return -1;
}
static void senran_hair_register(uint32_t self, uint32_t obj,
                                 const uint32_t *blend, int blend_n) {
	if (senran_hair_drive_off() || !senran_ptr_ok(self) ||
	    !senran_ptr_ok(obj))
		return;
	/* stale/reused instance: vptr must be plain or BlendTmo */
	if (!senran_tmo_vptr_ok(RD32(self))) {
		senran_ptr_refused("hair-register vptr", self, RD32(self));
		return;
	}
	int kind = senran_hair_kind(self, obj);
	if (!kind && senran_orig_cap(self) == 126) {
		for (int i = 0; i < SENRAN_HAIR_PAIRS; i++)
			if (senran_hair_pairs[i].body_self &&
			    !senran_hair_pairs[i].hair_self) { kind = 2; break; }
	}
	if (!kind) return;
	const int pi = senran_hair_pair_for(self, kind, 1);
	if (pi < 0) {
		if (__atomic_add_fetch(&senran_hair_refused_count, 1u,
		                       __ATOMIC_RELAXED) <= 8)
			fprintf(stderr, "    joint-grow: hair-drive REFUSED "
			        "pair table full self=%#x kind=%d\n", self, kind);
		return;
	}
	if (kind == 1) {
		senran_hair_pairs[pi].body_obj = obj;
		if (blend) {
			senran_hair_pairs[pi].body_blend_n =
				blend_n > SENRAN_HAIR_BLEND_MAX
					? SENRAN_HAIR_BLEND_MAX : blend_n;
			for (int i = 0; i < senran_hair_pairs[pi].body_blend_n; i++)
				senran_hair_pairs[pi].body_blend[i] = blend[i];
		}
	} else {
		senran_hair_pairs[pi].hair_obj = obj;
		if (blend) {
			senran_hair_pairs[pi].hair_blend_n =
				blend_n > SENRAN_HAIR_BLEND_MAX
					? SENRAN_HAIR_BLEND_MAX : blend_n;
			for (int i = 0; i < senran_hair_pairs[pi].hair_blend_n; i++)
				senran_hair_pairs[pi].hair_blend[i] = blend[i];
		}
	}
	{ static unsigned reg_log;
	  if (senran_hair_pairs[pi].body_self &&
	      senran_hair_pairs[pi].hair_self &&
	      __atomic_add_fetch(&reg_log, 1u, __ATOMIC_RELAXED) <= 24) {
		fprintf(stderr, "    joint-grow: hair-drive pair=%d "
		        "body=%#x hair=%#x body_obj=%#x hair_obj=%#x "
		        "body_cap=%d hair_cap=%d\n", pi,
		        senran_hair_pairs[pi].body_self,
		        senran_hair_pairs[pi].hair_self,
		        senran_hair_pairs[pi].body_obj,
		        senran_hair_pairs[pi].hair_obj,
		        (int32_t)RD32(senran_hair_pairs[pi].body_self + 0xcu),
		        (int32_t)RD32(senran_hair_pairs[pi].hair_self + 0xcu));
		senran_grow_flush();
	  } }
}
/* Copy hair records body->hair for one record buffer pair.
 * Returns copied count; refused counted via *refused. */
static int senran_hair_copy_records(int pi, uint32_t body_rec,
                                    uint32_t body_obj, int body_cap,
                                    uint32_t hair_rec,
                                    uint32_t hair_obj, int hair_cap,
                                    int *refused, int *appended) {
	const int bb = senran_obj_bones(body_obj);
	const int hb = senran_obj_bones(hair_obj);
	const uint32_t bh = senran_obj_hashes(body_obj);
	const uint32_t hh = senran_obj_hashes(hair_obj);
	if (!senran_ptr_ok(body_rec) || !senran_ptr_ok(hair_rec) ||
	    !bh || !hh || bb <= 0 || hb < 0 ||
	    body_cap <= 0 || body_cap > SENRAN_GROW_MAX_NEED ||
	    hair_cap <= 0 || hair_cap > SENRAN_GROW_MAX_NEED) {
		senran_ptr_refused("hair-copy ptr/cap", body_rec, hair_rec);
		(*refused)++;
		return 0;
	}
	int copied = 0;
	int append_at = hb;
	for (int i = 0; i < bb; i++) {
		const uint32_t h = RD32(bh + (uint32_t)i * 4u);
		const int hi = senran_hair_hash_idx(h);
		if (hi < 0) continue;
		int slot = -1;
		for (int j = 0; j < hb; j++)
			if (RD32(hh + (uint32_t)j * 4u) == h) { slot = j; break; }
		int16_t skel = -1;
		if (slot >= 0) {
			skel = (int16_t)RD16(hair_rec + (uint32_t)slot * 44u + 0x24u);
			if (skel >= 0 && senran_hair_pairs[pi].skel_idx[hi] < 0) {
				senran_hair_pairs[pi].skel_idx[hi] = skel;
				senran_hair_pairs[pi].skel_known = 1;
			}
		} else if (senran_hair_pairs[pi].skel_known &&
		           senran_hair_pairs[pi].skel_idx[hi] >= 0 &&
		           append_at < hair_cap) {
			slot = append_at++;
			skel = senran_hair_pairs[pi].skel_idx[hi];
			(*appended)++;
		} else {
			(*refused)++;
			continue;
		}
		if (skel < 0) { (*refused)++; continue; }  /* not in hair skeleton */
		/* v164: never read/write past actual record capacity
		 * (hair clip 150 into cap126, body clip past its cap) */
		if (i >= body_cap || slot >= hair_cap) {
			(*refused)++; continue;
		}
		/* blend slot before blend joint map: +0x24 is still the
		 * Init identity index; only copy when it already equals
		 * the captured skeleton index for this hash */
		if (senran_hair_pairs[pi].skel_known &&
		    senran_hair_pairs[pi].skel_idx[hi] >= 0 &&
		    skel != senran_hair_pairs[pi].skel_idx[hi]) {
			(*refused)++; continue;
		}
		memcpy(G(hair_rec + (uint32_t)slot * 44u),
		       G(body_rec + (uint32_t)i * 44u), 0x24u);
		WR16(hair_rec + (uint32_t)slot * 44u + 0x24u, (uint16_t)skel);
		WR16(hair_rec + (uint32_t)slot * 44u + 0x26u, (uint16_t)slot);
		WR16(hair_rec + (uint32_t)slot * 44u + 0x28u, 0xffffu);
		copied++;
	}
	return copied;
}
/* v164: a pair whose instance/object pointers no longer validate
 * (freed/reused instance, garbage descriptor) is cleared so a
 * later spawn re-registers, instead of dereferencing stale. */
static void senran_hair_pair_clear(int pi, const char *why) {
	fprintf(stderr, "    joint-grow: hair-drive REFUSED pair=%d "
	        "body=%#x hair=%#x (%s, pair cleared)\n", pi,
	        senran_hair_pairs[pi].body_self,
	        senran_hair_pairs[pi].hair_self, why);
	senran_grow_flush();
	memset(&senran_hair_pairs[pi], 0, sizeof senran_hair_pairs[pi]);
	for (int k = 0; k < 90; k++)
		senran_hair_pairs[pi].skel_idx[k] = -1;
}
static int senran_hair_instance_ok(uint32_t self) {
	if (!senran_ptr_ok(self)) return 0;
	if (!senran_tmo_vptr_ok(RD32(self))) return 0;
	const int cap = (int32_t)RD32(self + 0xcu);
	if (cap <= 0 || cap > SENRAN_GROW_MAX_NEED) return 0;
	return senran_ptr_ok(RD32(self + 8u));
}
static void senran_hair_transplant(uint32_t self) {
	if (senran_hair_drive_off() || !senran_ptr_ok(self)) return;
	int pi = senran_hair_pair_for(self, 1, 0);
	if (pi < 0) pi = senran_hair_pair_for(self, 2, 0);
	if (pi < 0) return;
	const uint32_t body = senran_hair_pairs[pi].body_self;
	const uint32_t hair = senran_hair_pairs[pi].hair_self;
	if (!body || !hair) return;
	if (!senran_hair_instance_ok(body) ||
	    !senran_hair_instance_ok(hair)) {
		senran_hair_pair_clear(pi, "stale/garbage instance");
		return;
	}
	if (self == hair) senran_hair_pairs[pi].hair_mapped = 1;
	/* before the hair joint map runs, hair record +0x24 is the
	 * Init identity index, not the skeleton index: copying then
	 * would capture wrong skeleton indices. Hair joint map
	 * transplant (right after) is the first valid copy. */
	if (!senran_hair_pairs[pi].hair_mapped) return;
	const uint32_t body_cur = RD32(body + 0x18u);
	const uint32_t hair_cur = RD32(hair + 0x18u);
	const uint32_t body_obj = senran_ptr_ok(body_cur)
		? body_cur : senran_hair_pairs[pi].body_obj;
	const uint32_t hair_obj = senran_ptr_ok(hair_cur)
		? hair_cur : senran_hair_pairs[pi].hair_obj;
	if (!senran_ptr_ok(body_obj) || !senran_ptr_ok(hair_obj) ||
	    !senran_obj_hashes(body_obj) ||
	    !senran_obj_hashes(hair_obj)) {
		senran_hair_pair_clear(pi, "garbage clip object/hash array");
		return;
	}
	/* current objects must still be the Kurumi pattern (instance
	 * reuse for another character must not transplant stale) */
	if (senran_hair_kind(body, body_obj) != 1)
		return;
	int refused = 0, appended = 0;
	const int body_cap = senran_buf_cap(
		body, RD32(body + 8u), (int32_t)RD32(body + 0xcu));
	const int hair_cap = senran_buf_cap(
		hair, RD32(hair + 8u), (int32_t)RD32(hair + 0xcu));
	int copied = senran_hair_copy_records(
		pi, RD32(body + 8u), body_obj, body_cap,
		RD32(hair + 8u), hair_obj, hair_cap, &refused, &appended);
	/* blend slots: slot i-1 holds blend clip i records */
	const int bn = senran_hair_pairs[pi].body_blend_n;
	const int hn = senran_hair_pairs[pi].hair_blend_n;
	const int slots_n = bn < hn ? bn : hn;
	if (slots_n > 1 && slots_n <= SENRAN_HAIR_BLEND_MAX &&
	    RD32(body) == SENRAN_BLEND_VPTR &&
	    RD32(hair) == SENRAN_BLEND_VPTR &&
	    RD16(body + 0x48u) >= slots_n &&
	    RD16(hair + 0x48u) >= slots_n) {
		const uint32_t bslots = RD32(body + 0x50u);
		const uint32_t hslots = RD32(hair + 0x50u);
		if (senran_ptr_ok(bslots) && senran_ptr_ok(hslots))
			for (int i = 1; i < slots_n; i++) {
				const uint32_t brec = RD32(bslots + (uint32_t)(i - 1) * 4u);
				const uint32_t hrec = RD32(hslots + (uint32_t)(i - 1) * 4u);
				const int bcap = senran_buf_cap(body, brec, body_cap);
				const int hcap = senran_buf_cap(hair, hrec, hair_cap);
				copied += senran_hair_copy_records(
					pi, brec, senran_hair_pairs[pi].body_blend[i],
					bcap, hrec,
					senran_hair_pairs[pi].hair_blend[i],
					hcap, &refused, &appended);
			}
		else
			senran_ptr_refused("hair blend slots", bslots, hslots);
	}
	if (copied || refused) {
		const unsigned n = __atomic_add_fetch(
			&senran_hair_drive_count, 1u, __ATOMIC_RELAXED);
		if (n <= 24 || refused)
			fprintf(stderr, "    joint-grow: hair-drive #%u pair=%d "
			        "body=%#x hair=%#x copied=%d appended=%d "
			        "refused=%d (HairBone/Bangs only, no chain)\n",
			        n, pi, body, hair, copied, appended, refused);
		senran_grow_flush();
	}
}
/* v164: joint-map list is an object; original fn_8120c618 calls
 * virtual [list] vtable+0xac find(hash) per record. A garbage
 * descriptor list must never reach that blx. */
static int senran_jointmap_list_ok(uint32_t list) {
	if (!senran_ptr_ok(list)) return 0;
	const uint32_t vtbl = RD32(list);
	if (!senran_ptr_ok(vtbl) && !senran_code_ptr_ok(vtbl))
		return 0;
	return senran_code_ptr_ok(RD32(vtbl + 0xacu));
}
static void senran_unmap_all(uint32_t self, int cap) {
	const uint32_t rec = RD32(self + 8u);
	if (!senran_ptr_ok(rec) || cap <= 0 ||
	    cap > SENRAN_GROW_MAX_NEED)
		return;
	for (int i = 0; i < cap; i++)
		WR16(rec + (uint32_t)i * 44u + 0x24u, 0xffffu);
}
void recomp_hook_senran_settmo_grow(Cpu *c) { /* fn_8120c4c6 / fn_8120c42e */
	if (senran_grow_off()) return;
	if (!senran_ptr_ok(c->r[0])) {
		senran_ptr_refused("settmo owner", c->r[0], c->r[1]);
		return;
	}
	const int need = senran_obj_bones(c->r[1]);
	const int cap = (int32_t)RD32(c->r[0] + 0xcu);
	if ((need >= 100 || cap >= 100) &&
	    __atomic_add_fetch(&senran_grow_diag_count, 1u, __ATOMIC_RELAXED) <= 240) {
		fprintf(stderr, "    joint-grow diag settmo owner=%#x obj=%#x need=%d cap=%d ra=%#x\n",
		        c->r[0], c->r[1], need, cap, c->r[14]);
		senran_grow_flush();
	}
	senran_grow_instance(c, c->r[0], need, "settmo");
	if (need > 0) senran_tail_unmap(c->r[0], need);
	senran_hair_register(c->r[0], c->r[1], NULL, 0);
}
int recomp_hook_senran_jointmap_clamp(Cpu *c) { /* fn_8120c618, 1=skip */
	if (senran_grow_off() || senran_jointmap_guard) return 0;
	const uint32_t self = c->r[0];
	if (!senran_ptr_ok(self)) {
		senran_ptr_refused("jointmap owner", self, c->r[1]);
		return 1;   /* skip original: it would deref garbage */
	}
	const int cap = (int32_t)RD32(self + 0xcu);
	if (cap <= 0 || cap > SENRAN_GROW_MAX_NEED ||
	    !senran_ptr_ok(RD32(self + 8u))) {
		senran_ptr_refused("jointmap cap/rec", self,
		                   RD32(self + 8u));
		return 1;
	}
	if (!senran_jointmap_list_ok(c->r[1])) {
		senran_ptr_refused("jointmap list", self, c->r[1]);
		senran_unmap_all(self, cap);
		return 1;
	}
	const uint32_t cur_obj = RD32(self + 0x18u);
	const int bones = senran_obj_hashes(cur_obj)
		? senran_obj_bones(cur_obj) : 0;
	if (bones > 0 && cap <= bones) {
		{ int pi = senran_hair_pair_for(self, 1, 0);
		  if (pi < 0) pi = senran_hair_pair_for(self, 2, 0);
		  if (pi < 0 || !senran_hair_pairs[pi].body_self ||
		      !senran_hair_pairs[pi].hair_self) return 0; }
		uint32_t saved2[16]; memcpy(saved2, c->r, sizeof saved2);
		senran_jointmap_guard = 1;
		c->r[14] = 0x8105b892u;
		fn_8120c618(c);
		senran_jointmap_guard = 0;
		memcpy(c->r, saved2, sizeof saved2);
		senran_hair_transplant(self);
		return 1;
	}
	const uint32_t rec = RD32(self + 8u);
	if (bones <= 0) {
		/* No current object: the original would read the hash array
		 * through a null/small object. Mark everything unmapped. */
		senran_unmap_all(self, cap);
		if (__atomic_add_fetch(&senran_grow_clamp_count, 1u,
		                       __ATOMIC_RELAXED) <= 16)
			fprintf(stderr, "    joint-grow: jointmap clamp owner=%#x "
			        "cap=%d current bones=%d (all unmapped)\n",
			        self, cap, bones);
		return 1;
	}
	/* Hash array has only `bones` entries; map those, mark the rest
	 * unmapped, restore capacity for the per-bone update. */
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	WR32(self + 0xcu, (uint32_t)bones);
	senran_jointmap_guard = 1;
	c->r[14] = 0x8105b892u;
	fn_8120c618(c);
	senran_jointmap_guard = 0;
	memcpy(c->r, saved, sizeof saved);
	WR32(self + 0xcu, (uint32_t)cap);
	for (int i = bones; i < cap; i++)
		WR16(rec + (uint32_t)i * 44u + 0x24u, 0xffffu);
	if (__atomic_add_fetch(&senran_grow_clamp_count, 1u,
	                       __ATOMIC_RELAXED) <= 16)
		fprintf(stderr, "    joint-grow: jointmap clamp owner=%#x "
		        "cap=%d current bones=%d tail unmapped\n",
		        self, cap, bones);
	senran_hair_transplant(self);
	return 1;
}
int recomp_hook_senran_identity_clamp(Cpu *c) { /* fn_8120c576, 1=skip */
	if (senran_grow_off()) return 0;
	const uint32_t self = c->r[0];
	if (!senran_ptr_ok(self)) return 1;
	const uint32_t obj = RD32(self + 0x18u);
	const uint32_t mat = RD32(self + 0x1cu);
	if (!obj || !mat) return 0;   /* original no-ops */
	if (!senran_ptr_ok(mat)) {
		senran_ptr_refused("identity matrices", self, mat);
		WR32(self + 0x18u, 0);
		return 1;
	}
	const int bones = senran_obj_bones(obj);
	const int cap_field = (int32_t)RD32(self + 0xcu);
	int prefix_cap = 0, orig_cap = cap_field;
	if (senran_buf_prefix(self, RD32(self + 8u), &prefix_cap, &orig_cap)
	    && orig_cap <= 0)
		orig_cap = cap_field;
	if (orig_cap <= 0 || orig_cap > SENRAN_GROW_MAX_NEED) {
		senran_ptr_refused("identity cap", self,
		                   (uint32_t)orig_cap);
		WR32(self + 0x18u, 0);
		return 1;
	}
	if (bones <= orig_cap) return 0;   /* original in bounds */
	/* Replicate the original clamped to the skeleton-sized matrix
	 * buffer: identity matrices, then clear the current object. */
	for (int i = 0; i < orig_cap; i++) {
		const uint32_t m = mat + (uint32_t)i * 64u;
		memset(G(m), 0, 64u);
		WR32(m, 0x3f800000u); WR32(m + 20u, 0x3f800000u);
		WR32(m + 40u, 0x3f800000u); WR32(m + 60u, 0x3f800000u);
	}
	WR32(self + 0x18u, 0);
	fprintf(stderr, "    joint-grow: identity clamp owner=%#x bones=%d "
	        "matrices=%d (skeleton-sized buffer)\n",
	        self, bones, orig_cap);
	return 1;
}
void recomp_hook_senran_settmoblend_grow(Cpu *c) { /* fn_8105b60c */
	if (senran_grow_off()) return;
	const uint32_t self = c->r[0], list = c->r[1];
	if (!senran_ptr_ok(self) || !senran_ptr_ok(list)) {
		senran_ptr_refused("settmoblend owner/list", self, list);
		return;
	}
	const int count = (int32_t)RD32(list + 0x110u);
	if (count <= 0) return;
	if (count > 16)
		fprintf(stderr, "    joint-grow: blend list count=%d owner=%#x "
		        "(>16, scanning first 16 for grow need)\n", count, self);
	int need = 0;
	for (int i = 0; i < count && i < 16; i++) {
		const int b = senran_obj_bones(RD32(list + (uint32_t)i * 4u));
		if (b > need) need = b;
	}
	/* Grow base records and EVERY slot to need, including count==1
	 * (a raised base capacity must never leave slots smaller). The
	 * internal SetTmo for clip 0 then finds capacity already enough. */
	if ((need >= 100 || (int32_t)RD32(self + 0xcu) >= 100) &&
	    __atomic_add_fetch(&senran_grow_diag_count, 1u, __ATOMIC_RELAXED) <= 240) {
		fprintf(stderr, "    joint-grow diag settmoblend owner=%#x list=%#x count=%d need=%d cap=%d maxBlend=%d ra=%#x\n",
		        self, list, count, need, (int32_t)RD32(self + 0xcu),
		        RD16(self + 0x48u), c->r[14]);
		senran_grow_flush();
	}
	senran_grow_instance(c, self, need, "blend-base");
	if (need > 0) senran_tail_unmap(self, need);
	{ uint32_t blend[SENRAN_HAIR_BLEND_MAX]; int bn = 0;
	  for (int i = 0; i < count && i < SENRAN_HAIR_BLEND_MAX; i++)
		blend[bn++] = RD32(list + (uint32_t)i * 4u);
	  if (bn) senran_hair_register(self, blend[0], blend, bn); }
}
int recomp_hook_senran_blend_jointmap_grow(Cpu *c) { /* fn_8105b868 */
	if (senran_grow_off()) return 0;
	/* If capacity was raised without the slots (alloc failure at
	 * SetTmo time, or a path that bypassed the blend grow), slots may
	 * be smaller than capacity; grow them before the original loop
	 * writes record+0x24 up to capacity. */
	const uint32_t self = c->r[0];
	if (!senran_ptr_ok(self)) {
		senran_ptr_refused("blend-jointmap owner", self, c->r[1]);
		return 1;
	}
	const int cap = (int32_t)RD32(self + 0xcu);
	const int count = RD16(self + 0x4au);
	if (cap <= 0 || cap > SENRAN_GROW_MAX_NEED || count > 16 ||
	    !senran_ptr_ok(RD32(self + 8u))) {
		senran_ptr_refused("blend-jointmap cap/rec", self,
		                   RD32(self + 8u));
		return 1;
	}
	if (!senran_jointmap_list_ok(c->r[1])) {
		senran_ptr_refused("blend-jointmap list", self, c->r[1]);
		senran_unmap_all(self, cap);
		return 1;
	}
	/* paired Kurumi instance: run original blend joint map
	 * (base + slots), then hair-drive transplant into the now
	 * -mapped slot records */
	{ int pi = senran_hair_pair_for(self, 1, 0);
	  if (pi < 0) pi = senran_hair_pair_for(self, 2, 0);
	  if (pi >= 0 && senran_hair_pairs[pi].body_self &&
	      senran_hair_pairs[pi].hair_self) {
		int orig_cap2 = cap, prefix_cap2 = 0;
		if (senran_buf_prefix(self, RD32(self + 8u),
		                      &prefix_cap2, &orig_cap2) &&
		    cap > orig_cap2)
			senran_grow_blend_slots(c, self, cap, orig_cap2,
			                        orig_cap2);
		uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
		c->r[14] = 0x8105b892u;
		fn_8105b868(c);
		memcpy(c->r, saved, sizeof saved);
		senran_hair_transplant(self);
		return 1;
	  } }
	const uint32_t slots = RD32(self + 0x50u);
	if (count > 1 && !senran_ptr_ok(slots)) {
		senran_ptr_refused("blend-jointmap slots", self, slots);
		return 1;
	}
	if (!slots || count <= 1 || cap <= 0) return 0;
	int orig_cap = cap, prefix_cap = 0;
	const int has_prefix = senran_buf_prefix(self, RD32(self + 8u),
	                                         &prefix_cap, &orig_cap);
	/* v160: stock slots are cap-sized; v159 realloc'd them anyway
	 * (152->152 in the v159 phone log) because actual size was
	 * unknown. Only grow when cap was raised past the construct
	 * bone count (orig_cap) or a slot prefix proves undersized. */
	if (!has_prefix || cap <= orig_cap) return 0;
	senran_grow_blend_slots(c, self, cap, orig_cap, orig_cap);
	return 0;   /* original runs */
}

/* v160 Init pre-grow: replace TmoInstance::Init with a 512-record
 * allocation (orig_cap = requested skeleton cap). The supplied
 * lender buf is left unused for records (BlendConstruct still carves
 * slots from it by boneCount; slots are grown to cap on first
 * SetTmoBlend/blend-jointmap). Tail records are unmapped
 * (+0x24=-1) so update loops skip them; joint-map clamp maps only
 * current-object bones. Alloc failure: log + run original Init. */
int recomp_hook_senran_tmo_init_pregrow(Cpu *c) { /* fn_8120c2e2 */
	if (senran_grow_off()) return 0;
	const uint32_t self = c->r[0];
	const int cap = (int32_t)c->r[1];
	const uint32_t buf = c->r[2];
	if (!self || !senran_pregrow_cap(cap)) {
		if (self && cap >= 13 && cap <= SENRAN_GROW_PRECAP)
			__atomic_add_fetch(&senran_pregrow_skipped_count, 1u,
			                   __ATOMIC_RELAXED);
		return 0;   /* stock Init, unchanged */
	}
	{ static int pregrow_off = -1;
	  if (pregrow_off < 0) pregrow_off = getenv("RECOMP_SENRAN_PREGROW512_OFF") != NULL;
	  if (pregrow_off) return 0; }
	const uint32_t base = senran_guest_alloc(
		c, SENRAN_GROW_PREFIX + SENRAN_GROW_PRECAP * 44u);
	if (!base) {
		fprintf(stderr, "    joint-grow: INIT PREGROW ALLOC FAILED owner=%#x cap=%d buf=%#x ra=%#x (original Init follows)\n",
		        self, cap, buf, c->r[14]);
		senran_grow_flush();
		return 0;
	}
	const uint32_t rec = base + SENRAN_GROW_PREFIX;
	WR32(base, SENRAN_GROW_MAGIC); WR32(base + 4u, SENRAN_GROW_PRECAP);
	WR32(base + 8u, self);
	WR32(base + 12u, SENRAN_GROW_MAGIC ^ SENRAN_GROW_PRECAP ^ self ^
	     (uint32_t)cap);
	WR32(base + 16u, (uint32_t)cap);
	WR32(base + 20u, 0); WR32(base + 24u, 0); WR32(base + 28u, 0);
	memset(G(rec), 0, SENRAN_GROW_PRECAP * 44u);
	for (int i = 0; i < SENRAN_GROW_PRECAP; i++) {
		const uint32_t r = rec + (uint32_t)i * 44u;
		WR16(r + 0x24u, i < cap ? (uint16_t)i : 0xffffu);
		WR16(r + 0x26u, (uint16_t)i);
		WR16(r + 0x28u, 0xffffu);
	}
	WR32(self + 4u, base);          /* dtor frees [this+4] */
	WR32(self + 8u, rec);
	WR32(self + 0xcu, SENRAN_GROW_PRECAP);
	const unsigned n = __atomic_add_fetch(&senran_grow_init_count, 1u,
	                                      __ATOMIC_RELAXED);
	if (cap >= 60 || n <= 32) {
		fprintf(stderr, "    joint-grow init-pregrow #%u owner=%#x orig_cap=%d cap=%d lender_buf=%#x rec=%#x ra=%#x\n",
		        n, self, cap, SENRAN_GROW_PRECAP, buf, rec, c->r[14]);
		senran_grow_flush();
	}
	return 1;   /* skip original Init */
}
void recomp_hook_senran_blend_construct_diag(Cpu *c) { /* fn_8105b0d0 */
	if (senran_grow_off()) return;
	static int pregrow_off = -1;
	if (pregrow_off < 0) pregrow_off = getenv("RECOMP_SENRAN_PREGROW512_OFF") != NULL;
	const int bone = (int32_t)c->r[1];
	if (bone >= 60) {
		fprintf(stderr, "    joint-grow diag blend-construct owner=%#x boneCount=%d maxBlend=%d buf=%#x ra=%#x\n",
		        c->r[0], bone, (int32_t)c->r[2], c->r[3], c->r[14]);
		senran_grow_flush();
	}
	/* v161 selective: construct-owned block sized for 512 only for
	 * Kurumi caps 245/82/126. v160 raised EVERY boneCount to 512
	 * (219 instances) and exhausted the guest pool/cache before
	 * SetScript; stock boneCount/buf now pass through unchanged. */
	if (!pregrow_off && senran_pregrow_cap(bone)) {
		c->r[1] = SENRAN_GROW_PRECAP;
		c->r[3] = 0;
	}
}
void recomp_hook_senran_createparts_diag(Cpu *c) { /* fn_8101b40a */
	if (senran_grow_off()) return;
	static unsigned calls;
	const uint32_t self = c->r[0];
	fprintf(stderr, "    joint-grow diag createparts #%u this=%#x type=%u param=%u id=%u ra=%#x\n",
	        __atomic_add_fetch(&calls, 1u, __ATOMIC_RELAXED), self,
	        self ? RD32(self + 0x1cu) : 0,
	        self ? RD32(self + 0x628u) : 0,
	        self ? RD32(self + 0x1f80u) : 0, c->r[14]);
	senran_grow_flush();
}
static int senran_script_guard_off(void) {
	static int off = -1;
	if (off < 0) off = getenv("RECOMP_SENRAN_SCRIPT_GUARD_OFF") != NULL;
	return off;
}
/* ---- v161 SetScript preflight + fallback (attack-header fix) ----
 * Slot table 0x8190c010, 57 slots stride 0x1c: +0 anim data alloc,
 * +4 attack data alloc, +8 ai data alloc, +0xc anim obj (0x14f0),
 * +0x10 attack obj (base+0x14f0, 0x64 header), +0x14 ai obj
 * (base+0x1554, 0x33c0), +0x18 cache flag (= anim obj).
 * Original SetScript fn_81078b6c (verified in recomp game_part2):
 * id 0/1 anim file 0x127d only (parser RA 0x81078c1d, re-parsed
 * every call); id 2..36 anim 0x127c+id, attack 0x129f+id,
 * ai 0x12c2+id; id >=37 (zako) anim 0x12c3+id, attack 0x12d7+id,
 * ai 0x12eb+id (parser RAs anim 0x81078ce7, attack 0x81078d1f,
 * ai 0x81078d5b). Cache hit (id>=2, [slot+0x18]!=0) returns at
 * once: no re-parse, no param copy. After a fresh parse it copies
 * param tables: enemy file 0x18d8+id -> 0x8191ab70+(id-2)*0x500
 * size 0x500 (sb=id-2==0x36: extra 0x18 bytes src+0x500 ->
 * 0x8192be70); player only sb<=0x22: file 0x18b5+id ->
 * 0x8190c64c+sb*0x68c size 0x68c, then overlay the first 0x30
 * bytes of the enemy row from the player row. getChunkData
 * fn_81052ec6(file, sizeOut) is null-sizeOut safe (cbz check;
 * the anim/attack/ai calls pass 0), chunk entry stride 0x90,
 * +0x10 flags bit2 loaded, +0x18 data, +0x1c size.
 * attack.bin format (size-calc fn_8113519c / parser fn_8113520c,
 * cursor-advance memcpy wrapper fn_811354d0): u32 header 0x67,
 * then 10 groups {u32 count, count entries of 0xc8 bytes}, then
 * a tail whose entry count is at cur+12. The v160/v161-first
 * validator walked from src, treating 103 as a group count and
 * rejecting every valid attack file (Free Battle: movement/dash/
 * jump worked, Square delivered, no attack/damage, ai count 0).
 * anim header is 0x68/397/counts at +8/+0xc/+0x10.
 * Fallback (src genuinely missing/invalid, or alloc failure in
 * the original): donor clone of another parsed script (shared
 * read-only) or parser-built empty script, PLUS the param-table
 * copies the original would have done. Fallback is never a cache
 * lock: the tracked fallback obj is checked on every SetScript;
 * a changed slot clears stale state without touching the slot, a
 * changed donor zeroes our clone, and once the real srcs load the
 * clone/empty is replaced by a real parse (empty allocs retired,
 * freed at script-clear, never double-freed; donor allocs are
 * never freed by us). Script-clear fn_8107890e frees slot
 * +8/+0/+4/+0x18 (pool free fn_8105766c) for all 57 slots and
 * zeroes the slot/param tables; our clear guard zeroes tracked
 * fallback slots first so the original never pool-frees a donor
 * clone or our debug-alloc empty script. */
#ifndef SENRAN_SCRIPT_TABLE
#define SENRAN_SCRIPT_TABLE 0x8190c010u
#define SENRAN_CHUNK_COUNT_ADDR 0x81826b60u
#define SENRAN_CHUNK_BASE_ADDR 0x81827068u
#endif
#ifndef SENRAN_CHUNK_GLOBAL
#define SENRAN_CHUNK_GLOBAL 0x81826b60u
#endif
#ifndef SENRAN_RAW_PTR_MIN
#define SENRAN_RAW_PTR_MIN 0x08000000u
#define SENRAN_RAW_PTR_MAX 0x38000000u
#endif
#ifndef SENRAN_PARAM_ENEMY
#define SENRAN_PARAM_ENEMY 0x8191ab70u
#define SENRAN_PARAM_PLAYER 0x8190c64cu
#define SENRAN_PARAM_EXTRA 0x8192be70u
#endif
#define SENRAN_SCRIPT_SLOTS 57
static int8_t senran_script_fallback[SENRAN_SCRIPT_SLOTS]; /* 0 none, 1 donor, 2 empty */
static int8_t senran_script_donor[SENRAN_SCRIPT_SLOTS];
static uint32_t senran_script_fallback_obj[SENRAN_SCRIPT_SLOTS];
static int8_t senran_script_params_done[SENRAN_SCRIPT_SLOTS]; /* 1 enemy, 2 player */
static uint32_t senran_script_empty_allocs[SENRAN_SCRIPT_SLOTS][7];
static uint32_t senran_script_retired[256];
static unsigned senran_script_retired_n;
static _Thread_local int senran_setscript_guard;
static uint32_t senran_script_slot(int id) {
	return SENRAN_SCRIPT_TABLE + (uint32_t)id * 0x1cu;
}
static uint32_t senran_call_guest_ra(Cpu *c, void (*fn)(Cpu *),
                                     uint32_t r0, uint32_t r1, uint32_t r2,
                                     uint32_t r3, uint32_t stack_arg,
                                     uint32_t ra) {
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	uint64_t vsaved[32]; memcpy(vsaved, c->vfp.d, sizeof vsaved);
	c->r[13] -= 16u; WR32(c->r[13], stack_arg);
	c->r[0] = r0; c->r[1] = r1; c->r[2] = r2; c->r[3] = r3;
	c->r[14] = ra;
	fn(c);
	const uint32_t ret = c->r[0];
	memcpy(c->r, saved, sizeof saved);
	memcpy(c->vfp.d, vsaved, sizeof vsaved);
	return ret;
}
static uint32_t senran_call_guest(Cpu *c, void (*fn)(Cpu *),
                                  uint32_t r0, uint32_t r1, uint32_t r2,
                                  uint32_t r3, uint32_t stack_arg) {
	return senran_call_guest_ra(c, fn, r0, r1, r2, r3, stack_arg,
	                            0x81078ce7u);
}
static void senran_script_files(int id, uint32_t *anim, uint32_t *atk,
                                uint32_t *ai) {
	if (id < 2) { *anim = 0x127du; *atk = 0; *ai = 0; }
	else if (id <= 36) {
		*anim = 0x127cu + (uint32_t)id;
		*atk = 0x129fu + (uint32_t)id;
		*ai = 0x12c2u + (uint32_t)id;
	} else {
		*anim = 0x12c3u + (uint32_t)id;
		*atk = 0x12d7u + (uint32_t)id;
		*ai = 0x12ebu + (uint32_t)id;
	}
}
/* v163 sized validators: raw-deploy must never read past the
 * resident raw buffer, so every header walk is bounded by the
 * chunk size (exact log sizes anim 148352 / attack 80256 /
 * ai 75456 / param 1280+1728). The unsized wrappers keep the
 * v161/v162 behaviour for already-deployed srcs. */
static int senran_anim_src_ok_n(uint32_t src, uint32_t size) {
	return src && size >= 0x14u && RD32(src) == 104u &&
	       RD32(src + 4u) == 397u &&
	       RD32(src + 8u) <= 4096u && RD32(src + 0xcu) <= 4096u &&
	       RD32(src + 0x10u) <= 4096u;
}
static int senran_anim_src_ok(uint32_t src) {
	/* v161/v162 parse-guard behaviour unchanged (no 104 check);
	 * only the raw-deploy gate requires the full header. */
	return src && RD32(src + 4u) == 397u &&
	       RD32(src + 8u) <= 4096u && RD32(src + 0xcu) <= 4096u &&
	       RD32(src + 0x10u) <= 4096u;
}
static int senran_attack_src_ok_n(uint32_t src, uint32_t size) {
	if (!src || size < 4u + 10u * 4u + 16u || RD32(src) != 0x67u)
		return 0;
	uint32_t cur = 4u;   /* skip u32 header 0x67 */
	for (int g = 0; g < 10; g++) {
		if (cur + 4u > size) return 0;
		const uint32_t cnt = RD32(src + cur);
		if (cnt > 4096u) return 0;
		cur += 4u + cnt * 0xc8u;   /* count + entries of 10*0x14 */
		if (cur > size) return 0;
	}
	if (cur + 16u > size) return 0;
	return RD32(src + cur + 12u) <= 4096u;   /* tail entry count */
}
static int senran_attack_src_ok(uint32_t src) {
	/* v161/v162 validator preserved exactly: skip header word,
	 * walk 10 groups + tail (header 0x67 checked only by the
	 * sized raw-deploy gate). */
	if (!src) return 0;
	uint32_t cur = src + 4u;
	for (int g = 0; g < 10; g++) {
		if (cur - src > 0x400000u) return 0;
		const uint32_t cnt = RD32(cur);
		if (cnt > 4096u) return 0;
		cur += 4u + cnt * 0xc8u;
	}
	if (cur - src > 0x400000u - 16u) return 0;
	return RD32(cur + 12u) <= 4096u;
}
static int senran_ai_src_ok_n(uint32_t src, uint32_t size) {
	return src && size >= 0x33b8u && RD32(src + 0x33b4u) <= 8192u;
}
static int senran_ai_src_ok(uint32_t src) {
	return senran_ai_src_ok_n(src, 0x400000u);
}
enum senran_raw_kind {
	SENRAN_RAW_ANIM = 0, SENRAN_RAW_ATTACK, SENRAN_RAW_AI,
	SENRAN_RAW_PARAM_ENEMY, SENRAN_RAW_PARAM_PLAYER
};
static int senran_raw_kind_ok(int kind, uint32_t src, uint32_t size) {
	switch (kind) {
	case SENRAN_RAW_ANIM: return senran_anim_src_ok_n(src, size);
	case SENRAN_RAW_ATTACK: return senran_attack_src_ok_n(src, size);
	case SENRAN_RAW_AI: return senran_ai_src_ok_n(src, size);
	case SENRAN_RAW_PARAM_ENEMY: return src && size >= 0x500u;
	case SENRAN_RAW_PARAM_PLAYER: return src && size >= 0x68cu;
	default: return 0;
	}
}
static void senran_script_trace_chunk(Cpu *c, int id, const char *what,
                                      uint32_t file, uint32_t src) {
	const uint32_t base = RD32(SENRAN_CHUNK_BASE_ADDR);
	const uint32_t count = RD32(SENRAN_CHUNK_COUNT_ADDR);
	uint32_t entry = 0, flags = 0, data = 0, size = 0;
	if (base && file < count) {
		entry = base + file * 0x90u;
		flags = RD32(entry + 0x10u); data = RD32(entry + 0x18u);
		size = RD32(entry + 0x1cu);
	}
	fprintf(stderr, "    joint-grow diag script-src id=%d %s file=%#x src=%#x "
	        "entry=%#x flags=%#x loaded=%d data=%#x size=%u lender=%d srcfile=%#x raw=%#x rawsize=%u offset=%#x type5c=%d decompress5e=%d alt=%#x words=%#x,%#x,%#x,%#x,%#x "
	        "pregrow=%u skipped=%u ra=%#x\n",
	        id, what, file, src, entry, flags, !!(flags & 4u), data, size,
	        entry ? (int32_t)RD32(entry + 8u) : -999,
	        entry ? RD32(entry + 0x14u) : 0,
	        entry ? RD32(entry + 0x14u) : 0,
	        entry ? RD32(entry + 4u) : 0,
	        entry ? RD32(entry + 0xcu) : 0,
	        entry ? (int)(int16_t)RD16(entry + 0x5cu) : -999,
	        entry ? (int)(int16_t)RD16(entry + 0x5eu) : -999,
	        entry ? RD32(entry + 0x70u) : 0,
	        src ? RD32(src) : 0, src ? RD32(src + 4u) : 0,
	        src ? RD32(src + 8u) : 0, src ? RD32(src + 0xcu) : 0,
	        src ? RD32(src + 0x10u) : 0, senran_grow_init_count,
	        senran_pregrow_skipped_count, c->r[14]);
	senran_grow_flush();
	/* act-size provenance: large resident chunk entries (Kurumi
	 * pl19_act.cat 15,562,944 B vs stock 4,615,680) at failure. */
	if (!src && base && count <= 8192u) {
		int shown = 0;
		for (uint32_t i = 0; i < count && shown < 8; i++) {
			const uint32_t e = base + i * 0x90u;
			if (RD32(e + 0x1cu) >= 0x800000u) {
				fprintf(stderr, "    joint-grow diag chunk-large file=%#x "
				        "flags=%#x loaded=%d data=%#x size=%u\n",
				        i, RD32(e + 0x10u), !!(RD32(e + 0x10u) & 4u),
				        RD32(e + 0x18u), RD32(e + 0x1cu));
				shown++;
			}
		}
		if (shown) senran_grow_flush();
	}
}
static int senran_script_slot_valid(int id) {
	const uint32_t s = senran_script_slot(id);
	if (!RD32(s + 0x18u) || !RD32(s + 0xcu) || !RD32(s)) return 0;
	if (id >= 2 && (!RD32(s + 4u) || !RD32(s + 8u) ||
	                !RD32(s + 0x10u) || !RD32(s + 0x14u)))
		return 0;
	return 1;
}
/* v162 chunk reload: loadChunk fn_810526fc early-outs while
 * flags bit2 is set and sets bit2 even when its data alloc
 * failed (data=0, size stored), so getChunkData returns 0
 * forever (reopen id21). Force one reload per file per
 * script-clear cycle: clear bit2, call loadChunk, re-check.
 * Attempts reset in the clear guard so a second Mulai /
 * exit-re-enter retries after eviction. */
static uint8_t senran_chunk_reload_tried[8192];
static uint32_t senran_chunk_entry(uint32_t file) {
	const uint32_t base = RD32(SENRAN_CHUNK_BASE_ADDR);
	const uint32_t count = RD32(SENRAN_CHUNK_COUNT_ADDR);
	if (!base || file >= count || count > 8192u) return 0;
	return base + file * 0x90u;
}
static uint32_t senran_chunk_get(Cpu *c, uint32_t file) {
	return senran_call_guest(c, fn_81052ec6, file, 0, 0, 0, 0);
}
static uint32_t senran_chunk_reload(Cpu *c, int id, const char *what,
                                    uint32_t file) {
	uint32_t src = senran_chunk_get(c, file);
	if (src) return src;
	if (file >= 8192u || senran_chunk_reload_tried[file]) return 0;
	senran_chunk_reload_tried[file] = 1;
	const uint32_t entry = senran_chunk_entry(file);
	const uint32_t flags0 = entry ? RD32(entry + 0x10u) : 0;
	const uint32_t data0 = entry ? RD32(entry + 0x18u) : 0;
	const uint32_t size0 = entry ? RD32(entry + 0x1cu) : 0;
	const int32_t lender = entry ? (int32_t)RD32(entry + 8u) : -999;
	const uint32_t srcfile = entry ? RD32(entry + 0x14u) : 0;
	if (entry) WR32(entry + 0x10u, flags0 & ~4u);
	senran_call_guest_ra(c, fn_810526fc, file, 0, 0, 0, 0, 0x81052e31u);
	src = senran_chunk_get(c, file);
	const uint32_t flags1 = entry ? RD32(entry + 0x10u) : 0;
	const uint32_t data1 = entry ? RD32(entry + 0x18u) : 0;
	const uint32_t size1 = entry ? RD32(entry + 0x1cu) : 0;
	fprintf(stderr, "    joint-grow script-reload id=%d %s file=%#x "
	        "entry=%#x flags=%#x->%#x data=%#x->%#x size=%u->%u lender=%d "
	        "srcfile=%#x src=%#x %s\n",
	        id, what, file, entry, flags0, flags1, data0, data1,
	        size0, size1, lender, srcfile, src,
	        src ? "OK" : "STILL-MISSING");
	senran_grow_flush();
	return src;
}

/* ---- v163 raw-deploy ----
 * Chunk entry (stride 0x90, loadChunk fn_810526fc / lender
 * placement fn_81050972 / compaction fn_81052c22 verified):
 * +0 file id, +4 raw size, +8 lender id (-1 = pool), +0xc lender
 * offset, +0x10 flags (bit2 loaded, bit5 compaction-moved),
 * +0x14 raw source ptr, +0x18 deployed data ptr, +0x1c deployed
 * size, +0x5c s16 plain-copy type, +0x5e s16 RLE-compressed,
 * +0x60/+0x64 cursors, +0x68/+0x6c alt sizes, +0x70/+0x74 alt
 * data, +0x78/+0x7c lender list links. Placement for type0 is
 * lender_base+offset (base at global+0x28c+lender*4, capacity
 * fn_81057820(lender,0)); over capacity it returns 0 and
 * loadChunk still stores size + loaded, so data stays 0 while
 * the raw buffer at +0x14 is resident and valid (v162 log id21
 * lender=1). Raw-deploy copies that buffer (RLE-decompressing
 * via fn_81054a3c/fn_81054a88 when +0x5e != 0) into a guest
 * alloc and installs it at +0x18; the original SetScript and
 * param memcpy then read it through getChunkData unchanged.
 * Ownership is tracked per file and released at script-clear:
 * undeploy + free once. If compaction moved +0x18 to a lender
 * pointer meanwhile, the entry is left alone and only our
 * superseded alloc is freed (never the lender pointer). */
#define SENRAN_RAW_DEPLOY_MAX 64
static struct {
	uint32_t file, ptr, size, raw;
	int id, kind;
} senran_raw_deploy[SENRAN_RAW_DEPLOY_MAX];
static unsigned senran_raw_deploy_n;
static unsigned senran_raw_deploy_count;
static int senran_raw_deploy_off(void) {
	static int off = -1;
	if (off < 0) off = getenv("RECOMP_SENRAN_RAW_DEPLOY_OFF") != NULL;
	return off;
}
static int senran_raw_deploy_find(uint32_t file) {
	for (unsigned i = 0; i < senran_raw_deploy_n; i++)
		if (senran_raw_deploy[i].file == file) return (int)i;
	return -1;
}
static uint32_t senran_chunk_raw_deploy(Cpu *c, int id, const char *what,
                                        int kind, uint32_t file) {
	if (senran_raw_deploy_off()) return 0;
	const uint32_t entry = senran_chunk_entry(file);
	if (!entry) return 0;
	const int tracked = senran_raw_deploy_find(file);
	if (tracked >= 0) {
		const uint32_t ptr = senran_raw_deploy[tracked].ptr;
		const uint32_t data = RD32(entry + 0x18u);
		if (data == ptr &&
		    senran_raw_kind_ok(kind, ptr, senran_raw_deploy[tracked].size))
			return ptr;   /* duplicate cast: shared copy */
		if (data && data != ptr &&
		    senran_raw_kind_ok(kind, data, RD32(entry + 0x1cu))) {
			/* Compaction moved the deployed data into the
			 * lender; keep tracking our alloc for clear-time
			 * free, serve the lender pointer. */
			fprintf(stderr, "    joint-grow script-raw-deploy "
			        "compaction-moved id=%d %s file=%#x ours=%#x "
			        "entry-data=%#x (serving lender copy)\n",
			        id, what, file, ptr, data);
			senran_grow_flush();
			return data;
		}
		/* Tracked copy no longer installed/valid: free it and
		 * fall through to a fresh deploy. */
		fprintf(stderr, "    joint-grow script-raw-deploy stale "
		        "id=%d %s file=%#x ours=%#x entry-data=%#x "
		        "(freeing stale copy, redeploy)\n",
		        id, what, file, ptr, data);
		senran_grow_flush();
		senran_guest_free(c, ptr);
		senran_raw_deploy[tracked] =
			senran_raw_deploy[--senran_raw_deploy_n];
		if (RD32(entry + 0x18u) == ptr) {
			WR32(entry + 0x18u, 0);
			WR32(entry + 0x10u, RD32(entry + 0x10u) & ~4u);
		}
	}
	const uint32_t raw = RD32(entry + 0x14u);
	if (!raw) return 0;   /* no resident raw buffer: donor/empty path */
	if (raw < SENRAN_RAW_PTR_MIN || raw >= SENRAN_RAW_PTR_MAX) {
		fprintf(stderr, "    joint-grow script-raw-deploy REFUSED "
		        "id=%d %s file=%#x raw=%#x (outside guest heap/pool "
		        "range, not dereferenced)\n", id, what, file, raw);
		senran_grow_flush();
		return 0;
	}
	const uint32_t raw_size = RD32(entry + 4u);
	const int32_t lender = (int32_t)RD32(entry + 8u);
	const uint32_t offset = RD32(entry + 0xcu);
	const uint32_t flags = RD32(entry + 0x10u);
	const uint32_t data0 = RD32(entry + 0x18u);
	uint32_t size = RD32(entry + 0x1cu);
	const int type5c = (int16_t)RD16(entry + 0x5cu);
	const int decomp5e = (int16_t)RD16(entry + 0x5eu);
	uint32_t lender_base = 0, lender_cap = 0;
	if (lender >= 0 && lender <= 0x4e) {
		lender_base = RD32(SENRAN_CHUNK_GLOBAL + 0x28cu +
		                   (uint32_t)lender * 4u);
		lender_cap = senran_call_guest(c, fn_81057820,
		                               (uint32_t)lender, 0, 0, 0, 0);
	}
	fprintf(stderr, "    joint-grow script-raw-deploy diag id=%d %s "
	        "file=%#x entry=%#x flags=%#x data=%#x size=%u raw=%#x "
	        "rawsize=%u lender=%d offset=%#x lender-base=%#x "
	        "lender-cap=%u placement=%#x placement-end=%#x "
	        "type5c=%d decompress5e=%d alt=%#x words=%#x,%#x,%#x,%#x,%#x\n",
	        id, what, file, entry, flags, data0, size, raw, raw_size,
	        lender, offset, lender_base, lender_cap,
	        lender_base + offset, lender_base + offset + size,
	        type5c, decomp5e, RD32(entry + 0x70u),
	        raw ? RD32(raw) : 0, raw ? RD32(raw + 4u) : 0,
	        raw ? RD32(raw + 8u) : 0, raw ? RD32(raw + 0xcu) : 0,
	        raw ? RD32(raw + 0x10u) : 0);
	senran_grow_flush();
	if (!raw || data0) return 0;
	if (decomp5e) {
		if (raw_size && raw_size < 12u) return 0;
		size = senran_call_guest(c, fn_81054a3c, raw, 0, 0, 0, 0);
	} else {
		if (!size) size = raw_size;
		if (raw_size && raw_size < size) {
			fprintf(stderr, "    joint-grow script-raw-deploy "
			        "REFUSED id=%d %s file=%#x rawsize=%u < size=%u "
			        "(truncated raw)\n",
			        id, what, file, raw_size, size);
			senran_grow_flush();
			return 0;
		}
		if (!senran_raw_kind_ok(kind, raw, size)) {
			fprintf(stderr, "    joint-grow script-raw-deploy "
			        "REFUSED id=%d %s file=%#x raw=%#x size=%u "
			        "type5c=%d (header invalid, no deploy)\n",
			        id, what, file, raw, size, type5c);
			senran_grow_flush();
			return 0;
		}
	}
	if (!size || size > 0x400000u) {
		fprintf(stderr, "    joint-grow script-raw-deploy REFUSED "
		        "id=%d %s file=%#x size=%u decompress5e=%d "
		        "(implausible size)\n",
		        id, what, file, size, decomp5e);
		senran_grow_flush();
		return 0;
	}
	if (senran_raw_deploy_n >= SENRAN_RAW_DEPLOY_MAX) {
		fprintf(stderr, "    joint-grow script-raw-deploy REFUSED "
		        "id=%d %s file=%#x (registry full %u)\n",
		        id, what, file, senran_raw_deploy_n);
		senran_grow_flush();
		return 0;
	}
	const uint32_t ptr = senran_guest_alloc(c, size);
	if (!ptr) {
		fprintf(stderr, "    joint-grow script-raw-deploy ALLOC "
		        "FAILED id=%d %s file=%#x size=%u raw=%#x "
		        "(valid raw, guest alloc failed)\n",
		        id, what, file, size, raw);
		senran_grow_flush();
		return 0;
	}
	if (decomp5e)
		senran_call_guest(c, fn_81054a88, raw, ptr, 0, 0, 0);
	else
		memcpy(G(ptr), G(raw), size);
	if (!senran_raw_kind_ok(kind, ptr, size)) {
		fprintf(stderr, "    joint-grow script-raw-deploy REFUSED "
		        "id=%d %s file=%#x ptr=%#x size=%u decompress5e=%d "
		        "(deployed header invalid, freed)\n",
		        id, what, file, ptr, size, decomp5e);
		senran_grow_flush();
		senran_guest_free(c, ptr);
		return 0;
	}
	WR32(entry + 0x18u, ptr);
	WR32(entry + 0x1cu, size);
	WR32(entry + 0x10u, RD32(entry + 0x10u) | 4u);
	senran_raw_deploy[senran_raw_deploy_n].file = file;
	senran_raw_deploy[senran_raw_deploy_n].ptr = ptr;
	senran_raw_deploy[senran_raw_deploy_n].size = size;
	senran_raw_deploy[senran_raw_deploy_n].raw = raw;
	senran_raw_deploy[senran_raw_deploy_n].id = id;
	senran_raw_deploy[senran_raw_deploy_n].kind = kind;
	senran_raw_deploy_n++;
	fprintf(stderr, "    joint-grow script-raw-deploy #%u OK id=%d %s "
	        "file=%#x raw=%#x -> deployed=%#x size=%u lender=%d "
	        "offset=%#x type5c=%d decompress5e=%d "
	        "(original SetScript reads deployed copy, no EMPTY)\n",
	        __atomic_add_fetch(&senran_raw_deploy_count, 1u,
	                           __ATOMIC_RELAXED),
	        id, what, file, raw, ptr, size, lender, offset,
	        type5c, decomp5e);
	senran_grow_flush();
	return ptr;
}
/* Fetch a script/param chunk: deployed src if valid, else one
 * force-reload per clear cycle, else raw-deploy from the
 * resident raw buffer. Returns a header-valid src or 0. */
static uint32_t senran_chunk_fetch(Cpu *c, int id, const char *what,
                                   int kind, uint32_t file) {
	uint32_t src = senran_chunk_get(c, file);
	const uint32_t entry = senran_chunk_entry(file);
	const uint32_t size = entry ? RD32(entry + 0x1cu) : 0x400000u;
	if (src && senran_raw_kind_ok(kind, src, size ? size : 0x400000u))
		return src;
	src = senran_chunk_reload(c, id, what, file);
	{ const uint32_t sz = entry ? RD32(entry + 0x1cu) : 0;
	  if (src && senran_raw_kind_ok(kind, src, sz ? sz : 0x400000u))
		return src; }
	return senran_chunk_raw_deploy(c, id, what, kind, file);
}
/* Script-clear ownership release: undeploy + free each tracked
 * raw-deploy alloc exactly once. Entry pointer changed by
 * compaction (lender copy) is left untouched. */
static void senran_raw_deploy_clear(Cpu *c) {
	for (unsigned i = 0; i < senran_raw_deploy_n; i++) {
		const uint32_t file = senran_raw_deploy[i].file;
		const uint32_t ptr = senran_raw_deploy[i].ptr;
		const uint32_t entry = senran_chunk_entry(file);
		const uint32_t data = entry ? RD32(entry + 0x18u) : 0;
		if (entry && data == ptr) {
			WR32(entry + 0x18u, 0);
			WR32(entry + 0x10u, RD32(entry + 0x10u) & ~4u);
			fprintf(stderr, "    joint-grow script-raw-deploy "
			        "clear id=%d file=%#x deployed=%#x size=%u "
			        "(undeployed, freed once)\n",
			        senran_raw_deploy[i].id, file, ptr,
			        senran_raw_deploy[i].size);
		} else {
			fprintf(stderr, "    joint-grow script-raw-deploy "
			        "clear-compaction id=%d file=%#x ours=%#x "
			        "entry-data=%#x (entry untouched, ours freed)\n",
			        senran_raw_deploy[i].id, file, ptr, data);
		}
		senran_guest_free(c, ptr);
	}
	senran_raw_deploy_n = 0;
	senran_grow_flush();
}
/* Replicate the original param-table copies for a fallback slot
 * (the original is skipped, so without this the character keeps
 * zeroed params). Only missing pieces are copied, so a param src
 * that loads later is picked up on the next SetScript and rows
 * the game mutated after our copy are never overwritten. */
static void senran_script_copy_params(Cpu *c, int id) {
	if (id < 2) return;
	const int sb = id - 2;
	const uint32_t enemy_dst = SENRAN_PARAM_ENEMY + (uint32_t)sb * 0x500u;
	const uint32_t player_dst = SENRAN_PARAM_PLAYER + (uint32_t)sb * 0x68cu;
	if (!(senran_script_params_done[id] & 1)) {
		const uint32_t file = 0x18d8u + (uint32_t)id;
		const uint32_t src = senran_chunk_fetch(c, id, "param-enemy",
		                                        SENRAN_RAW_PARAM_ENEMY, file);
		if (src) {
			memcpy(G(enemy_dst), G(src), 0x500u);
			if (sb == 0x36)
				memcpy(G(SENRAN_PARAM_EXTRA), G(src + 0x500u), 0x18u);
			senran_script_params_done[id] |= 1;
			/* player row already copied: re-apply its overlay,
			 * the enemy copy just overwrote it */
			if (senran_script_params_done[id] & 2)
				memcpy(G(enemy_dst), G(player_dst), 0x30u);
			fprintf(stderr, "    joint-grow script-params id=%d enemy "
			        "file=%#x src=%#x dst=%#x size=0x500%s\n",
			        id, file, src, enemy_dst,
			        sb == 0x36 ? " extra=0x18" : "");
			senran_grow_flush();
		}
	}
	if (sb <= 0x22 && !(senran_script_params_done[id] & 2)) {
		const uint32_t file = 0x18b5u + (uint32_t)id;
		const uint32_t src = senran_chunk_fetch(c, id, "param-player",
		                                        SENRAN_RAW_PARAM_PLAYER, file);
		if (src) {
			memcpy(G(player_dst), G(src), 0x68cu);
			memcpy(G(enemy_dst), G(player_dst), 0x30u);
			senran_script_params_done[id] |= 2;
			fprintf(stderr, "    joint-grow script-params id=%d player "
			        "file=%#x src=%#x dst=%#x size=0x68c overlay-enemy=0x30\n",
			        id, file, src, player_dst);
			senran_grow_flush();
		}
	}
}
static void senran_pool_free(Cpu *c, uint32_t ptr, uint32_t line) {
	if (!ptr) return;
	senran_call_guest_ra(c, fn_8105766c, 2u, ptr, 0x8136565cu,
	                     0x81365654u, line, 0x8107896fu);
}
/* Pool-free a partial real slot exactly like script-clear
 * (+8/+0/+4/+0x18, same lines) and zero it, so a fallback or a
 * retry never leaks or double-frees the original's allocs.
 * Never called on a tracked fallback slot. */
static void senran_script_cleanup_partial(Cpu *c, int id, const char *why) {
	const uint32_t s = senran_script_slot(id);
	if (!RD32(s) && !RD32(s + 4u) && !RD32(s + 8u) && !RD32(s + 0x18u)) {
		memset(G(s), 0, 0x1cu);
		return;
	}
	fprintf(stderr, "    joint-grow script-cleanup id=%d why=%s "
	        "slot=%#x,%#x,%#x,%#x,%#x,%#x,%#x (pool-free partial, zeroed)\n",
	        id, why, RD32(s), RD32(s + 4u), RD32(s + 8u), RD32(s + 0xcu),
	        RD32(s + 0x10u), RD32(s + 0x14u), RD32(s + 0x18u));
	senran_grow_flush();
	senran_pool_free(c, RD32(s + 8u), 0x23u);
	senran_pool_free(c, RD32(s), 0x28u);
	senran_pool_free(c, RD32(s + 4u), 0x2du);
	senran_pool_free(c, RD32(s + 0x18u), 0x32u);
	memset(G(s), 0, 0x1cu);
}
static void senran_script_clear_state(int id) {
	senran_script_fallback[id] = 0;
	senran_script_donor[id] = 0;
	senran_script_fallback_obj[id] = 0;
	senran_script_params_done[id] = 0;
	memset(senran_script_empty_allocs[id], 0,
	       sizeof senran_script_empty_allocs[id]);
}
/* Empty-script allocs are retired, not freed, when a real parse
 * replaces them: a cast from the previous run may still hold the
 * obj. Script-clear frees the retired list. */
static void senran_script_retire_empty(int id) {
	for (int i = 0; i < 7; i++) {
		const uint32_t p = senran_script_empty_allocs[id][i];
		if (!p) continue;
		if (senran_script_retired_n <
		    sizeof senran_script_retired / sizeof *senran_script_retired)
			senran_script_retired[senran_script_retired_n++] = p;
		else
			fprintf(stderr, "    joint-grow script-fallback retire-full "
			        "id=%d ptr=%#x leaked (bounded)\n", id, p);
	}
}
static void senran_script_free_empty(Cpu *c, int id) {
	for (int i = 0; i < 7; i++)
		if (senran_script_empty_allocs[id][i])
			senran_guest_free(c, senran_script_empty_allocs[id][i]);
}
static int senran_script_install_empty(Cpu *c, int id, const char *why) {
	/* Zero-count synthetic files through the original parsers,
	 * with the original per-type return addresses so the parse
	 * guards classify them correctly (a single shared RA made
	 * the attack parser look like anim and FALLBACK-ZERO it):
	 * anim header 104/397/0/0/0 + 3x397 zero index entries,
	 * attack header 0x67 + 10 zero groups + zero tail, ai zero
	 * header+count. Synthetic src allocs stay alive with the
	 * script (parsers store pointers into src) and are tracked
	 * in empty_allocs for retire/clear freeing. */
	uint32_t allocs[7] = {0, 0, 0, 0, 0, 0, 0};
	allocs[0] = senran_guest_alloc(c, id >= 2 ? 0x4914u : 0x14f0u);
	allocs[4] = senran_guest_alloc(c, 0x1300u);
	if (id >= 2) {
		allocs[5] = senran_guest_alloc(c, 0x40u);
		allocs[6] = senran_guest_alloc(c, 0x33b8u);
	}
	if (!allocs[0] || !allocs[4] ||
	    (id >= 2 && (!allocs[5] || !allocs[6]))) {
		fprintf(stderr, "    joint-grow script-fallback ALLOC FAILED id=%d "
		        "why=%s (slot left zeroed, retry next SetScript)\n", id, why);
		senran_grow_flush();
		for (int i = 0; i < 7; i++)
			if (allocs[i]) senran_guest_free(c, allocs[i]);
		memset(G(senran_script_slot(id)), 0, 0x1cu);
		return 0;
	}
	const uint32_t obj = allocs[0], anim_src = allocs[4];
	const uint32_t atk_src = allocs[5], ai_src = allocs[6];
	memset(G(obj), 0, id >= 2 ? 0x4914u : 0x14f0u);
	memset(G(anim_src), 0, 0x1300u);
	WR32(anim_src, 104u); WR32(anim_src + 4u, 397u);
	if (atk_src) { memset(G(atk_src), 0, 0x40u); WR32(atk_src, 0x67u); }
	if (ai_src) memset(G(ai_src), 0, 0x33b8u);
	const uint32_t anim_ra = id < 2 ? 0x81078c1du : 0x81078ce7u;
	allocs[1] = senran_guest_alloc(c,
		senran_call_guest_ra(c, fn_81134db8, anim_src, 0, 0, 0, 0,
		                     anim_ra) + 64u);
	if (id >= 2) {
		allocs[2] = senran_guest_alloc(c,
			senran_call_guest_ra(c, fn_8113519c, atk_src, 0, 0, 0, 0,
			                     0x81078d1fu) + 64u);
		allocs[3] = senran_guest_alloc(c,
			senran_call_guest_ra(c, fn_810d5b10, ai_src, 0, 0, 0, 0,
			                     0x81078d5bu) + 64u);
	}
	if (!allocs[1] || (id >= 2 && (!allocs[2] || !allocs[3]))) {
		fprintf(stderr, "    joint-grow script-fallback ALLOC FAILED id=%d "
		        "why=%s data (slot left zeroed, allocs freed)\n", id, why);
		senran_grow_flush();
		for (int i = 0; i < 7; i++)
			if (allocs[i]) senran_guest_free(c, allocs[i]);
		memset(G(senran_script_slot(id)), 0, 0x1cu);
		return 0;
	}
	memset(G(allocs[1]), 0, 64u);
	senran_call_guest_ra(c, fn_81134df4, anim_src, obj, allocs[1], 0, 0,
	                     anim_ra);
	if (id >= 2) {
		memset(G(allocs[2]), 0, 64u); memset(G(allocs[3]), 0, 64u);
		senran_call_guest_ra(c, fn_8113520c, atk_src, obj + 0x14f0u,
		                     allocs[2], 0, 0, 0x81078d1fu);
		senran_call_guest_ra(c, fn_810d5b48, 100u, ai_src, obj + 0x1554u,
		                     0, allocs[3], 0x81078d5bu);
	}
	const uint32_t s = senran_script_slot(id);
	WR32(s, allocs[1]); WR32(s + 4u, allocs[2]); WR32(s + 8u, allocs[3]);
	WR32(s + 0xcu, obj);
	WR32(s + 0x10u, id >= 2 ? obj + 0x14f0u : 0);
	WR32(s + 0x14u, id >= 2 ? obj + 0x1554u : 0);
	WR32(s + 0x18u, obj);
	senran_script_fallback[id] = 2; senran_script_donor[id] = -1;
	senran_script_fallback_obj[id] = obj;
	senran_script_params_done[id] = 0;
	memcpy(senran_script_empty_allocs[id], allocs, sizeof allocs);
	fprintf(stderr, "    joint-grow script-fallback EMPTY id=%d why=%s obj=%#x "
	        "anim=%#x attack=%#x ai=%#x (parser-built zero-count script, EMPTY-UNSAFE cast-init may reject)\n",
	        id, why, obj, allocs[1], allocs[2], allocs[3]);
	senran_grow_flush();
	senran_script_copy_params(c, id);
	return 1;
}
static int senran_script_srcs_ok(Cpu *c, int id); /* v162 fwd */
static int senran_script_install_fallback(Cpu *c, int id, const char *why) {
	senran_script_cleanup_partial(c, id, why);
	for (int d = 2; d < SENRAN_SCRIPT_SLOTS; d++) {
		if (d == id || senran_script_fallback[d]) continue;
		if (!senran_script_slot_valid(d)) continue;
		memcpy(G(senran_script_slot(id)), G(senran_script_slot(d)), 0x1cu);
		senran_script_fallback[id] = 1;
		senran_script_donor[id] = (int8_t)d;
		senran_script_fallback_obj[id] =
			RD32(senran_script_slot(id) + 0xcu);
		senran_script_params_done[id] = 0;
		memset(senran_script_empty_allocs[id], 0,
		       sizeof senran_script_empty_allocs[id]);
		fprintf(stderr, "    joint-grow script-fallback DONOR id=%d donor=%d "
		        "why=%s obj=%#x (shared parsed script, no null vtable)\n",
		        id, d, why, senran_script_fallback_obj[id]);
		senran_grow_flush();
		senran_script_copy_params(c, id);
		return 1;
	}
	/* v162: no parsed donor yet (reopen id21 first cast).
	 * The empty zero-count script is not consumable by
	 * cast-init (call to 0 fn_810f11e2), so construct a real
	 * donor: force-load + parse another character script,
	 * then clone it. Donor slot stays cached for its own
	 * character. Empty only if construction also fails. */
	if (id >= 2) {
		for (int d = 2; d <= 3; d++) {  /* bounded: no pool churn */
			if (d == id || senran_script_fallback[d]) continue;
			if (!senran_script_srcs_ok(c, d)) continue;
			fprintf(stderr, "    joint-grow script-fallback donor-construct "
			        "id=%d donor=%d why=%s (load+parse real donor, no empty)\n",
			        id, d, why);
			senran_grow_flush();
			senran_setscript_guard = 1;
			senran_call_guest(c, fn_81078b6c, (uint32_t)d, 0, 0, 0, 0);
			senran_setscript_guard = 0;
			if (!senran_script_slot_valid(d)) continue;
			memcpy(G(senran_script_slot(id)),
			       G(senran_script_slot(d)), 0x1cu);
			senran_script_fallback[id] = 1;
			senran_script_donor[id] = (int8_t)d;
			senran_script_fallback_obj[id] =
				RD32(senran_script_slot(id) + 0xcu);
			senran_script_params_done[id] = 0;
			memset(senran_script_empty_allocs[id], 0,
			       sizeof senran_script_empty_allocs[id]);
			fprintf(stderr, "    joint-grow script-fallback DONOR id=%d donor=%d "
			        "why=%s obj=%#x (constructed donor, shared parsed script)\n",
			        id, d, why, senran_script_fallback_obj[id]);
			senran_grow_flush();
			senran_script_copy_params(c, id);
			return 1;
		}
	}
	return senran_script_install_empty(c, id, why);
}
/* Fetch + validate the three srcs for id (anim only for id<2). */
static int senran_script_srcs_ok(Cpu *c, int id) {
	uint32_t anim_file, atk_file, ai_file;
	senran_script_files(id, &anim_file, &atk_file, &ai_file);
	/* v163: fetch = deployed / force-reload / raw-deploy.
	 * A valid raw buffer therefore parses for real; donor/empty
	 * fallback is only for genuinely missing/invalid raw. */
	uint32_t anim_src = senran_chunk_fetch(c, id, "anim",
	                                       SENRAN_RAW_ANIM, anim_file);
	senran_script_trace_chunk(c, id, "anim", anim_file, anim_src);
	int ok = senran_anim_src_ok(anim_src);
	if (id >= 2) {
		uint32_t atk_src = senran_chunk_fetch(c, id, "attack",
		                                      SENRAN_RAW_ATTACK, atk_file);
		uint32_t ai_src = senran_chunk_fetch(c, id, "ai",
		                                     SENRAN_RAW_AI, ai_file);
		senran_script_trace_chunk(c, id, "attack", atk_file, atk_src);
		senran_script_trace_chunk(c, id, "ai", ai_file, ai_src);
		ok = ok && senran_attack_src_ok(atk_src) && senran_ai_src_ok(ai_src);
		if (ok) {
			/* original enemy-param memcpy has no null check;
			 * force-load/raw-deploy param chunks before it */
			senran_chunk_fetch(c, id, "param-enemy",
			                   SENRAN_RAW_PARAM_ENEMY,
			                   0x18d8u + (uint32_t)id);
			if (id - 2 <= 0x22)
				senran_chunk_fetch(c, id, "param-player",
				                   SENRAN_RAW_PARAM_PLAYER,
				                   0x18b5u + (uint32_t)id);
		}
	}
	return ok;
}
/* Run the original (srcs already validated); repair an
 * alloc-failure slot with a fallback instead of leaving
 * uninitialised objs (v160 call to 0). */
static void senran_script_run_original(Cpu *c, int id) {
	senran_setscript_guard = 1;
	senran_call_guest(c, fn_81078b6c, (uint32_t)id, 0, 0, 0, 0);
	senran_setscript_guard = 0;
	if (!senran_script_slot_valid(id)) {
		fprintf(stderr, "    joint-grow script-fallback repair id=%d "
		        "(alloc failure in original)\n", id);
		senran_grow_flush();
		senran_script_install_fallback(c, id, "alloc-failure");
	}
}
int recomp_hook_senran_setscript_guard(Cpu *c) { /* fn_81078b6c, 1=skip */
	if (senran_grow_off() || senran_setscript_guard) return 0;
	const int id = (int32_t)c->r[0];
	if (id < 0 || id >= SENRAN_SCRIPT_SLOTS) return 0;
	const uint32_t slot = senran_script_slot(id);
	fprintf(stderr, "    joint-grow diag setscript id=%d cache=%#x slot=%#x,%#x,%#x,%#x,%#x,%#x,%#x fallback=%d ra=%#x\n",
	        id, RD32(slot + 0x18u), RD32(slot), RD32(slot + 4u),
	        RD32(slot + 8u), RD32(slot + 0xcu), RD32(slot + 0x10u),
	        RD32(slot + 0x14u), RD32(slot + 0x18u),
	        senran_script_fallback[id], c->r[14]);
	senran_grow_flush();
	if (senran_script_guard_off()) return 0;
	if (senran_script_fallback[id]) {
		const uint32_t slot_obj = RD32(slot + 0xcu);
		if (slot_obj != senran_script_fallback_obj[id]) {
			/* Slot changed under us (unhooked clear/reuse):
			 * drop stale state, never touch the slot. Empty
			 * allocs leak bounded rather than risk a
			 * double-free of allocs someone else disposed. */
			fprintf(stderr, "    joint-grow script-fallback stale-clear "
			        "id=%d kind=%d tracked-obj=%#x slot-obj=%#x "
			        "(slot untouched)\n", id, senran_script_fallback[id],
			        senran_script_fallback_obj[id], slot_obj);
			senran_grow_flush();
			senran_script_clear_state(id);
		} else if (senran_script_fallback[id] == 1 &&
		           RD32(senran_script_slot(senran_script_donor[id]) + 0xcu) !=
		               slot_obj) {
			/* Donor slot changed: our clone may dangle. Zero
			 * the clone (ours to zero), then re-evaluate. */
			fprintf(stderr, "    joint-grow script-fallback donor-changed "
			        "id=%d donor=%d obj=%#x (clone zeroed, re-evaluate)\n",
			        id, senran_script_donor[id], slot_obj);
			senran_grow_flush();
			memset(G(slot), 0, 0x1cu);
			senran_script_clear_state(id);
		} else {
			/* Fallback current: no cache lock. Replace it
			 * with a real parse once the srcs load; until
			 * then keep it and pick up late param srcs. */
			if (!senran_script_srcs_ok(c, id)) {
				fprintf(stderr, "    joint-grow script-fallback keep "
				        "id=%d kind=%d donor=%d obj=%#x "
				        "(src still missing/invalid)\n",
				        id, senran_script_fallback[id],
				        senran_script_donor[id], slot_obj);
				senran_grow_flush();
				senran_script_copy_params(c, id);
				return 1;
			}
			fprintf(stderr, "    joint-grow script-fallback replace-real "
			        "id=%d kind=%d donor=%d obj=%#x "
			        "(real src loaded, real parse)\n",
			        id, senran_script_fallback[id],
			        senran_script_donor[id], slot_obj);
			senran_grow_flush();
			if (senran_script_fallback[id] == 2)
				senran_script_retire_empty(id);
			memset(G(slot), 0, 0x1cu);
			senran_script_clear_state(id);
			senran_script_run_original(c, id);
			return 1;
		}
	}
	if (senran_script_slot_valid(id)) return 0;  /* real cache: original */
	if (!senran_script_srcs_ok(c, id)) {
		/* Missing/invalid chunk src: original would size-calc on
		 * 0/garbage, poison the pool and leave uninitialised
		 * objs (v160 call to 0). Install fallback instead. */
		senran_script_install_fallback(c, id, "src-missing-or-invalid");
		return 1;
	}
	senran_script_run_original(c, id);
	return 1;
}
void recomp_hook_senran_script_clear_guard(Cpu *c) { /* fn_8107890e */
	if (senran_grow_off()) return;
	memset(senran_chunk_reload_tried, 0, sizeof senran_chunk_reload_tried);
	senran_raw_deploy_clear(c);   /* v163 ownership release */
	for (int id = 0; id < SENRAN_SCRIPT_SLOTS; id++) {
		if (!senran_script_fallback[id]) continue;
		const uint32_t slot_obj = RD32(senran_script_slot(id) + 0xcu);
		if (slot_obj == senran_script_fallback_obj[id]) {
			fprintf(stderr, "    joint-grow script-fallback clear id=%d "
			        "kind=%d donor=%d obj=%#x (slot zeroed before "
			        "original clear, no double-free)\n",
			        id, senran_script_fallback[id],
			        senran_script_donor[id], slot_obj);
			memset(G(senran_script_slot(id)), 0, 0x1cu);
			if (senran_script_fallback[id] == 2)
				senran_script_free_empty(c, id);
		} else {
			fprintf(stderr, "    joint-grow script-fallback clear-stale "
			        "id=%d kind=%d tracked-obj=%#x slot-obj=%#x "
			        "(slot left for original clear)\n",
			        id, senran_script_fallback[id],
			        senran_script_fallback_obj[id], slot_obj);
		}
		senran_script_clear_state(id);
	}
	if (senran_script_retired_n) {
		fprintf(stderr, "    joint-grow script-fallback clear retired=%u "
		        "(empty allocs freed at clear)\n", senran_script_retired_n);
		for (unsigned i = 0; i < senran_script_retired_n; i++)
			senran_guest_free(c, senran_script_retired[i]);
		senran_script_retired_n = 0;
	}
	senran_grow_flush();
}
int recomp_hook_senran_act_parse_diag(Cpu *c) { /* fn_81134df4 anim / fn_8113520c attack */
	if (senran_grow_off()) return 0;
	static unsigned calls;
	const uint32_t src = c->r[0], dst = c->r[1];
	const int is_attack = c->r[14] == 0x81078d1fu;
	const unsigned n = __atomic_add_fetch(&calls, 1u, __ATOMIC_RELAXED);
	fprintf(stderr, "    joint-grow diag act-parse #%u %s src=%#x dst=%#x arg2=%#x srcwords=%#x,%#x,%#x,%#x,%#x ra=%#x\n",
	        n, is_attack ? "attack" : "anim", src, dst, c->r[2],
	        src ? RD32(src) : 0, src ? RD32(src + 4u) : 0,
	        src ? RD32(src + 8u) : 0, src ? RD32(src + 0xcu) : 0,
	        src ? RD32(src + 0x10u) : 0, c->r[14]);
	senran_grow_flush();
	if (senran_script_guard_off()) return 0;
	const int bad = is_attack ? !senran_attack_src_ok(src) || !dst
	                          : !senran_anim_src_ok(src) || !dst;
	if (bad) {
		/* Last resort (SetScript preflight normally prevents
		 * this): zero the obj so no garbage vtable survives. */
		if (dst) memset(G(dst), 0, is_attack ? 0x64u : 0x14f0u);
		fprintf(stderr, "    joint-grow script-parse-guard FALLBACK-ZERO %s src=%#x dst=%#x ra=%#x\n",
		        is_attack ? "attack" : "anim", src, dst, c->r[14]);
		senran_grow_flush();
		return 1;
	}
	return 0;
}
int recomp_hook_senran_ai_parse_guard(Cpu *c) { /* fn_810d5b48(100,src,dst,0,[sp]=alloc) */
	if (senran_grow_off()) return 0;
	const uint32_t src = c->r[1], dst = c->r[2];
	const uint32_t cnt = src ? RD32(src + 0x33b4u) : 0;
	fprintf(stderr, "    joint-grow diag ai-parse arg0=%#x src=%#x dst=%#x alloc=%#x count=%u ra=%#x\n",
	        c->r[0], src, dst, RD32(c->r[13]), cnt, c->r[14]);
	senran_grow_flush();
	if (!senran_script_guard_off() && (!senran_ai_src_ok(src) || !dst)) {
		if (dst) memset(G(dst), 0, 0x33c0u);
		fprintf(stderr, "    joint-grow script-parse-guard FALLBACK-ZERO ai src=%#x dst=%#x count=%u ra=%#x\n",
		        src, dst, cnt, c->r[14]);
		senran_grow_flush();
		return 1;
	}
	return 0;
}
void recomp_hook_senran_pool_diag(Cpu *c) { /* fn_810575a8/fn_810576e8/fn_81223dc6 */
	if (senran_grow_off()) return;
	/* log only large requests; failure return not visible at entry */
	if (c->r[1] > 0x100000u || c->r[0] > 0x100000u) {
		if (c->r[1] > 0x1000000u && c->r[0] == 2u)
			fprintf(stderr, "    joint-grow diag pool-HUGE size=%#x ra=%#x "
			        "(garbage size-calc on missing script src? v160 id21)\n",
			        c->r[1], c->r[14]);
		static unsigned calls;
		if (__atomic_add_fetch(&calls, 1u, __ATOMIC_RELAXED) <= 64) {
			fprintf(stderr, "    joint-grow diag pool-alloc r0=%#x r1=%#x r2=%#x ra=%#x\n",
			        c->r[0], c->r[1], c->r[2], c->r[14]);
			senran_grow_flush();
		}
	}
}
void recomp_hook_senran_memcpy_diag(Cpu *c) { /* fn_811354d0 wrapper */
	if (senran_grow_off()) return;
	const uint32_t dst = c->r[0], src = c->r[1], size = c->r[2];
	{ static unsigned helper_calls;
	  const unsigned hc = __atomic_add_fetch(&helper_calls, 1u, __ATOMIC_RELAXED);
	  if (hc % 1000000u == 0) {
		fprintf(stderr, "    joint-grow memcpy-watchdog calls=%u dst=%#x src=%#x size=%u ra=%#x (normal script parse ~2.7k/char)\n",
		        hc, dst, src, size, c->r[14]);
		senran_grow_flush();
	  } }
	const int overflow = (uint64_t)dst + size > 0x100000000ull ||
	                     (uint64_t)src + size > 0x100000000ull;
	const int overlap = size && dst < src + size && src < dst + size &&
	                    dst != src;
	if (size > 0x200000u || overflow || overlap) {
		static unsigned calls;
		if (__atomic_add_fetch(&calls, 1u, __ATOMIC_RELAXED) <= 120) {
			fprintf(stderr, "    joint-grow diag memcpy dst=%#x src=%#x size=%u overflow=%d overlap=%d ra=%#x\n",
			        dst, src, size, overflow, overlap, c->r[14]);
			senran_grow_flush();
		}
	}
}

/* ---- v165 CAT arena deploy + descriptor consumer guards ----
 * See header comment. Entry layout (stride 0x90): +0 file, +8 lender,
 * +0xc lender offset, +0x10 flags, +0x14 raw, +0x18 data, +0x1c size,
 * +0x20..+0x34 array headers, +0x38 TMD array (count s16+0x50),
 * +0x3c sub array (count s16+0x52), +0x40/+0x44/+0x48/+0x4c arrays
 * (counts +0x54..+0x5a), +0x60 CPU cursor, +0x64 GPU cursor,
 * +0x68 CPU arena cap, +0x6c GPU arena cap, +0x70 CPU arena base,
 * +0x74 GPU arena base, +0x78/+0x7c CPU lender list prev/next,
 * +0x80/+0x84 GPU lender list prev/next. */
#define SENRAN_CAT_ARENA_MAX 128
static struct { uint32_t file, ptr, size; int gpu; } senran_cat_arenas[SENRAN_CAT_ARENA_MAX];
static unsigned senran_cat_arena_n, senran_cat_arena_count;
static _Thread_local int senran_cat_arena_guard;
static int senran_cat_arena_off(void) {
	static int off = -1;
	if (off < 0) off = getenv("RECOMP_SENRAN_CAT_ARENA_OFF") != NULL;
	return off;
}
static uint32_t senran_pool_alloc(Cpu *c, int type, uint32_t align,
                                  uint32_t size, uint32_t line) {
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	uint64_t vsaved[32]; memcpy(vsaved, c->vfp.d, sizeof vsaved);
	c->r[13] -= 16u;
	WR32(c->r[13], 0x81364210u);       /* Chunk.cpp-ish file string */
	WR32(c->r[13] + 4u, line);
	c->r[0] = (uint32_t)type; c->r[1] = align; c->r[2] = size;
	c->r[3] = 0x81364014u;             /* tag, as lender<0 path */
	c->r[14] = 0x8105265au;
	fn_810575e6(c);
	const uint32_t p = c->r[0];
	memcpy(c->r, saved, sizeof saved);
	memcpy(c->vfp.d, vsaved, sizeof vsaved);
	return p;
}
/* Remove entry from its lender list so compaction fn_81052c22 never
 * moves a pool arena back into the over-capacity lender (it would
 * memcpy over the following entries and reload-reconstruct there).
 * Only placement/compaction use these lists. */
static void senran_cat_unlink(uint32_t entry, int32_t lender, int gpu) {
	if (lender < 0 || lender > 0x4e) return;
	const uint32_t po = gpu ? 0x80u : 0x78u, no = gpu ? 0x84u : 0x7cu;
	const uint32_t prev = RD32(entry + po), next = RD32(entry + no);
	if (senran_ptr_ok(prev) && prev != entry) WR32(prev + no, next);
	if (senran_ptr_ok(next) && next != entry) WR32(next + po, prev);
	const uint32_t head = SENRAN_CHUNK_GLOBAL + (gpu ? 0x144u : 0x8u) +
	                      (uint32_t)lender * 4u;
	if ((int32_t)RD32(head) == (int32_t)RD32(entry))
		WR32(head, (next == entry || !senran_ptr_ok(next))
		               ? 0xffffffffu : RD32(next));
	WR32(entry + po, entry); WR32(entry + no, entry);
}
static void senran_cat_arena_one(Cpu *c, uint32_t file, uint32_t entry,
                                 int gpu) {
	const uint32_t cap = RD32(entry + (gpu ? 0x6cu : 0x68u));
	const uint32_t base = RD32(entry + (gpu ? 0x74u : 0x70u));
	if (!cap || senran_ptr_ok(base)) return;   /* stock deployed/reuse */
	const int32_t lender = (int32_t)RD32(entry + 8u);
	const uint32_t offset = RD32(entry + 0xcu);
	if (cap > 0x4000000u) {
		fprintf(stderr, "    joint-grow cat-arena REFUSED file=%#x %s "
		        "cap=%u base=%#x lender=%d offset=%#x (implausible cap)\n",
		        file, gpu ? "gpu" : "cpu", cap, base, lender, offset);
		senran_grow_flush();
		return;
	}
	/* tracked arena from an earlier load whose base was cleared:
	 * reinstall the same pool block, never double-alloc */
	for (unsigned i = 0; i < senran_cat_arena_n; i++) {
		if (senran_cat_arenas[i].file == file &&
		    senran_cat_arenas[i].gpu == gpu &&
		    senran_cat_arenas[i].size >= cap &&
		    senran_ptr_ok(senran_cat_arenas[i].ptr)) {
			WR32(entry + (gpu ? 0x74u : 0x70u),
			     senran_cat_arenas[i].ptr);
			WR32(entry + (gpu ? 0x64u : 0x60u), 0);
			senran_cat_unlink(entry, lender, gpu);
			fprintf(stderr, "    joint-grow cat-arena reuse file=%#x "
			        "%s cap=%u base=%#x lender=%d (tracked pool arena)\n",
			        file, gpu ? "gpu" : "cpu", cap,
			        senran_cat_arenas[i].ptr, lender);
			senran_grow_flush();
			return;
		}
	}
	uint32_t ptr = senran_pool_alloc(c, gpu ? 1 : 0,
	                                 gpu ? 256u : 16u, cap,
	                                 gpu ? 0x71fu : 0x711u);
	const char *src = "pool";
	if (!ptr || !senran_ptr_ok(ptr)) {
		/* v166: phone log 2026-12-20 07:43 (importer165, patch
		 * ON) pool alloc failed 12/12 CPU arenas incl cap=64:
		 * the fixed type0 CPU pool is full at battle load, not
		 * a size/alignment problem, and zero arenas deployed
		 * (cat-guard undeployed, hair-drive copied=0, call to
		 * 0 lr 0x810ed3c1 derefing getTmd=0). Fall back to the
		 * guest debug malloc (SceLibcMalloc memblocks grow on
		 * demand; script raw-deploy in the same log deployed
		 * 5/5 this way), same alignment as the pool path.
		 * Registry/unlink/reuse semantics unchanged; the
		 * arena is never freed, exactly like a pool arena. */
		ptr = senran_guest_alloc_align(c, gpu ? 256u : 16u, cap);
		src = "malloc-fallback(pool-full)";
	}
	if (!ptr || !senran_ptr_ok(ptr)) {
		fprintf(stderr, "    joint-grow cat-arena ALLOC FAILED file=%#x "
		        "%s cap=%u base=%#x lender=%d offset=%#x "
		        "(pool+malloc both failed, descriptor guards contain, bodies may be missing)\n",
		        file, gpu ? "gpu" : "cpu", cap, base, lender, offset);
		senran_grow_flush();
		return;
	}
	memset(G(ptr), 0, cap);
	WR32(entry + (gpu ? 0x74u : 0x70u), ptr);
	WR32(entry + (gpu ? 0x64u : 0x60u), 0);
	senran_cat_unlink(entry, lender, gpu);
	if (senran_cat_arena_n < SENRAN_CAT_ARENA_MAX) {
		senran_cat_arenas[senran_cat_arena_n].file = file;
		senran_cat_arenas[senran_cat_arena_n].ptr = ptr;
		senran_cat_arenas[senran_cat_arena_n].size = cap;
		senran_cat_arenas[senran_cat_arena_n].gpu = gpu;
		senran_cat_arena_n++;
	} else
		fprintf(stderr, "    joint-grow cat-arena registry full "
		        "file=%#x (arena kept in entry, bounded leak)\n", file);
	fprintf(stderr, "    joint-grow cat-arena-deploy #%u file=%#x %s "
	        "cap=%u base=%#x->%#x lender=%d offset=%#x src=%s "
	        "(lender placement failed, arena deployed, compaction unlinked)\n",
	        __atomic_add_fetch(&senran_cat_arena_count, 1u,
	                           __ATOMIC_RELAXED),
	        file, gpu ? "gpu" : "cpu", cap, base, ptr, lender, offset,
	        src);
	senran_grow_flush();
}
int recomp_hook_senran_cat_arena(Cpu *c) { /* fn_8105256e, 1=skip */
	if (senran_grow_off() || senran_cat_arena_off() ||
	    senran_cat_arena_guard)
		return 0;
	const uint32_t file = c->r[0];
	uint32_t saved[16]; memcpy(saved, c->r, sizeof saved);
	senran_cat_arena_guard = 1;
	fn_8105256e(c);   /* original sizing + lender placement */
	senran_cat_arena_guard = 0;
	memcpy(c->r, saved, sizeof saved);
	const uint32_t entry = senran_chunk_entry(file);
	if (entry) {
		senran_cat_arena_one(c, file, entry, 0);
		senran_cat_arena_one(c, file, entry, 1);
	}
	return 1;
}
static unsigned senran_cat_guard_count;
static int senran_cat_array_bad(uint32_t file, int32_t sub,
                                uint32_t entry, uint32_t base_off,
                                uint32_t count_off, const char *what) {
	const uint32_t base = RD32(entry + base_off);
	const int count = (int16_t)RD16(entry + count_off);
	if (base && senran_ptr_ok(base)) return 0;
	if (!base && (count <= 0 || sub < 0 || sub >= count)) return 0;
	if (__atomic_add_fetch(&senran_cat_guard_count, 1u,
	                       __ATOMIC_RELAXED) <= 24) {
		fprintf(stderr, "    joint-grow cat-guard %s file=%#x sub=%d "
		        "base=%#x count=%d arena70=%#x arena74=%#x "
		        "(undeployed descriptor, return 0, no deref)\n",
		        what, file, sub, base, count, RD32(entry + 0x70u),
		        RD32(entry + 0x74u));
		senran_grow_flush();
	}
	return 1;
}
int recomp_hook_senran_get_tmd(Cpu *c) { /* fn_81052f34, 1=skip */
	if (senran_grow_off()) return 0;
	const uint32_t entry = senran_chunk_entry(c->r[0]);
	if (!entry) return 0;
	if (senran_cat_array_bad(c->r[0], (int32_t)c->r[1], entry,
	                         0x38u, 0x50u, "getTmd")) {
		c->r[0] = 0; return 1;
	}
	return 0;
}
int recomp_hook_senran_get_sub(Cpu *c) { /* fn_81052fbe, 1=skip */
	if (senran_grow_off()) return 0;
	const uint32_t entry = senran_chunk_entry(c->r[0]);
	if (!entry) return 0;
	if (senran_cat_array_bad(c->r[0], (int32_t)c->r[1], entry,
	                         0x3cu, 0x52u, "getSub")) {
		c->r[0] = 0; return 1;
	}
	return 0;
}
/* transform/part-swap consumers: elem = sub_base + sub*20,
 * obj = [elem], blx [obj+off]. Refuse (never blx 0) when the
 * descriptor is undeployed; out-of-range sub is the original's
 * own return-0 path and is left alone. */
static int senran_sub_consumer_bad(uint32_t file, int32_t sub,
                                   uint32_t vtbl_off, const char *what) {
	const uint32_t entry = senran_chunk_entry(file);
	if (!entry) return 0;
	const int count = (int16_t)RD16(entry + 0x52u);
	if (sub < 0 || sub >= count) return 0;
	const uint32_t base = RD32(entry + 0x3cu);
	uint32_t obj = 0, fn = 0;
	int bad = !senran_ptr_ok(base);
	if (!bad) {
		obj = RD32(base + (uint32_t)sub * 20u);
		bad = !senran_ptr_ok(obj);
	}
	if (!bad) {
		fn = RD32(obj + vtbl_off);
		bad = !senran_code_ptr_ok(fn);
	}
	if (!bad) return 0;
	if (__atomic_add_fetch(&senran_cat_guard_count, 1u,
	                       __ATOMIC_RELAXED) <= 24) {
		fprintf(stderr, "    joint-grow cat-guard %s file=%#x sub=%d "
		        "base=%#x obj=%#x fn=%#x count=%d "
		        "(transform lookup refused, return 0, never blx 0)\n",
		        what, file, sub, base, obj, fn, count);
		senran_grow_flush();
	}
	return 1;
}
int recomp_hook_senran_sub_call18(Cpu *c) { /* fn_810533ca, 1=skip */
	if (senran_grow_off()) return 0;
	if (senran_sub_consumer_bad(c->r[0], (int32_t)c->r[1], 0x18u,
	                            "fn_810533ca")) {
		c->r[0] = 0; return 1;
	}
	return 0;
}
int recomp_hook_senran_sub_call10(Cpu *c) { /* fn_81053048, 1=skip */
	if (senran_grow_off()) return 0;
	return senran_sub_consumer_bad(c->r[0], (int32_t)c->r[1], 0x10u,
	                               "fn_81053048");
}
/* unload/destruct fn_8104faf6 blx's every array element's vtable;
 * an undeployed descriptor (prev-session lr 0x8104fbb5) must be
 * cleared, not destructed. Bases are kept for reuse when valid. */
int recomp_hook_senran_cat_unload_guard(Cpu *c) { /* fn_8104faf6, 1=skip */
	if (senran_grow_off()) return 0;
	const uint32_t entry = senran_chunk_entry(c->r[0]);
	if (!entry || !(RD32(entry + 0x10u) & 4u)) return 0;
	static const uint32_t arrays[] = {0x38u, 0x3cu, 0x40u,
	                                  0x44u, 0x48u, 0x4cu};
	int bad = 0;
	for (unsigned i = 0; i < sizeof arrays / sizeof *arrays; i++) {
		const uint32_t base = RD32(entry + arrays[i]);
		if (base && !senran_ptr_ok(base)) bad = 1;
	}
	if (!bad) return 0;
	fprintf(stderr, "    joint-grow cat-guard unload file=%#x "
	        "tmd=%#x sub=%#x arena70=%#x arena74=%#x "
	        "(undeployed descriptor cleared, no destruct blx)\n",
	        c->r[0], RD32(entry + 0x38u), RD32(entry + 0x3cu),
	        RD32(entry + 0x70u), RD32(entry + 0x74u));
	senran_grow_flush();
	for (uint32_t off = 0x20u; off <= 0x4cu; off += 4u)
		WR32(entry + off, 0);
	if (!senran_ptr_ok(RD32(entry + 0x70u))) WR32(entry + 0x70u, 0);
	if (!senran_ptr_ok(RD32(entry + 0x74u))) WR32(entry + 0x74u, 0);
	if (!senran_ptr_ok(RD32(entry + 0x18u))) WR32(entry + 0x18u, 0);
	WR32(entry + 0x10u, RD32(entry + 0x10u) & ~4u);
	return 1;
}

/* ---- v162 part-create / size-calc vtable guards ----
 * fn_810f1622(owner, index, desc, flag) constructs part
 * sb = [owner+0x28] + index*0x188 and unconditionally calls
 * virtuals on [sb+0xc4] (vtable+8, +0x80), [sb+0xc0] (+8) and
 * [sb+0xc8] (+0x10); prev gen2 second Mulai crashed at
 * vtable+0x80=0 (lr 0x810f19a1) after blend 136/67, before
 * SetScript. fn_810f11e2(desc) size-calc calls [[desc+4]]
 * vtable+0x18 when [desc+4]!=0; reopen crashed there
 * (lr 0x810f1265) after the EMPTY id21 fallback. A broken
 * part is skipped/zeroed with a log instead of call to 0;
 * return values are ignored by every fn_810f1622 caller. */
static uint32_t senran_vtbl_entry(uint32_t obj, uint32_t off) {
	/* v164: offset-like garbage (0x1e70, 0x34c9e0) and float-like
	 * vtbl words (0x3f800000) are not objects/vtables: return 0
	 * without dereferencing them. */
	if (!senran_ptr_ok(obj)) return 0;
	const uint32_t vtbl = RD32(obj);
	if (!senran_ptr_ok(vtbl) && !senran_code_ptr_ok(vtbl))
		return 0;
	const uint32_t entry = RD32(vtbl + off);
	return senran_code_ptr_ok(entry) ? entry : 0;
}
int recomp_hook_senran_part_create_guard(Cpu *c) { /* fn_810f1622, 1=skip */
	if (senran_grow_off()) return 0;
	const uint32_t owner = c->r[0], desc = c->r[2];
	const int32_t index = (int32_t)c->r[1];
	if (!senran_ptr_ok(owner) || !senran_ptr_ok(desc) ||
	    index < 0 || index > 4096) {
		senran_ptr_refused("part-create owner/desc", owner, desc);
		return 1;
	}
	const uint32_t parts = RD32(owner + 0x28u);
	if (!senran_ptr_ok(parts)) {
		senran_ptr_refused("part-create parts", owner, parts);
		return 1;
	}
	const uint32_t sb = parts + (uint32_t)index * 0x188u;
	const uint32_t o_c0 = RD32(sb + 0xc0u), o_c4 = RD32(sb + 0xc4u);
	const uint32_t o_c8 = RD32(sb + 0xc8u);
	const uint32_t e_c4_8 = senran_vtbl_entry(o_c4, 8u);
	const uint32_t e_c0_8 = senran_vtbl_entry(o_c0, 8u);
	const uint32_t e_c4_80 = senran_vtbl_entry(o_c4, 0x80u);
	const uint32_t e_c8_10 = senran_vtbl_entry(o_c8, 0x10u);
	if (e_c4_8 && e_c0_8 && e_c4_80 && e_c8_10) return 0;
	fprintf(stderr, "    joint-grow part-guard SKIP fn_810f1622 owner=%#x "
	        "index=%d desc=%#x part=%#x c0=%#x(vt+8=%#x) c4=%#x(vt+8=%#x "
	        "vt+80=%#x) c8=%#x(vt+10=%#x) ra=%#x (broken part skipped, "
	        "no call to 0)\n",
	        owner, index, desc, sb, o_c0, e_c0_8, o_c4, e_c4_8,
	        e_c4_80, o_c8, e_c8_10, c->r[14]);
	senran_grow_flush();
	return 1;
}
int recomp_hook_senran_part_size_guard(Cpu *c) { /* fn_810f11e2, 1=skip */
	if (senran_grow_off()) return 0;
	const uint32_t desc = c->r[0];
	if (!senran_ptr_ok(desc)) {
		senran_ptr_refused("part-size desc", desc, c->r[14]);
		c->r[0] = 0; return 1;
	}
	if (!RD32(desc)) {
		fprintf(stderr, "    joint-grow part-guard size0 fn_810f11e2 "
		        "desc=%#x tmd=0 sub=%#x ra=%#x (size 0, no call to 0)\n",
		        desc, RD32(desc + 4u), c->r[14]);
		senran_grow_flush();
		c->r[0] = 0;
		return 1;
	}
	const uint32_t tmd = RD32(desc);
	if (!senran_ptr_ok(tmd)) {
		/* v165: tmd=0x20 undeployed CAT descriptor; sizing
		 * from low guest memory built the garbage part pool
		 * (heads-only). Size 0, original never runs. */
		fprintf(stderr, "    joint-grow part-guard size0 fn_810f11e2 "
		        "desc=%#x tmd=%#x sub=%#x ra=%#x (offset-like tmd, "
		        "no size from undeployed descriptor)\n",
		        desc, tmd, RD32(desc + 4u), c->r[14]);
		senran_grow_flush();
		c->r[0] = 0;
		return 1;
	}
	const uint32_t sub = RD32(desc + 4u);
	if (sub && !senran_vtbl_entry(sub, 0x18u)) {
		/* v164 log: tmd/sub offset-like = chunk entry
		 * +0x38/+0x3c unrelocated (lender base 0); do not
		 * deref sub as an object to print its vtbl. Size
		 * behaviour unchanged (zero sub, original runs):
		 * returning a guessed size could undersize the
		 * part pool worse than the current garbage size. */
		fprintf(stderr, "    joint-grow part-guard zero-sub fn_810f11e2 "
		        "desc=%#x tmd=%#x sub=%#x vt+18=0 ra=%#x "
		        "(descriptor garbage, sub-object dropped, size without it)\n",
		        desc, RD32(desc), sub, c->r[14]);
		senran_grow_flush();
		WR32(desc + 4u, 0);
	}
	return 0;
}
