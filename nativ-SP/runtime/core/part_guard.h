/* v171 part-create guard logic (fn_810f1622), header-only/host-testable.
 * Part stride 0x188; owner+0x24 count, owner+0x28 parts array.
 * The game calls [part+0xc4] vtable+8 and +0x80, [part+0xc0]
 * vtable+8, [part+0xc8] vtable+0x10 with no null checks
 * (crash lr 0x810f19a1 = the +0x80 call with c4==0, r0=0).
 * A part is healthy only when owner/desc/parts and the three
 * sub-objects are plausible guest pointers, their vtables sit
 * in the code/data range, and every virtual entry the function
 * will call is a Thumb code pointer. Anything else is skipped
 * by the hook instead of calling address 0.
 *
 * v172 (log v171 gen2 Ikaruga vs Sayuri, crash call-to-0
 * lr 0x810f4e8f): the v171 guard skipped part-create for three
 * fresh owners whose parts array was still 0 (count 2/4/6,
 * desc on stack), then the caller used the unbuilt part through
 * fn_810f4e74(owner,index,arg) = [[parts+index*0x188]+0xb8]
 * vtable+0xa8 with no null check (its sibling fn_810f4e90 does
 * cbz-check the object and returns -1).  Guarding only the
 * constructor moves the crash to the first accessor, so the
 * whole accessor family that dereferences a part sub-object
 * virtual (fn_810f4c8e/4cfc/4d20/4d46/4d6c/4d92/4e60/4e74/4e90)
 * and the size-calc fn_810f11e2(desc) are validated here too.
 * fn_810f11e2 dereferences [desc] (+0xbc/+0xc0) unconditionally
 * and calls [[desc+4]] vtable+0x18 when [desc+4]!=0, so desc
 * contents are validated, not just the desc pointer (the v162
 * joint-grow guard proved the same contract; that engine stays
 * off, this is the plain guard only).
 *
 * Heap range is the real guest heap: main.c GUEST_HEAP
 * 0x10000000..GUEST_HEAP_END 0x80000000.  The v171 ceiling
 * 0x30000000 would have skipped healthy parts once allocations
 * crossed it (log v171 already had owners at 0x2c893a58 and
 * SceLibcMalloc blocks at 0x2c900000..0x2cf00000). */
#ifndef PART_GUARD_H
#define PART_GUARD_H
#include <stdint.h>

enum {
	PART_GUARD_OK = 0,
	PART_GUARD_OWNER,      /* owner bukan pointer guest */
	PART_GUARD_DESC,       /* desc bukan pointer guest */
	PART_GUARD_DESC_TMD,   /* [desc] kosong/sampah: 11e2 deref tanpa cek */
	PART_GUARD_DESC_SUB,   /* [desc+4] ada tapi vtable+0x18 bukan fungsi */
	PART_GUARD_COUNT,      /* count 0 / >512 / index di luar count */
	PART_GUARD_PARTS,      /* parts array kosong/sampah (akar gen2 v171) */
	PART_GUARD_SUBOBJ,     /* c0/c4/c8 atau obj accessor kosong/sampah */
	PART_GUARD_VTABLE,     /* vtable di luar range code/data */
	PART_GUARD_ENTRY       /* entri virtual bukan pointer Thumb code */
};
static inline const char *part_guard_reason_name(int reason) {
	switch (reason) {
	case PART_GUARD_OK: return "ok";
	case PART_GUARD_OWNER: return "owner-bukan-pointer";
	case PART_GUARD_DESC: return "desc-bukan-pointer";
	case PART_GUARD_DESC_TMD: return "desc-tmd-kosong";
	case PART_GUARD_DESC_SUB: return "desc-sub-vtable-rusak";
	case PART_GUARD_COUNT: return "index-count-rusak";
	case PART_GUARD_PARTS: return "parts-array-kosong";
	case PART_GUARD_SUBOBJ: return "subobj-kosong";
	case PART_GUARD_VTABLE: return "vtable-rusak";
	case PART_GUARD_ENTRY: return "entry-virtual-rusak";
	default: return "?";
	}
}

static inline int part_guard_ptr_ok(uint32_t a) {
	return a && !(a & 3u) &&
	       ((a >= 0x10000000u && a < 0x80000000u) ||   /* guest heap/stack */
	        (a >= 0x80000000u && a < 0x84000000u));    /* code/data */
}
static inline int part_guard_vt_ok(uint32_t a) {
	return a && !(a & 3u) && a >= 0x80000000u && a < 0x84000000u;
}
static inline int part_guard_fn_ok(uint32_t a) {
	return (a & 1u) && (a & ~1u) >= 0x81000000u && (a & ~1u) < 0x84000000u;
}

/* desc contents for fn_810f11e2 / fn_810f1622: [desc]=tmd must be a
 * plausible pointer (deref +0xbc/+0xc0 unchecked); [desc+4]=sub may
 * be 0, otherwise its vtable+0x18 entry must be a code pointer.
 * sub_entry is 0 when sub==0 or unreadable.  Returns PART_GUARD_*. */
static inline int part_guard_desc_reason(uint32_t desc, uint32_t tmd,
                                         uint32_t sub, uint32_t sub_entry) {
	if (!part_guard_ptr_ok(desc)) return PART_GUARD_DESC;
	if (!part_guard_ptr_ok(tmd)) return PART_GUARD_DESC_TMD;
	if (sub && !part_guard_fn_ok(sub_entry)) return PART_GUARD_DESC_SUB;
	return PART_GUARD_OK;
}

static inline int part_guard_reason(uint32_t owner, uint32_t index,
                                uint32_t desc, uint32_t count,
                                uint32_t parts, uint32_t c0, uint32_t c4,
                                uint32_t c8, uint32_t vt0, uint32_t vt4,
                                uint32_t vt8, uint32_t e_c0_8,
                                uint32_t e_c4_8, uint32_t e_c4_80,
                                uint32_t e_c8_10) {
	if (!part_guard_ptr_ok(owner)) return PART_GUARD_OWNER;
	if (!part_guard_ptr_ok(desc)) return PART_GUARD_DESC;
	if (!count || count > 512 || index >= count) return PART_GUARD_COUNT;
	if (!part_guard_ptr_ok(parts)) return PART_GUARD_PARTS;
	if (!part_guard_ptr_ok(c0) || !part_guard_ptr_ok(c4) ||
	    !part_guard_ptr_ok(c8))
		return PART_GUARD_SUBOBJ;
	if (!part_guard_vt_ok(vt0) || !part_guard_vt_ok(vt4) ||
	    !part_guard_vt_ok(vt8))
		return PART_GUARD_VTABLE;
	if (!part_guard_fn_ok(e_c0_8) || !part_guard_fn_ok(e_c4_8) ||
	    !part_guard_fn_ok(e_c4_80) || !part_guard_fn_ok(e_c8_10))
		return PART_GUARD_ENTRY;
	return PART_GUARD_OK;
}
static inline int part_guard_ok(uint32_t owner, uint32_t index,
                                uint32_t desc, uint32_t count,
                                uint32_t parts, uint32_t c0, uint32_t c4,
                                uint32_t c8, uint32_t vt0, uint32_t vt4,
                                uint32_t vt8, uint32_t e_c0_8,
                                uint32_t e_c4_8, uint32_t e_c4_80,
                                uint32_t e_c8_10) {
	return part_guard_reason(owner, index, desc, count, parts, c0, c4,
	                         c8, vt0, vt4, vt8, e_c0_8, e_c4_8,
	                         e_c4_80, e_c8_10) == PART_GUARD_OK;
}

/* Part accessor family (fn_810f4c8e..fn_810f4e90): obj is the
 * sub-object the accessor will dereference ([part+0xb8] for
 * 4e60/4e74/4e90, [part+0xc4] for 4c8e/4cfc, [part+0xcc] for the
 * vec getters 4d20/4d46/4d6c/4d92), vt=[obj], entry=[vt+off]
 * (dummy code pointer for 4e60, which only reads [obj+0xc0]). */
static inline int part_guard_accessor_reason(uint32_t owner, uint32_t index,
                                uint32_t count, uint32_t parts,
                                uint32_t obj, uint32_t vt, uint32_t entry) {
	if (!part_guard_ptr_ok(owner)) return PART_GUARD_OWNER;
	if (!count || count > 512 || index >= count) return PART_GUARD_COUNT;
	if (!part_guard_ptr_ok(parts)) return PART_GUARD_PARTS;
	if (!part_guard_ptr_ok(obj)) return PART_GUARD_SUBOBJ;
	if (!part_guard_vt_ok(vt)) return PART_GUARD_VTABLE;
	if (!part_guard_fn_ok(entry)) return PART_GUARD_ENTRY;
	return PART_GUARD_OK;
}
#endif

/* v175 diagnostik lifecycle owner/part (log v174 gen2
 * Yozakura/Hanabi call-to-0 lr81106887): fn_81106706 mengalokasi
 * buffer parts, fn_810f1328 memasangnya ke owner, lalu
 * fn_810f1622 membangun part; sesudah itu [owner] vtable dibaca
 * dan entry +0x108 dipanggil. Register crash menunjukkan owner
 * berada di dalam rentang buffer parts, jadi konstruksi part
 * dapat menimpa vptr owner. Helper ini hanya membuktikan
 * overlap untuk log; hook tidak melewati konstruktor sehat
 * dan tidak meneruskan objek rusak setengah jadi. */
static inline int part_guard_owner_parts_overlap(uint32_t owner,
                                                 uint32_t parts,
                                                 uint32_t count) {
	if (!part_guard_ptr_ok(owner) || !part_guard_ptr_ok(parts) ||
	    !count || count > 512)
		return 0;
	const uint64_t begin = parts;
	const uint64_t end = begin + (uint64_t)count * 0x2f0u; /* fn_810f1328 memset stride */
	return owner >= begin && owner < end;
}

/* v177 relokasi buffer parts fn_810f1328 (log v176 dua sesi
 * gen2 crash lr81106887): decode fn_81106706 membuktikan urutan
 * alloc pool2 fn_810575e6 -> [owner+0x178]=buffer ->
 * fn_810f1328(owner,desc1,buffer,size1) memset count*0x2f0 ->
 * fn_810f1622(owner,0,desc2,buffer+size1) -> lr=[owner] ->
 * blx [lr+0x108]. Buffer pool menimpa owner (owner=buffer+0xf0
 * kedua sesi): memset menolkan owner+0..0x200, konstruksi part
 * di fn_810f1622 menulis ulang part+0xf0=0 sesudah hook
 * part-create, jadi restore vptr v176 di entry part-create
 * tertimpa lagi (r2=0 saat blx; entry108 kelas ini pun stub
 * 0x812d6871). Fix lifecycle: di entry fn_810f1328 SEBELUM
 * memset, bila buffer menimpa objek owner (ukuran objek
 * 0x9a8 dari konstruktor fn_81106926 memset owner+8 0x9a0),
 * alokasi pengganti dari pool yang sama, blok menimpa
 * dibiarkan teralokasi (leak disengaja: memori owner hidup,
 * mengembalikannya ke free-list mengulang crash), r2/r6
 * pemanggil + [owner+0x178] diarahkan ke pengganti. Hanya
 * pemanggil ra 0x81106803 (fn_81106706) yang layout
 * desc2=desc1+0x20 dan r6=buffer terbukti. */
#define PART_GUARD_OWNER_SIZE 0x9a8u
static inline int part_guard_ranges_overlap(uint32_t a, uint32_t asz,
                                            uint32_t b, uint32_t bsz) {
	if (!a || !b || !asz || !bsz) return 0;
	const uint64_t a0 = a, a1 = a0 + asz, b0 = b, b1 = b0 + bsz;
	return a0 < b1 && b0 < a1;
}
static inline int part_guard_relocate_parts(uint32_t ra, uint32_t owner,
                                            uint32_t buffer, uint32_t size) {
	return ra == 0x81106803u && part_guard_ptr_ok(owner) &&
	       part_guard_ptr_ok(buffer) && size &&
	       part_guard_ranges_overlap(owner, PART_GUARD_OWNER_SIZE,
	                                 buffer, size);
}

/* v176 jaring diagnostik sempit fn_81106706: hanya pemanggil
 * ra 0x81106837, vptr owner sudah 0, dan buffer parts terbukti
 * menimpa owner. Kelas owner di ra itu vptr aslinya
 * 0x813ed6bc, entry +0x108 = 0x810f591d. Field lain yang ikut
 * tertimpa memset tidak dipulihkan; ini membuktikan overlap
 * penyebab langsung, bukan klaim lifecycle pool beres. */
static inline int part_guard_restore_owner_vptr(uint32_t ra,
                                                uint32_t owner,
                                                uint32_t ownervt,
                                                uint32_t parts,
                                                uint32_t count) {
	return ra == 0x81106837u && ownervt == 0 &&
	       part_guard_owner_parts_overlap(owner, parts, count);
}

/* v179 akar crash gen2 log v178 (call-to-0 lr81107231 di
 * fn_81106f60, entry array joint=7 sesudah empat part-relocate
 * guest-malloc berhasil): pool fn_810575e6(type,align,size)
 * memakai lender fn_812241ac dengan descriptor statis
 * 0x81827150+type*0x10014; tabel node-nya hanya 4096 entri
 * (node i di desc+0xc+i*0x10, addr di +8). Bila tabel penuh,
 * jalur alloc fn_8122421c/812242a6/812242f6/81224442/812244a6/
 * 812244f6 tetap menulis node 0 (str [prev+4]=0, list head
 * dikorupsi) lalu mengembalikan blok yang menimpa alokasi
 * hidup -- buffer parts sama 0x15c68ea0 untuk empat owner dan
 * array joint tertimpa adalah gejalanya, bukan akar terpisah.
 * Dressing+gen1 menghabiskan node; gen2 alloc pertama yang
 * melewati 4096 mengorupsi allocator untuk sisa proses.
 * Fix: sebelum tabel penuh (ambang 4032, margin 64 node),
 * alloc pool dialihkan ke guest debug malloc + registry
 * pool-free yang sudah ada; list lender tidak pernah penuh.
 * Descriptor tidak bisa diperbesar (statis, pool berikut
 * menempel di +0x10014). */
#define PART_GUARD_POOL_DESC_BASE 0x81827150u
#define PART_GUARD_POOL_DESC_STRIDE 0x10014u
#define PART_GUARD_POOL_NODES 4096
#define PART_GUARD_POOL_NODE_THRESHOLD 4032
static inline uint32_t part_guard_pool_desc(uint32_t type) {
	return PART_GUARD_POOL_DESC_BASE + type * PART_GUARD_POOL_DESC_STRIDE;
}
static inline int part_guard_pool_type_ok(uint32_t type) {
	return type < 16u;
}
static inline int part_guard_pool_should_redirect(int used_nodes) {
	return used_nodes >= PART_GUARD_POOL_NODE_THRESHOLD;
}

/* v182 Miyabi botak Ruang Ganti (log v180 13:50:53, patch OFF +
 * Miyabi ON tetap botak, patch OFF + Miyabi OFF aman; hr01_L sama
 * sejak v0.9.6 dan dulu rambut tampil): sesudah serve wajah H +
 * hr01_L Miyabi, part preview index6/7 count44 berulang diskip
 * desc-tmd-kosong tmd=0x20 sub=0x91c90 desc14=1 desc16=-1,
 * padahal c0/c4/c8 + vtable sehat. Descriptor placeholder belum
 * ter-deploy (tmd/sub offset arena, bukan pointer), tetapi
 * part-nya sendiri sah: melewati konstruktor fn_810f1622
 * meninggalkan part preview tidak terbangun. Konstruktor TIDAK
 * boleh jalan apa adanya: ia deref [tmd+0xbc/+0xc0] dan blx
 * [[desc+4]] vtable+0x18 tanpa cek, sama seperti size-calc
 * fn_810f11e2. Jadi placeholder yang persis pola log ini saja
 * yang dikenali di sini; hook mengganti [desc] dengan dummy TMD
 * nol guest (count [dummy+0xbc/+0xc0]=0, bentuk part kosong yang
 * sah) dan [desc+4]=0 sebelum konstruktor asli jalan, dan
 * size-calc eksternal dijalankan di atas desc tersanitasi yang
 * sama lalu desc dipulihkan (ukuran dari formula asli dengan
 * count 0, bukan tebakan, bukan deref 0x20). Di luar pola persis
 * ini guard tidak berubah: parts kosong/subobj rusak/descriptor
 * sampah Free Battle gen2/gen3 tetap ditolak. Ini bukan klaim
 * botak beres; log placeholder-dressing + tes HP yang membuktikan. */
#define PART_GUARD_PLACEHOLDER_TMD 0x20u
#define PART_GUARD_PLACEHOLDER_SUB 0x91c90u
#define PART_GUARD_PLACEHOLDER_TMD_SIZE 0x1000u
/* v185 dressing force-close v184: dummy nol bukan objek sah.
 * Consumer c0 fn_8105a2f8 memanggil virtual [[tmd]+0x1c] lalu
 * +0x54; vtable nol -> call to 0 lr 0x8105a317, r0=dummy.
 * Dummy kini objek kosong sah: [dummy]=vtable guest di
 * dummy+0x400, 64 entry semua fn_810f4e3c (movs r0,#0; bx lr,
 * ada di dispatch recomp), count +0xbc/+0xc0 tetap 0. */
#define PART_GUARD_PLACEHOLDER_VTABLE_OFF 0x400u
#define PART_GUARD_PLACEHOLDER_VTABLE_ENTRIES 64u
#define PART_GUARD_PLACEHOLDER_RET0 0x810f4e3du
static inline uint32_t part_guard_placeholder_dummy_word(uint32_t dummy,
                                                         uint32_t off) {
	if (off == 0) return dummy + PART_GUARD_PLACEHOLDER_VTABLE_OFF;
	if (off >= PART_GUARD_PLACEHOLDER_VTABLE_OFF &&
	    off < PART_GUARD_PLACEHOLDER_VTABLE_OFF +
	              PART_GUARD_PLACEHOLDER_VTABLE_ENTRIES * 4u)
		return PART_GUARD_PLACEHOLDER_RET0;
	return 0;
}
static inline int part_guard_placeholder_desc(uint32_t desc, uint32_t tmd,
                                              uint32_t sub, int desc14,
                                              int desc16) {
	return part_guard_ptr_ok(desc) &&
	       tmd == PART_GUARD_PLACEHOLDER_TMD &&
	       sub == PART_GUARD_PLACEHOLDER_SUB &&
	       desc14 == 1 && desc16 == -1;
}
/* Size-calc eksternal dressing saja (ra log v180); pemanggil
 * internal fn_810f1622 (ra 0x810f172b) tidak perlu: desc sudah
 * tersanitasi hook part-create sebelum konstruktor jalan. */
static inline int part_guard_placeholder_size(uint32_t ra, uint32_t desc,
                                              uint32_t tmd, uint32_t sub,
                                              int desc14, int desc16) {
	return (ra == 0x810ec361u || ra == 0x810ed157u) &&
	       part_guard_placeholder_desc(desc, tmd, sub, desc14, desc16);
}
/* Part-create dressing saja: ra + ownervt + index/count + vtable
 * persis log v180, dan subobjek/entry wajib sehat penuh
 * (part_guard_reason OK) -- placeholder dengan parts kosong atau
 * subobjek rusak tetap diskip seperti crash gen2. */
static inline int part_guard_placeholder_create(
		uint32_t ra, uint32_t ownervt, uint32_t owner,
		uint32_t index, uint32_t desc, uint32_t count,
		uint32_t parts, uint32_t c0, uint32_t c4, uint32_t c8,
		uint32_t vt0, uint32_t vt4, uint32_t vt8,
		uint32_t e_c0_8, uint32_t e_c4_8, uint32_t e_c4_80,
		uint32_t e_c8_10, uint32_t tmd, uint32_t sub,
		int desc14, int desc16) {
	return ra == 0x810ed173u && ownervt == 0x813f4d68u &&
	       (index == 6u || index == 7u) && count == 44u &&
	       vt0 == 0x813de9e4u && vt4 == 0x813deb30u &&
	       vt8 == 0x81405cb8u &&
	       part_guard_placeholder_desc(desc, tmd, sub, desc14, desc16) &&
	       part_guard_reason(owner, index, desc, count, parts,
	                         c0, c4, c8, vt0, vt4, vt8,
	                         e_c0_8, e_c4_8, e_c4_80, e_c8_10) ==
	               PART_GUARD_OK;
}

/* vc233 Free Battle gen2 (log 2026-12-23 12.19, dua sesi pola
 * sama): visibility setter part fn_810f5fee(owner,index,byte)
 * call-to-0 lr 0x810f6097, r5=cast type2 param50 (zako yang
 * descriptor-nya disuppress sesi), index0, byte0. Decode fn:
 * flag part byte0 bit1=visible sekarang, bit0=terbangun
 * (fn_810f1622 orr #1; fn_810f1328 install bics #1). Jalur
 * crash hanya bila bit1 != byte, [owner+0x18]==0, bit0==1:
 * lalu blx [[part+0xc4]] vtable+0x64 tanpa cek, disusul
 * +0x48/+0x50 (hide) atau fn_810f2238 + +0x64/+0x44 (show).
 * Vtable c4 sehat 0x813deb30 entry+0x64=0x8120c685, jadi
 * entry 0 berarti c4 null / vptr-nya nol (subobjek mati,
 * mis. sisa generasi sebelumnya), bukan vtable kelas rusak.
 * Guard keluarga yang sama v172: part sehat tidak disentuh;
 * part yang virtual-nya tidak sah tidak dipanggil, flag
 * dibersihkan bit0=0 + bit1=byte (persis jalur flag-saja
 * guest 0x810f6070, dan panggilan berikutnya aman karena
 * bit0=0 membuat guest sendiri melewati virtual). */
static inline int part_guard_visibility_reason(
		uint32_t owner, uint32_t index, uint32_t count,
		uint32_t parts, int flag, int owner18, int want,
		uint32_t c4, uint32_t vt4, uint32_t e64,
		uint32_t e44, uint32_t e48, uint32_t e50) {
	if (!part_guard_ptr_ok(owner)) return PART_GUARD_OWNER;
	if (!count || count > 512 || index >= count) return PART_GUARD_COUNT;
	if (!part_guard_ptr_ok(parts)) return PART_GUARD_PARTS;
	/* Jalur guest yang tidak memanggil virtual sama sekali:
	 * visible sudah sama, owner+0x18 terisi, atau part belum
	 * terbangun (bit0=0). Biarkan fn asli jalan persis. */
	if (((flag >> 1) & 1) == (want & 1)) return PART_GUARD_OK;
	if (owner18) return PART_GUARD_OK;
	if (!(flag & 1)) return PART_GUARD_OK;
	if (!part_guard_ptr_ok(c4)) return PART_GUARD_SUBOBJ;
	if (!part_guard_vt_ok(vt4)) return PART_GUARD_VTABLE;
	if (!part_guard_fn_ok(e64)) return PART_GUARD_ENTRY;
	if ((want & 1) && !part_guard_fn_ok(e44)) return PART_GUARD_ENTRY;
	if (!(want & 1) && (!part_guard_fn_ok(e48) ||
	                    !part_guard_fn_ok(e50)))
		return PART_GUARD_ENTRY;
	return PART_GUARD_OK;
}
static inline int part_guard_visibility_flag_sanitized(int flag, int want) {
	return (flag & ~3) | ((want & 1) << 1);   /* bit0=0, bit1=want */
}
