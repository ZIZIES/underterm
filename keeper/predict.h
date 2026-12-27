/*
 * What the program will most likely show for a key, before its answer has
 * come over the line (ut-attach). Only what is painted is ahead: the screen
 * that the frames make stays what the keeper sent.
 *
 * What is typed may be a secret. So it is shown early only when the program
 * has already echoed a character in this very line, and one that no password
 * field shows in place of what was typed; and never while the terminal takes
 * a line without showing it, which the keeper says with each frame.
 */
#ifndef UT_PREDICT_H
#define UT_PREDICT_H

#include <stddef.h>
#include <stdint.h>

#include "cell.h"

/* The session's screen as the last frame left it: the cursor, and the row it is in. */
typedef struct {
	const Cell *row;
	int cols, x, y;
	int visible;            /* the cursor; without it nothing is known */
} Screen;

/* Times are in ms, by any clock that does not go back. */

/* The way to the keeper and back takes so long. By itself it begins with more than 12 ms, and ends with less than 6.
 * how: PREDICT_AUTO and so on, see view.h. */
void predict_line(double rtt, int how, double t);
/* Input was sent, with its number. Without text (a paste, a mouse) nobody can know what it does. */
void predict_typed(uint32_t serial, const unsigned char *text, size_t n, const Screen *, double t);
/* A frame: the program was given the input up to written, and has had its time to answer that up to settled. */
void predict_frame(uint32_t written, uint32_t settled, int secret, const Screen *, double t);
/* Whether something else is to be shown than the last time that this was asked. */
int predict_changed(void);
/* When it changes by itself; 0: it does not. Then predict_tick is to be called. */
double predict_due(void);
void predict_tick(const Screen *, double t);
/* Another session, or the end. */
void predict_forget(void);

typedef struct {
	const Cell *cells;      /* the cursor's row, */
	int cols, reach;        /* ... which may be another than the frame's up to here */
	int x, y;               /* the cursor */
	int late;               /* the answer takes longer than it should: this is underlined */
} Guess;
/* What is to be shown; 0: the screen as it is. The cells are there until something else here is called. */
int predict_guess(Guess *, double t);
/* All cells that are kept here: their texts are still in use. */
void predict_cells(void (*)(const Cell *, int n));

#endif
