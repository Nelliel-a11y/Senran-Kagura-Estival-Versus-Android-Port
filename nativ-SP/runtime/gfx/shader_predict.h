/* shader_predict.h -- Senran vc217: should the predicted-shader pass run?
 *
 * Diagnosis (log T612 vc216 2026-12-22): "Siapkan shader di awal" only warmed
 * the recipes this phone had already recorded (134 shaders / 104 pipelines)
 * and released them; the game files hold 325 programs. The predicted pass
 * (every other fragment program in the files, built into pipelines in the
 * recipes' most common states) was gated to Metal and NVIDIA Vulkan, so on
 * Mali every unrecorded character/stage/skill variant still compiled at its
 * first draw. On Android Vulkan it now follows the shader_prep setting.
 * Env RECOMP_PIPE_PREDICT / RECOMP_SHADER_PREDICT still win (handled by the
 * caller); this is only the default decision.
 */
#ifndef SHADER_PREDICT_H
#define SHADER_PREDICT_H

/* canon: canonical varyings on (a fragment shader is buildable alone)
 * msl:   Metal shader format (library cost dominates: always predict)
 * nvidia: NVIDIA Vulkan device (fragment-stage reuse proven upstream)
 * android_vulkan: Android + Vulkan (Mali/Adreno: Senran vc217)
 * prep_on: the shader_prep setting ("Siapkan shader di awal") */
static inline int shader_predict_default(int canon, int msl, int nvidia,
                                         int android_vulkan, int prep_on) {
	if (!canon) return 0;
	if (msl || nvidia) return 1;
	return android_vulkan && prep_on;
}

/* vc217 first play: compile every shader in the game files before play.
 * The prep card stays up through the recipes warm-up AND the predicted
 * pass (every unrecorded fragment program + its predicted pipelines);
 * a marker in the shader cache makes it first-time only. A saved
 * shader_prep=0 still wins, and Skip still lets it finish behind the game. */
static inline int shader_first_all_needed(int prep_on, int predict_on,
                                          int index_count, int marker_done) {
	return prep_on && predict_on && index_count > 0 && !marker_done;
}

/* Progress upper bound for the first-all card: recorded recipe builds plus,
 * per program in the files, one shader and its predicted pipelines. Work
 * found already warm is accounted as scanned, so done reaches total. */
static inline int shader_first_all_total(int recipe_shaders, int recipe_pipes,
                                         int index_count, int states) {
	if (recipe_shaders < 0) recipe_shaders = 0;
	if (recipe_pipes < 0) recipe_pipes = 0;
	if (index_count < 0) index_count = 0;
	if (states < 0) states = 0;
	return recipe_shaders + recipe_pipes + index_count * (1 + states);
}

/* Predicted-pipeline states to warm per fragment shader: bounded harder on
 * Android (2-big-core phones share the build workers with the game). */
static inline int shader_predict_states_default(int android_vulkan) {
	return android_vulkan ? 3 : 5;
}

#endif
