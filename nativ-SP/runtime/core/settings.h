/*
 * User settings, key=value, in two files:
 *  - the shared one, every game's (the player's display, controls, sound, online ID): SDL's pref path
 *    ProjectNativ/Nativ/settings.ini, beside the launcher's own files (RECOMP_SETTINGS_SHARED=path another; "" none).
 *    The launcher's Settings page edits it, and every game's menu.
 *  - the game's own, in the directory it runs from (vitarecomp run: dump/decrypted/<title>/recomp/settings.ini --
 *    the player's, never committed): its own options (game_key in settings.c: fov, view_distance, scenery_detail,
 *    character_detail, skip_mission_intros, private_server, net_redirect, menu_hint_shown), and any shared key it overrides.
 * A key reads from the game's file first, then the shared one, then its consumer's default. Setting a shared key
 * (any game's menu) writes the shared file and drops the game's override of it; a save merges with the file as it
 * is on disk. A scripted run (RECOMP_HEADLESS: test, capture, verify) or RECOMP_SETTINGS reads no shared file. An
 * environment variable named by a key's consumer (RECOMP_RENDER_SCALE, ...) still wins over both, so scripted runs
 * and the gate stay deterministic: a test runs in its own directory, with no settings.ini at all.
 *
 * Keys (consumer, values):
 *   render_scale  gfx_gpu.c   1 | 1.5 | 2..6 (float)    internal resolution (1440x816 at 1.5, 5760x3264 at 6); RECOMP_RENDER_SCALE
 *                                                       wins (Senran v13: the Setup Render choice sets it every
 *                                                       launch, overriding the in-game pick)
 *   render_scale_mode gfx_gpu.c  0 | 1 (default 0)      (Senran v13) 0 full: everything, effects included, at
 *                                                       render_scale; 1 smart/mixed: the 3D world at render_scale,
 *                                                       effects and 2D at 1x. A saved value wins over
 *                                                       RECOMP_MIXED_2D (the Setup Render default); headless, the
 *                                                       env wins. Read at each scene, like render_scale
 *   framegen      window.c    0 | 150 | 200 (def 0)     (Senran v90) frame generation multiplier x100:
 *                                                       150 = 1.5x (30->45), 200 = 2x (30->60, 45->90,
 *                                                       60->120 submitted; panel refresh caps display).
 *                                                       Legacy 1 = 200 at base 30 only. Invalid combos
 *                                                       stay stored but inactive; suspended in movie
 *                                                       fallback. Read every present
 *   effect_scale  gfx_gpu.c   0.5 | 0.75 | 1 (default 1) (Senran v81, superseded v112: a saved value < 1
 *                                                       migrates to effects_mode=1 once in NativActivity)
 *   effects_mode  gfx_gpu.c   0 | 1 | 2 (default 0)     (Senran v112/vc217) 0 Penuh/Full exact, 1 Dikurangi/Reduced
 *                                                       (transparent particle/effect draws at 0.5x scene texels,
 *                                                       all kept; old thinning only as segment fallback),
 *                                                       2 Mati/Off (skip transparent depth-tested effect draws;
 *                                                       2D/UI/HUD kept). RECOMP_EFFECTS_MODE wins. Live
 *   shadow_mode   gfx_gpu.c   0 | 1 | 2 (default 0)     (Senran v112) 0 Asli/Native, 1 Setengah/Half (caster
 *                                                       scene every 2nd frame), 2 Mati/Off (white shadow bind +
 *                                                       caster scene skipped). RECOMP_SHADOW_MODE wins. Live
 *   sub3d_scale   gfx_gpu.c   0 | 1 | 2 (default 0)     (Senran v116) sub-1x 3D layer: 0 off, 1 = 3D at 0.75x
 *                                                       (720x408), 2 = 3D at 0.5x (480x272); UI/HUD/text stays
 *                                                       1x, presented scene stays 960x544 at render scale 1x.
 *                                                       RECOMP_SUB3D_SCALE wins (Maksimal forces 0). Live
 *   freq_test     waitstats.c 0 | 1 (default 1)         (Senran v193, Gintama 4.6) Mode performa: adaptive busy
 *                                                       duty per big core (<4 big 5/10/20%, >=4 big halus maks 8%
 *                                                       ramp+stagger anti-kedip), guard panas/pause; restart
 *   mob_res_pct   gfx_gpu.c   10..100 (default 100)     (vc217 Resolusi mob slider, step 5 in both UIs) EN00/zako
 *                                                       body + geometry-matched outline at pct% of scene texels,
 *                                                       outline kept; main/boss/playable full; 100 = full/off,
 *                                                       no mob layer. RECOMP_MOB_RES_PCT wins (Maksimal/Vita3K-
 *                                                       like force 100). Live
 *   mob_low       gfx_gpu.c   0 | 1 (default 0)         (legacy) while mob_res_pct was never saved: 1 -> 50%,
 *                                                       0/absent -> 100%. UIs keep it in sync (pct < 100) so a
 *                                                       downgrade still renders mobs at 0.5x. RECOMP_MOB_LOW
 *                                                       likewise (1 -> 50, 0 -> 100), below RECOMP_MOB_RES_PCT
 *   mob_low_pct   (legacy)    0..100 (default 100)      kept in saved settings, no longer used or shown
 *   lean_present  post.c      0 | 1 (default 0)         (Senran v81) skip CAS sharpen/Smart Enhance at present;
 *                                                       FXAA (post_aa) still runs. Saved values kept. Read per present
 *   texture_budget_mb (launcher) 160..512 (default 256 on every device; a saved value, incl. 512, wins and is
 *                                                       never force-migrated; Lowest writes 256) (Senran v81) -> RECOMP_GPU_TEX_BUDGET_MB at launch
 *   thread_mode   (launcher)  0..3 (default 0)          (v81/v104/v112) 1 = 2-big-core, 2 = Normal+audio stabil, 3 = Dynamic full (incl. 2 big cores)
 *                                                       -> RECOMP_THREAD_MODE at launch (thread_place.c)
 *   hud_opacity   overlay.cpp 0.2..1 (default 1)        (Senran v81) HUD text/graph opacity, separate from
 *   hud_background overlay.cpp 0 | 1 (default 0)        compact black HUD panel toggle (0 = transparent, v80)
 *   hud_bg_opacity overlay.cpp 0..1 (default 0.65)      black HUD panel opacity only
 *   aspect        window.c    fit | stretch | fill      how the 960x544 picture meets the window
 *   present_mode  window.c    vsync | mailbox | immediate (default empty = today's rule: mailbox on Vulkan, else vsync; Android: vsync)
 *                             how frames reach the screen; read once at the swapchain setup (RECOMP_PRESENT_MODE wins)
 *   game_lang     apputil.c   auto | en_us | en_gb | de | fr | es | it | nl | pt | pt_br | pl | fi | sv | da | no | tr | ru |
 *                             ja | ko | zh_hans | zh_hant (default auto)   the Vita system language a game sees (game_lang.h);
 *                             auto = the host locale, read once at the game's start (RECOMP_GAME_LANG wins)
 *   menu_lang     overlay.cpp  auto | en | de | id (default auto)   the menu's language; auto = the system's
 *                             preference (SDL_GetPreferredLocales); the catalog is runtime/ui/ui_text.c
 *   pad_bind_<vita>  window.c   "" (default) | none | south | east | west | north | start | back | dpad_up |
 *                             dpad_down | dpad_left | dpad_right | left_stick | right_stick   the pad button bound
 *                             to that Vita button (Controls > Controller buttons); the shoulders keep their
 *                             touch-modifier pair, Guide and Back+Start stay the menu's
 *   texpack_max_size  gfx_gpu.c  pixels, 0 none          a texture pack's replacements: their longest side (default:
 *                             2048 on Android on Mali and PowerVR, else none; RECOMP_TEXPACK_MAX_SIZE wins; read once)
 *   texpack_budget_mb gfx_gpu.c  MiB, 0 none             ... and their memory together (default: from the device's RAM
 *                             on Android on Mali and PowerVR, else none: tex_caps.h; RECOMP_TEXPACK_BUDGET_MB wins)
 *   post_aa       post.c      0 | 1 | 2 (default 1)     anti-aliasing on the finished frame: 1 FXAA, 2 FXAA Fast
 *                                                       (Senran v13: the lighter pass, for weak GPUs);
 *                                                       RECOMP_POST_AA wins
 *   sharpen       post.c      0..1 (default 0.35)       CAS sharpening at output resolution, 0 off; the menu's 0-5
 *                             slider maps 0/0.18/0.35/0.55/0.75/1. A saved value wins over RECOMP_SHARPEN
 *                             (the Setup/preset default); headless, the env wins (Senran v12)
 *   anisotropy    gfx_gpu.c   1 | 2 | 4 | 8 | 16 (default 16, Android 1)   anisotropic texture filtering (RECOMP_ANISO wins)
 *   input_mode    window.c    auto | pad | kbm (default auto)   keyboard+mouse or the pad; auto: the device last used
 *   mouse_look    window.c    0 | 1 (default 1)          keyboard+mouse: the mouse captured as the look (Alt frees it)
 *   mouse_sens    window.c    0.1..5 (default 1.0)       the look's sensitivity (a raw-look hook's, or the right-stick stand-in's)
 *   mouse_invert  window.c    0 | 1 (default 0)          the look's y inverted
 *   bind_<action> window.c    an SDL key name, "none"   keyboard+mouse bindings (kb_bind.h: move_up/down/left/right,
 *                                                       look_up/down/left/right, up/down/left/right, cross, circle, square,
 *                                                       triangle, l, r, start, select, ps, l2, r2, l3, r3; Vita3K's keys)
 *   camera        camera.c    light | webcam | dark (default light)   what the Vita's camera sees: a lamp toggled with F7, the computer's camera, or a dark room (RECOMP_CAMERA wins)
 *   raw_look      window.c    0 | 1 (default 1; 0 in a scripted run)   Mouse aim: Direct, a game's raw mouse-look hook (hooks.c),
 *                             or Stick, the right-stick stand-in (a game without the hook gets it either way); F8 switches
 *   save_dialog   apputil.c   ask | auto (default ask)   the save-data dialog: the overlay asks (slot list, yes/no), or every question answers itself (the focused slot, YES); RECOMP_SAVE_DIALOG wins
 *   shadow_filter gfx_gpu.c   0 | 1 | 2 (default 1)     shadow-map samples averaged: 0 the game's one, 1 soft, 2 softer (RECOMP_SHADOW_FILTER wins)
 *   aspect_ratio  window.c    native | 21:9 | 32:9 | window   a wider view, for games with a camera hook (RECOMP_ASPECT_HOOK=1; hooks.c aspect_widen)
 *   hud_layout    gfx_gpu.c   edges | 16:9 | stretch (default edges)   with a wider view: the 2D elements at their own shape, anchored
 *                             to the screen edge of their third or all to the centre (a 16:9 frame), or stretched to the width; read at each present
 *   full_res_world gfx_gpu.c  0 | 1 (default 1)          the buffers a game draws below the screen's resolution at the full one (RECOMP_TARGET_SCALE; read at each scene)
 *   ssao          ssao.c      0 | 1 (default 1)          ambient occlusion on the main 3D scene, for a game that names it (RECOMP_SSAO; RECOMP_SSAO_ON wins)
 *   ssao_strength ssao.c      0..2 (default 1.0)         how dark (read every frame)
 *   open_psid     apputil.c   32 hex digits: this install's console id (sceKernelGetOpenPsId), random, made once; a game
 *                             with saves from before keeps the old fixed one in its own file
 *   online_id     np.c        the player's name online, after "ntv_" (at most 10 letters, digits, '-' or '_'; empty:
 *                             a tag of this install's own)
 *   fullscreen    window.c    0 | 1                     also kept when the window's own button (or the OS) changes it
 *   osd           metrics.c   0 | 1 | 2                 the overlay's level (kept in sync with hud_display: 2/0)
 *   hud_display   overlay.cpp/metrics.c  0 | 1          (Senran v12) the performance HUD's master toggle; a saved
 *                             value wins over RECOMP_OSD/RECOMP_HUD_GAMEHUB (Setup defaults), headless env wins
 *   hud_cpu/hud_gpu/hud_power/hud_fps/hud_graph/hud_ram/hud_tmp  overlay.cpp  0 | 1 (default 1)
 *                             which stats the HUD shows (frame ms rides with hud_fps, GPU busy with hud_gpu)
 *   hud_perf_layout overlay.cpp  0 | 1 (default 0)      0 vertical, 1 horizontal (not hud_layout: the game's 2D HUD)
 *   hud_x, hud_y  overlay.cpp  0..1 (default 0)         the HUD panel's place, as a share of its travel on screen
 *   view_distance hooks.c     1..3 (default 1, the game's own): how much further faded-out scenery reaches
 *                             (Uncharted: the floor's rocks and foliage; RECOMP_VIEW_DISTANCE wins; read live)
 *   fov           hooks.c     a multiplier, 1.0 = the game's own vertical field of view (Unit 13's
 *                             camera update, Uncharted's render camera; culling included; RECOMP_FOV wins; read live, so the
 *                             menu's slider applies at once)
 *   frame_rate    display.c   30 | 45 | 60 | 90 | 120   Senran v82/v90/vc217: 30 stable default; 45 = Native 45
 *                                                     (swap 0 + host absolute 22.222 ms pacing,
 *                                                     RECOMP_NATIVE45_PACE=0 killswitch, delta60 ~1.333,
 *                                                     dt 1/45); 60 = Native 60 (guest up to 60 unique
 *                                                     frames/s); 90/120 experimental (90: host 11.111 ms
 *                                                     pacing like 45, dt 1/90, delta60 ~0.667; 120: 120 Hz
 *                                                     vblank grid, delta60 ~0.5; panel Hz caps unique
 *                                                     frames displayed; guest pace numerator 60.0f is
 *                                                     rewritten to float(rate) above 60 by the pack
 *                                                     ihook, else the guest caps itself at ~60).
 *                                                     RECOMP_MOVIE_30 fallback to 30
 *                                                     for decoder movies. Only pack RECOMP_FRAME_RATES;
 *                                                     RECOMP_FRAME_RATE wins; read every frame
 *   skip_mission_intros io.c  0 | 1 (default 0)         skip a game's replayed chapter_##.bik briefings when its pack offers
 *                                                       the option (RECOMP_SKIP_MISSION_INTROS wins; read at each file open)
 *   touch_cursor_speed  window.c  a multiplier, 1.0 default   the bumper touch cursor's speed (either stick)
 *   gyro          motion.c    0 | 1 (default 1)         a DS4/DualSense gyro as the Vita's motion sensor
 *   gyro_pose     motion.c    upright | flat            which Vita pose a pad held level stands for
 *   gyro_sens     motion.c    a multiplier, 1.0 default on the gyro's rotation rate
 *   volume        window.c    0..1 (default 1)          master volume: every audio port's gain (RECOMP_VOLUME wins)
 *   audio_sync_trim_ms window.c  -100..100 (default 0)  added to the automatic audio delay (no menu: the A/V sync is measured; for a TV or receiver that adds latency of its own)
 *   audio_buffers window.c    1..4 (default 1)          buffers an audio port may queue ahead (latency vs. crackle; RECOMP_AUDIO_QUEUE wins)
 *   cheats_on     cheats.c    "1,4": the cheats of the game's cheats.psv switched on, by their place in it from 1 (absent:
 *                             the file's _V1 ones); the game's own file (the launcher's Cheats page and the menu's Game tab)
 *   cheat_hp/sp/zeni cheats.c 0 | 1 (default 0)         (Senran v113) built-in PCSE00787 1.00 cheats: HP refill to max,
 *                             SP/ninja gauge full, zeni 9,999,999, each frame, guarded (senran_cheats.h); own file
 *   miyabi_body_normal repatch.h 0 | 1 (default 0)      (Senran v122) ruled mod's Normal outfit (Uniform/FreeCos):
 *                                                       0 Ikaruga (original bytes in the mod slot), 1 Miyabi (mod bytes);
 *                                                       own file, read live at each entry serve (next mission load)
 *   miyabi_body_transform repatch.h 0 | 1 (default 1)   (Senran v122) ruled mod's Transform outfit (Ninja):
 *                                                       1 Miyabi (default), 0 Ikaruga; dressing always original costume+weapon
 *   yoruichi_body repatch.h 0 | 1 (default 1)           (vc233) Ryofu dress Ninja30: 1 Yoruichi mod body
 *                                                       (default), 0 original Ryofu body; head/weapon/effects/UI stay mod.
 *                                                       Independent of Miyabi; applies at next costume/mission load.
 *   freebattle_player/enemy/stage overlay.cpp 0..24/0..24/bg id (default 1/15/12)
 *                                                       Free Battle in-game panel's last choice; own file.
 *                                                       freebattle.json in the 005 overlay wins when present
 *   freebattle_isolate_ingame overlay.cpp 0 | 1 (default 1)  panel save isolation (backup on Apply); own file
 *   freebattle_hpsp_full overlay.cpp 0 | 1 (default 1)  panel toggle: player HP/SP held full during Free Battle
 *                                                       (v129/v130 forced on); 0 = normal HP/SP; own file, live
 *   freebattle_active   overlay.cpp 0 | 1 (default 0)   panel Apply/disable state cheats.c reads for the above
 *                                                       and the enemy exclusion; absent = legacy freebattle_fullmax
 *   freebattle_fullmax  overlay.cpp 0 | 1 (default 0)   effective full (active && hpsp_full), written by the panel
 *   freebattle_level_max overlay.cpp 0 | 1 | 2 (default 1) panel segmented: max level/stats at cast init
 *                                                       (Senran v132 hooks.c): 0 normal, 1 player, 2 player+enemy;
 *                                                       own file, read at spawn/init (next mission load)
 *   freebattle_practice overlay.cpp 0 | 1 (default 0)   panel toggle: Practice enemy AI (Senran v132 hooks.c
 *                                                       descriptor spawn); own file, next mission load
 *   freebattle_ai       overlay.cpp 0..4 (default 2)    Practice AI: 0 Diam, 1 Pasif, 2 Normal, 3 Agresif, 4 Maks;
 *                                                       own file, read at enemy spawn
 *   dlc_patch_costume   repatch.h 0 | 1 (default 0)     DLC kostum patch tahap A (eksperimen): registrasi
 *                                                       patch-only FreeCos/Swim/Bura/canbadge/hr85-94 saja;
 *                                                       OFF = v188 persis. RECOMP_DLC_PATCH_COSTUME wins,
 *                                                       kill switch repatch/dlc-patch-costume.off; own file,
 *                                                       berlaku baca filename berikutnya/restart
 *   menu_hint_shown  overlay.cpp  1 once the first-launch hint ("move the mouse to the top for the
 *                             menu") has been shown; absent: show it on this game's next windowed run
 *
 * The in-game overlay (host/overlay.cpp: the full menu on F10, Escape, Back+Start or Guide in
 * window.c, and the menu bar at the top edge) writes all of these; F2 also writes render_scale.
 *
 * Thread-safe; values are read often (cheap: a short table under a mutex), written rarely.
 */
#ifndef SETTINGS_H
#define SETTINGS_H

void settings_load(const char *path);   /* once, early (main.c); NULL: "settings.ini" in the working directory */
void settings_load_shared(const char *path);   /* then the shared file (main.c); NULL or "": none */
int settings_int(const char *key, int def);
double settings_float(const char *key, double def);
const char *settings_str(const char *key, const char *def, char *buf, int bufsize);   /* copied into buf (the table may change) */
int settings_has(const char *key);
unsigned settings_gen(void);   /* Senran v54: bumps on every set/reset; per-frame readers cache against it */
int settings_own_has(const char *key);   /* the key is in the game's own file (an override or its own option), not only the shared one */
void settings_set_int(const char *key, int v);
void settings_set_float(const char *key, double v);
void settings_set_str(const char *key, const char *v);
void settings_set_own(const char *key, const char *v);   /* into the game's own file whatever the key: this game's value apart from the shared one */
int settings_save(void);   /* writes the changed files now, merged with them as they are on disk (the setters don't);
                            * 1 ok, 0 = a write failed (U8: the menu's foot says so until a later save succeeds) */
int settings_reset_all(const char *const *keep);   /* every key of both files goes except keep (a NULL-terminated name
                                                    * list; a name ending in '*' matches by prefix, "np_*" = every np
                                                    * key), then the files are saved; 0 = a write failed. The identity
                                                    * keys must stay: open_psid, online_id, np_*, menu_hint_shown */
extern const char *const settings_default_keep[];   /* exactly those identity keys (settings.c): what the menu's reset
                                                     * passes, so the list cannot drift from what a reset protects */
int settings_shared_dir(char *buf, int n);   /* the shared file's folder, with its separator (0: none -- a test, or RECOMP_SETTINGS) */
int settings_game_dir(char *buf, int n);   /* the game's own settings file's folder, with its separator ("": the working directory); 0: buf too small */
int settings_game_option(const char *name);   /* this game's pack offers that option (RECOMP_GAME_OPTIONS, its RUN_ENV: "fov,online") */

#endif
