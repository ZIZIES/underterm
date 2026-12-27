/*
 * A cell of the screen that ut-attach keeps (view.c), and that predict.c
 * thinks ahead of.
 */
#ifndef UT_CELL_H
#define UT_CELL_H

#include <stdint.h>

#define NOCOLOUR (-1)

enum { TEXTS = 0x110000 };       /* a cell's text from here on: a number into a table of longer ones */

/* A cell, or which half of a wide character. LOST: the other half was written over, and what a terminal shows there
 * then is its own idea. */
enum { NARROW, LEFT, RIGHT, LOST };

typedef struct {
	uint32_t text;           /* a character, or TEXTS + n; 0 in a right half */
	uint32_t link;           /* texts[link]; 0: none */
	int32_t fg, bg, line;    /* NOCOLOUR, 0-255, or 1 << 24 | rgb */
	uint16_t looks;          /* 1 << n for SGR n */
	uint8_t under;           /* the underline's style, 1 to 5 */
	uint8_t half;
} Cell;

#endif
