#ifndef CLAIR_GLSL_H
#define CLAIR_GLSL_H
#include "ast.h"

/*
 * V0.87: shaders written in Clair, translated into GLSL ES 3.00 (WebGL 2).
 *
 *   @fragment
 *   def disque(q: vec2, teinte: uniform[vec3], taille: uniform[float]) -> vec4 {
 *       let r = length(q) / taille
 *       return vec4(teinte * smoothstep(1.0, 0.9, r), 1.0)
 *   }
 *
 * The program is read by the ordinary parser and by modules_resolve; the types
 * of a shader (vec2 ... mat4, sampler2D ...) are checked here, and each function
 * marked @vertex or @fragment gives one complete shader, with the functions it
 * calls, in the order GLSL wants.
 */

/* 1: the parser reads uniform[...], out[...], vec4[16] and `a if c else b` */
extern int glsl_mode;

/* V0.92: 1: the shaders are written in WGSL, for WebGPU (clair --wgsl), with their @compute and buffer[...] */
extern int glsl_wgsl;

/* GLSL only. Reduced precision is independent of the other optimizations. */
extern int glsl_opt, glsl_mediump, glsl_report;

/* The GLSL type written in a shader ("vec3", "uniform[vec4[16]]"), checked by glsl_file: 1, or 0 */
int glsl_is_shader(const AstNode *fn);

/*
 * Checks the program and writes the shaders: output "x.js" gives one file,
 * const x = { name: `...`, ... } ; "x.glsl", "x.frag", "x.vert" one shader ;
 * anything else a folder with name.frag and name.vert.  output NULL: checks only.
 * Returns 0 after an error (already printed).
 */
int glsl_file(AstNode *program, const char *input, const char *output);

#endif
