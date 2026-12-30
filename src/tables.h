#ifndef CLAIR_TABLES_H
#define CLAIR_TABLES_H

#include "ast.h"
#include <stdio.h>

/*
 * V0.91: a constant table, written once at the top of a file:
 *
 *     table POIDS: float = [0.5, 1.0, 2.0]
 *     table TEINTES: float = [[1.0, 0.2, 0.1], [0.1, 0.4, 1.0]]
 *     table COULEURS: vec3 = [vec3(1.0, 0.2, 0.1), vec3(0.1, 0.4, 1.0)]      (shaders)
 *
 * It is kept as a function that reads it, POIDS(i) or TEINTES(i, j): the modules,
 * the checks and the shaders treat it as any other function.  Its values are in
 * fn->src_text: "table <rows> <columns> <type>", then one value on each line.
 */
AstNode *table_make(const AstNode *name, const char *type, AstNode *list, char *why, size_t why_size);
int table_is(const AstNode *fn);
int table_size(const AstNode *fn, long *rows, long *columns);

/* POIDS[i] becomes POIDS(i), len(POIDS) its size.  0: an error was printed */
int tables_resolve(AstNode *program);

/* the body of the function, in C and in GLSL */
void table_write_c(FILE *f, const AstNode *fn);
char *table_values_glsl(const AstNode *fn);        /* "1.0, 2.0, ..." ; to free */

#endif
