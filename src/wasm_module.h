#ifndef CLAIR_WASM_MODULE_H
#define CLAIR_WASM_MODULE_H
#include "ast.h"

/*
 * V0.88: clair calculs.cl --module -o calculs.js: the functions marked @export, for a page.
 *
 *   @export
 *   def pression(h: float) -> float { return exp(-h / 8.4) }
 *
 *   <script src="calculs.js"></script>
 *   const m = await calculs.ouvre();  m.pression(2)
 *
 * module_prepare takes the @export marks (always: without --module they change nothing) ;
 * module_build compiles the C written by codegen_c_file into WebAssembly, and writes the .js or the .wasm.
 */
extern int module_mode;
typedef enum { MODULE_SIMD_AUTO, MODULE_SIMD_ON, MODULE_SIMD_OFF } ModuleSimd;
int module_prepare(AstNode *program);                         /* before the semantic pass ; 0 after an error */
int module_check(void);                                       /* after it: the types a page can give */
int module_build(const char *cpath, const char *output, ModuleSimd simd, int workers); /* 0: done, as run_clang */
#endif
