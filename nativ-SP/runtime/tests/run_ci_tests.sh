#!/bin/bash
# The runtime tests that need no game, no window, no SDL and no GPU: each is built with the line README.md gives for it
# and run; any compile error or non-zero exit fails the run. Used by .github/workflows/release.yml on Linux; runs the
# same on any Linux or WSL shell:  bash runtime/tests/run_ci_tests.sh
# Left out: tests that need SDL3 (camera, dlg_term, sysmodule, vcount, pad_bind, menu_pad, savedlg_pad), macOS-only
# mtl_archive_test, and tests without a documented build line.
set -u
cd "$(dirname "$0")"
INC="-I ../core -I ../gfx -I ../audio -I ../media -I ../input -I ../net -I ../ui -I ../platform -I ../debug -I ../../recompiler -I ../.."
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
CF="-O1 -g -Wall -Wno-unused-function"
fail=0

run() {  # run <name> <compile args...>
	local name="$1"; shift
	if ! cc "$@" -o "$OUT/$name" >"$OUT/$name.cc.log" 2>&1; then
		echo "FAIL $name (compile)"; sed 's/^/    /' "$OUT/$name.cc.log" | tail -20; fail=$((fail + 1)); return
	fi
	if "$OUT/$name" >"$OUT/$name.log" 2>&1; then
		echo "ok   $name: $(tail -1 "$OUT/$name.log")"
	else
		echo "FAIL $name (exit $?)"; sed 's/^/    /' "$OUT/$name.log" | tail -30; fail=$((fail + 1))
	fi
}

run kernel_test       $CF -D_GNU_SOURCE $INC kernel_test.c ../core/thread_place.c -lpthread -lm
run timer_test        $CF -D_GNU_SOURCE $INC timer_test.c ../core/thread_place.c ../debug/waitstats.c -lpthread -lm
run guestwatch_test   $CF $INC guestwatch_test.c ../gfx/guestwatch.c ../platform/platform_posix.c -lpthread -ldl
run input_rec_test    $CF $INC input_rec_test.c ../gfx/input_rec.c
run gesture_test      $CF $INC -I .. gesture_test.c -lm -lpthread
run jpeg_test         $CF $INC jpeg_test.c
run metrics_test      -O1 -g -Wall -Wno-unused-function -I ../core -I ../platform metrics_test.c ../platform/platform_posix.c -lpthread -ldl
run stubret_test      -O1 -g -Wall $INC stubret_test.c
run memblock_budget_test -O1 -g -Wall -I ../core memblock_budget_test.c
run view_swz_test     -O1 -g -Wall -I ../gfx view_swz_test.c
run view_u16_test     -O1 -g -Wall -I ../gfx view_u16_test.c -lm
run target_rows_test  -O1 -g -Wall -I ../gfx target_rows_test.c
run pass_count_test   -O1 -g -Wall -I ../gfx pass_count_test.c
run rame_census_test  -O1 -g -Wall -Wextra -I ../gfx rame_census_test.c
run timing_gate_test  -O1 -g -Wall -Wextra -I ../gfx timing_gate_test.c
run frame_rates_fast_test -O1 -Wall -I ../ui frame_rates_fast_test.c
run audiodec_test     -O1 -g -Wall -D_GNU_SOURCE $INC audiodec_test.c ../../third_party/libatrac9/*.c -lpthread -lm
run codec_engine_test $CF $INC codec_engine_test.c -lpthread
run audio_pace_test   -O1 -g -Wall audio_pace_test.c
run cri_audit_test    -O1 -g -Wall cri_audit_test.c
run hle_small_test    -O1 -g -Wall -I ../core hle_small_test.c
run gxm_instance_test -O1 -g -Wall -I ../gfx gxm_instance_test.c
run dump_fit_test     -O1 -g -Wall -I ../ui dump_fit_test.c
run intro_skip_test   -O1 -g -Wall -I ../ui intro_skip_test.c
run kb_bind_test      -O1 -g -Wall -I ../ui kb_bind_test.c -lm
run pad_rows_test     -O1 -g -Wall -I ../ui pad_rows_test.c ../ui/ui_text.c -lm
run stick_curve_test  -O1 -g -Wall -I ../ui stick_curve_test.c -lm
run gaps_test         -O1 -g -w -D_GNU_SOURCE $INC gaps_test.c -lm -lpthread -Wl,--unresolved-symbols=ignore-all   # GAPS-01 (usse.c's guest-memory helpers stay unresolved: decode_one never reaches them)
run overlay_scale_test -O1 -g -Wall -I ../ui overlay_scale_test.c -lm
run trophy_test       -O1 -g -Wall -I ../core trophy_test.c
run game_lang_test    -O1 -g -Wall -I ../core game_lang_test.c
run target_scale_test -O1 -g -Wall -I ../gfx target_scale_test.c
run render_scale_test -O1 -g -Wall -I ../gfx render_scale_test.c   # main 0.5x/0.75x quarter units, old scales identical
run serial_gap_test -O1 -g -Wall -I ../gfx serial_gap_test.c   # guest/render serial gap counters
run sub3d_test -O1 -g -Wall -I ../gfx sub3d_test.c -lm   # Render 3D saja; sub-1x main never double-cuts
run shadow_ident_test -O1 -g -Wall -I ../gfx shadow_ident_test.c   # srcpix identity at quarter scales
run log_redact_test   -O1 -g -Wall -I ../ui log_redact_test.c
run ui_text_test      -O1 -g -Wall -I ../ui ui_text_test.c ../ui/ui_text.c
run settings_reset_test -O1 -g -Wall -I ../core settings_reset_test.c ../core/settings.c -lpthread
run settings_save_test -O1 -g -Wall -I ../core settings_save_test.c ../core/settings.c -lpthread
# ANDROID-PERF-01: the platform defaults, desktop and Android
CXX_DEF="-x c++ -O1 -g -Wall -I ../core -I ../ui"
run platform_defaults_test         $CXX_DEF platform_defaults_test.cpp -lstdc++
run platform_defaults_android_test $CXX_DEF -D__ANDROID__ platform_defaults_test.cpp -lstdc++
run sysinfo_test      -O1 -g -Wall -I ../ui sysinfo_test.c
run cdlg_test         -O1 -g -Wall -I ../core cdlg_test.c
run gfx_async_test   -O1 -g -Wall -Wno-unused-function -Wno-unknown-pragmas -D_GNU_SOURCE $INC gfx_async_test.c -lpthread   # DECKPERF-02: the renderer draw worker
run imedlg_test       -O1 -g -Wall -I ../core imedlg_test.c ../core/imedlg.c -lpthread
run addcont_test      -O1 -g -Wall -I ../core addcont_test.c
run joint_grow_test -fsanitize=address,undefined -fno-sanitize-recover=all -g -Wall -Wextra -Werror joint_grow_test.c   # Kurumi spawn ptr-guard/hair-drive (v164)
run freebattle_audit_test $CF -I ../core freebattle_audit_test.c -lpthread
run freebattle_session_test $CF -I ../core freebattle_session_test.c -lpthread
run freebattle_ui_test $CF -I ../ui freebattle_test.c -lpthread
run fb_avatar_test -O1 -g -Wall -Wno-unused-function -I ../ui fb_avatar_test.c   # avatar Free Battle dari Ui/chr_icon.cat runtime
run kurumi_body_test $CF -I ../core kurumi_body_test.c -lpthread
run yoruichi_frantic_test -O1 -g -Wall -Wextra -Werror -I ../core yoruichi_frantic_test.c   # Frantic engine Yoruichi/Ryofu keputusan+lifecycle
run mods_classify_test $CXX_DEF mods_classify_test.cpp -lstdc++   # v185 hierarki MODS Umum/Karakter/Kostum/Lainnya
run modload_test -O1 -g -Wall -Wno-unused-function -I ../core -I ../../recompiler modload_test.c
run cheats_test       -O1 -g -Wall -I ../core cheats_test.c
run part_guard_test -O1 -g -Wall -I ../core part_guard_test.c   # v171 part-create guard
run cat_arena_test -O1 -g -Wall -Wextra -Werror -I ../core cat_arena_test.c   # Miyabi botak dressing: arena CAT lender-fail deploy
run freebattle_camera_test $CF -I ../core freebattle_camera_test.c -lpthread   # v174 kamera basi gen2 + brain near-miss
run repatch_test      -O1 -g -Wall -I ../core repatch_test.c -lpthread   # REPATCH-01 (python3: the layering step)
run dlc_stagec_test   -O1 -g -Wall -I ../core dlc_stagec_test.c   # v194 DLC stage C flag IDs/held
run usse_regsplit_test $CF -D_GNU_SOURCE $INC usse_regsplit_test.c ../gfx/usse.c ../gfx/usse_spirv.c -lm   # ANDROID-PERF-02 (GPU execution: README)
run vk_pcache_test    -O1 -g -Wall vk_pcache_test.c   # ANDROID-PERF-03: the Vulkan pipeline cache file (../platform/sdl-patches)
run gpu_family_test   -O1 -g -Wall -I ../platform/android/driver gpu_family_test.c   # ANDROID-PERF-08: the driver picker's GPU families
run vk_caps_test      -O1 -g -Wall -I ../gfx vk_caps_test.c   # ANDROID-PERF-07: Android Vulkan features and fallbacks (stub devices)
run tex_caps_test     -O1 -g -Wall -I ../gfx tex_caps_test.c   # ANDROID-PERF-06: texture-pack size cap and memory budget
run desc_census_test  -O1 -g -Wall -Wextra -I ../gfx desc_census_test.c   # descriptor-layout census (diagnostic only)
run usse_memo_test    -O1 -g -Wall -Wextra -I ../gfx usse_memo_test.c     # usse_get lookup memo sim (fake guestwatch)
run usse_get_memo_test -O1 -g -Wall -Wno-unused-function -D_GNU_SOURCE $INC usse_get_memo_test.c ../gfx/usse.c ../gfx/guestwatch.c ../platform/platform_posix.c -lm -lpthread -ldl   # memo + real guestwatch

if [ "$fail" -ne 0 ]; then echo "$fail test(s) failed"; exit 1; fi
echo "all runtime tests passed"
