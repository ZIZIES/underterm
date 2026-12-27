/*
 * Shows what is typed before the program's answer is there, see predict.h.
 *
 * For every key that is under way there is the state of the cursor's row as
 * it should be after it. A frame says which keys the program was given before
 * it (written), and which it has had time to answer (settled). So the picture
 * in the frame must be one of these states: those after "settled" up to the
 * one after "written". When it is, the keys after it are done again on the new
 * picture. When it is none, the program did something else: the picture is
 * right, the guesses go, and only what is still under way is guessed again.
 *
 * The browser's client has the same, predict.js: what is changed here is to be
 * changed there. tests/predict.mjs runs both.
 */
#include <stdlib.h>
#include <string.h>

#include "gen/width.h"
#include "predict.h"
#include "proto.h"
#include "view.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) < (b) ? (b) : (a))
#define LEN(a) (int)(sizeof(a) / sizeof(a)[0])

enum {
	ON = 12, OFF = 6,        /* the way there and back in ms: it begins, it ends */
	SLOW = 250,              /* a key without an answer for so long (and the way) is underlined */
	HOLD = 400,              /* one that got no answer in time is shown for so long, in a line that did echo */
	GAP = 3,                 /* so many blanks end the text of a line: what is behind them is not moved */
	MOSTKEYS = 256           /* under way at a time: what is typed after them is not guessed */
};

typedef struct {
	Cell *c;                 /* the row */
	int cols, x, y;
	int end;                 /* where the text ends that the cursor is in or before, */
	int own;                 /* ... and the person's part of it: behind that stands what a shell suggests */
	int reach;               /* up to here the row may be another than in the picture */
	int guess;               /* it is not certain that the key does this: the cursor may be before the line's begin */
	int made;                /* it changed the text, */
	int proof;               /* ... with a character that is only shown where all are */
} State;

typedef struct {
	uint32_t serial;
	unsigned char *text;
	size_t n;
	double at;
	State *s;                /* NULL: nobody can know */
} Key;

static double rtt;
static int on;
static Key *keys;                /* those that may not be in the picture */
static int nkeys, room;
static State *base;              /* the picture; NULL where the cursor is hidden: such programs do as they like */
static struct {
	int known;               /* the line that is typed: */
	int start;               /* where it begins, */
	char *before;            /* ... and what stands before that */
	int trust;               /* it did echo */
	int past;                /* ... also what is not certain */
} line;
static struct { int is, secret; uint32_t written, settled; } last; /* the last frame */
static struct { char *before; Cell look; } prompts[64]; /* how the first character looked in lines that did echo, oldest first */
static int nprompts;
static State *shown;             /* NULL: the picture as it is */
static int changed;
static double due;
static int isframe;              /* what is due then: the last frame once more, or only another look */

static const Cell blank = { ' ', 0, NOCOLOUR, NOCOLOUR, NOCOLOUR, 0, 0, NARROW };

static void *
sure(void *p)
{
	if (!p)
		abort();
	return p;
}

static void
drop(State *s)
{
	if (s)
		free(s->c);
	free(s);
}

static State *
copy(const State *s)
{
	State *n = sure(malloc(sizeof(*n)));

	*n = *s;
	n->c = sure(malloc(s->cols * sizeof(Cell)));
	memcpy(n->c, s->c, s->cols * sizeof(Cell));
	return n;
}

static int
empty(const Cell *c)
{
	return (c->text == ' ' || !c->text) && c->half != RIGHT;
}

/* Where the text that begins at x or before it ends: before the first gap. */
static int
textend(const Cell *c, int cols, int x)
{
	int end = x, i, n = 0;

	for (i = x; i < cols && n < GAP; i++) {
		if (empty(&c[i])) {
			n++;
		} else {
			n = 0;
			end = i + 1;
		}
	}
	return end;
}

static int
grey(const Cell *c)
{
	int r = c->fg >> 16 & 255, g = c->fg >> 8 & 255, b = c->fg & 255, low = MIN(MIN(r, g), b), high = MAX(MAX(r, g), b);

	if (c->looks & 1 << 2 || c->fg == 8 || (c->fg >= 236 && c->fg <= 248))
		return 1;
	return c->fg >= 1 << 24 && high - low < 24 && r > 50 && r < 170;
}

/* Whether what stands at x or shortly after it is a suggestion, by its colour: grey, after text that is not. That is for
 * lines seen for the first time; in the others it is known what was typed. */
static int
suggested(const Cell *c, int cols, int x)
{
	int i;

	if (x && !empty(&c[x-1]) && grey(&c[x-1]))
		return 0;
	for (i = x; i < MIN(cols, x + GAP); i++) {
		if (!empty(&c[i]))
			return grey(&c[i]);
	}
	return 0;
}

/* The same characters in the part of the row that is typed in, and the cursor at the same place. If that is at the end of
 * the person's own text, there may be something else behind it than expected: a suggestion. */
static int
same(const State *s, const State *t)
{
	int i;

	if (!s || !t || s->y != t->y || s->x != t->x || s->cols != t->cols)
		return 0;
	for (i = 0; i < MAX(s->x, s->own); i++) {
		if (s->c[i].text != t->c[i].text && !(empty(&s->c[i]) && empty(&t->c[i])))
			return 0;
	}
	return s->x >= s->own || t->end <= s->own;
}

static State *
truth(const Screen *p)
{
	State *s;

	if (!p || !p->row || !p->visible || p->x >= p->cols)
		return NULL;
	s = sure(calloc(1, sizeof(*s)));
	s->cols = p->cols;
	s->x = p->x;
	s->y = p->y;
	s->c = sure(malloc(s->cols * sizeof(Cell)));
	memcpy(s->c, p->row, s->cols * sizeof(Cell));
	s->reach = s->end = textend(s->c, s->cols, s->x);
	s->own = suggested(s->c, s->cols, s->x) ? s->x : s->end;
	return s;
}

/* The row's characters before x. */
static char *
rowtext(const Cell *c, int x)
{
	char *s = sure(malloc(x * 4 + 1));
	size_t n = 0;
	int i;

	for (i = 0; i < x; i++) {
		if (c[i].half != RIGHT)
			n += utf8_put(c[i].text >= TEXTS ? 0xfffd : c[i].text ? c[i].text : ' ', (unsigned char *)s + n);
	}
	s[n] = '\0';
	return s;
}

static void
forgetline(void)
{
	free(line.before);
	memset(&line, 0, sizeof(line));
}

/* The picture as it is, with nothing under way that is in it: the same line as before, or another one. */
static void
begin(State *t)
{
	if (t && line.known && same(base, t)) {
		t->own = MIN(t->end, MAX(base->own, t->x));
		drop(base);
		base = t;
		return;
	}
	drop(base);
	base = t;
	forgetline();
	if (t) {
		line.known = 1;
		line.start = t->x;
		line.before = rowtext(t->c, t->x);
	}
}

/* How a character looks that is typed behind this one. */
static Cell
look(const Cell *c)
{
	Cell n = *c;

	n.text = n.link = 0;
	n.half = NARROW;
	return n;
}

/* The first k keys were answered as expected. Only the last of them says something about the line: what an earlier one did
 * may be gone again in this picture (a character and a backspace), so nobody has seen it. */
static void
right(int k, const State *t)
{
	const State *s = k ? keys[k-1].s : NULL;
	int i;

	if (s && s->made && s->guess)
		line.past = 1;
	if (!s || !s->proof || line.trust)
		return;
	line.trust = 1;
	if (t->x <= line.start)
		return;
	for (i = 0; i < nprompts && strcmp(prompts[i].before, line.before); i++)
		;
	if (i == LEN(prompts))
		i = 0;
	if (i < nprompts) {
		free(prompts[i].before);
		memmove(&prompts[i], &prompts[i+1], (--nprompts - i) * sizeof(*prompts));
	}
	prompts[nprompts].before = sure(strdup(line.before));
	prompts[nprompts++].look = look(&t->c[line.start]);
}

static void
clear(Cell *c, int from, int to)
{
	for (; from < to; from++)
		c[from] = blank;
}

/* These are shown for any character, or for none: they prove no echo. */
static int
masks(uint32_t u)
{
	static const uint32_t m[] = { '*', '#', 'x', 'X', '?', '_', '-', 0x2022, 0x25cf, 0x25cb, 0x25e6, 0x2219, 0xb7, 0x22c5,
		0x25a0, 0x25aa, 0x25a1, 0x2588, 0x25ae, 0x1680, 0x2028, 0x2029, 0x202f, 0x205f, 0x3000, 0xfeff };
	int i;

	if (u <= ' ' || u == 0xa0 || (u >= 0x2000 && u <= 0x200a))
		return 1;
	for (i = 0; i < LEN(m) && m[i] != u; i++)
		;
	return i < LEN(m);
}

/* What one character does. 0: nobody can know. */
static int
character(State *s, uint32_t u)
{
	int bits = widthbits(u), w = bits & 3, x = s->x, i;
	Cell *c = s->c, now = blank;

	/* (4: not all terminals agree on its width. The end of the row: what happens there differs) */
	if ((u >= 0x7f && u < 0xa0) || bits & 12 || w < 1 || x + w >= s->cols)
		return 0;
	s->proof |= !masks(u);
	if (x > line.start)
		now = look(&c[x-1]);
	for (i = nprompts - 1; x <= line.start && i >= 0; i--) {
		if (!strcmp(prompts[i].before, line.before)) {
			now = prompts[i].look;
			break;
		}
	}
	if (s->own > x) {
		/* into the text: the rest of it moves */
		if (s->own + w >= s->cols)
			return 0;
		clear(c, s->own, s->end);
		memmove(&c[x+w], &c[x], (s->own - x) * sizeof(Cell));
		s->end = s->own += w;
		s->made = 1;
	} else {
		/* behind it: over a suggestion, which stays as long as it is what is typed */
		if (c[x].text != u) {
			clear(c, x, s->end);
			s->reach = MAX(s->reach, s->end);
			s->end = x;
			s->made = 1;
		}
		s->own = x + w;
		s->end = MAX(s->end, s->own);
	}
	for (i = 0; i < w; i++) {
		c[x+i] = now;
		c[x+i].text = i ? 0 : u;
		c[x+i].half = w == 1 ? NARROW : i ? RIGHT : LEFT;
	}
	s->x += w;
	s->reach = MAX(s->reach, s->end);
	return 1;
}

static int
backspace(State *s)
{
	int w;

	if (!s->x)
		return 0;
	w = s->x > 1 && s->c[s->x-1].half == RIGHT ? 2 : 1;
	if (s->x - w < line.start)
		s->guess = 1; /* of the prompt, or of text that was there already */
	s->own = MAX(s->own, s->x);
	memmove(&s->c[s->x-w], &s->c[s->x], (s->own - s->x) * sizeof(Cell));
	clear(s->c, s->own - w, s->end); /* with what was suggested */
	s->reach = MAX(s->reach, s->end);
	s->x -= w;
	s->end = s->own -= w;
	s->made = 1;
	return 1;
}

static int
arrow(State *s, int way)
{
	if (way == 'D') {
		if (!s->x)
			return 0;
		s->x -= s->x > 1 && s->c[s->x-1].half == RIGHT ? 2 : 1;
		if (s->x < line.start)
			s->guess = 1;
		return 1;
	}
	if (s->x >= s->own)
		return 0; /* nothing, or it takes what is suggested */
	s->x += s->c[s->x].half == LEFT ? 2 : 1;
	return 1;
}

/* The state after a key. NULL: nobody can know. */
static State *
step(const State *was, const unsigned char *p, size_t n)
{
	State *s;
	size_t len;
	uint32_t u;
	int does = 1;

	if (!was || !line.known || !n)
		return NULL;
	s = copy(was);
	s->made = s->proof = 0;
	for (; does && n; p += len, n -= len) {
		if (*p == '\033') {
			len = 3;
			does = n >= 3 && (p[1] == '[' || p[1] == 'O') && (p[2] == 'C' || p[2] == 'D') && arrow(s, p[2]);
		} else if (!(len = utf8_rune(p, n, &u))) {
			does = 0;
		} else {
			does = u == 0x7f ? backspace(s) : u >= ' ' && character(s, u);
		}
		if (!does)
			break;
	}
	s->proof &= s->made;
	if (does)
		return s;
	drop(s);
	return NULL;
}

/* The states of the keys from number i on, made anew. */
static void
again(int i)
{
	for (; i < nkeys; i++) {
		drop(keys[i].s);
		keys[i].s = i < MOSTKEYS ? step(i ? keys[i-1].s : base, keys[i].text, keys[i].n) : NULL;
	}
}

static void
forgetkeys(int n)
{
	int i;

	for (i = 0; i < n; i++) {
		free(keys[i].text);
		drop(keys[i].s);
	}
	if (n)
		memmove(keys, keys + n, (nkeys -= n) * sizeof(*keys));
}

static int
allowed(const State *s)
{
	return !last.secret && line.trust && (!s->guess || line.past);
}

static void
set(const State *s)
{
	State *was = shown;

	if (!s && !was)
		return;
	if (s && was && s->y == was->y && s->x == was->x && s->cols == was->cols && s->reach == was->reach &&
	    !memcmp(s->c, was->c, s->cols * sizeof(Cell)))
		return;
	shown = s ? copy(s) : NULL;
	drop(was);
	changed = 1;
}

static void
show(double t)
{
	const State *s = NULL;
	int i;

	for (i = 0; on && i < nkeys && keys[i].s && allowed(keys[i].s); i++)
		s = keys[i].s;
	set(s);
	due = isframe = 0;
	if (!s)
		return;
	/* The picture changes by itself twice: the guess is underlined, and it goes away if the program had its time and did
	 * nothing. No frame may come to say that. */
	if (t < keys[0].at + SLOW + rtt) {
		due = keys[0].at + SLOW + rtt + 1;
	} else if (last.is && keys[0].serial <= last.settled) {
		due = MAX(keys[0].at + HOLD + rtt, t) + 1;
		isframe = 1;
	}
}

void
predict_line(double ms, int how, double t)
{
	rtt = ms;
	on = how == PREDICT_ALWAYS || (how == PREDICT_AUTO && (ms > ON || (on && ms >= OFF)));
	show(t);
}

void
predict_typed(uint32_t serial, const unsigned char *text, size_t n, const Screen *p, double t)
{
	Key *k;

	if (!nkeys)
		begin(truth(p));
	if (nkeys == room)
		keys = sure(realloc(keys, (room = room ? 2 * room : 16) * sizeof(*keys)));
	k = &keys[nkeys++];
	*k = (Key){ .serial = serial, .n = text ? n : 0, .at = t };
	if (k->n)
		memcpy(k->text = sure(malloc(n)), text, n);
	again(nkeys - 1);
	show(t);
}

static int
fits(int k, const State *t)
{
	return same(k ? keys[k-1].s : base, t);
}

void
predict_frame(uint32_t written, uint32_t settled, int secret, const Screen *p, double t)
{
	State *now = truth(p);
	int n = 0, m, k;

	last.is = 1;
	last.secret = secret;
	last.written = written;
	last.settled = settled;
	while (n < nkeys && keys[n].serial <= settled)
		n++;
	for (m = n; m < nkeys && keys[m].serial <= written; m++)
		;
	for (k = m; k >= n && !fits(k, now); k--)
		;
	if (k < n && n < m) {
		/* some keys may be answered or not: that is known when they are settled */
		if (shown && (!now || shown->y != now->y || secret))
			set(NULL);
		drop(now);
		return;
	}
	if (k < n) {
		/* what had time to be answered was not, or otherwise than expected */
		for (k = n - 1; k >= 0 && !fits(k, now); k--)
			;
		if (k < 0 || !keys[n-1].s || !allowed(keys[n-1].s) || t - keys[k].at >= HOLD + rtt) {
			forgetkeys(n);
			forgetline();
			begin(now);
			again(0);
			show(t);
			return;
		}
	}
	if (line.known) {
		now->own = MIN(now->end, MAX(k ? keys[k-1].s->own : base->own, now->x));
		right(k, now);
		drop(base);
		base = now;
	} else {
		begin(now);
	}
	forgetkeys(k);
	again(0);
	show(t);
}

int
predict_changed(void)
{
	int was = changed;

	changed = 0;
	return was;
}

double
predict_due(void)
{
	return due;
}

void
predict_tick(const Screen *p, double t)
{
	if (!due || t < due)
		return;
	due = 0; /* (a frame that leaves it open sets no other) */
	if (isframe) {
		predict_frame(last.written, last.settled, last.secret, p, t);
	} else {
		changed = 1;
		show(t);
	}
}

void
predict_forget(void)
{
	forgetkeys(nkeys);
	drop(base);
	base = NULL;
	forgetline();
	memset(&last, 0, sizeof(last));
	set(NULL);
	due = 0;
}

int
predict_guess(Guess *g, double t)
{
	if (!shown)
		return 0;
	*g = (Guess){ .cells = shown->c, .cols = shown->cols, .reach = shown->reach, .x = shown->x, .y = shown->y,
		.late = nkeys && t - keys[0].at >= SLOW + rtt };
	return 1;
}

void
predict_cells(void (*use)(const Cell *, int))
{
	int i;

	if (base)
		use(base->c, base->cols);
	if (shown)
		use(shown->c, shown->cols);
	for (i = 0; i < nkeys; i++) {
		if (keys[i].s)
			use(keys[i].s->c, keys[i].s->cols);
	}
	for (i = 0; i < nprompts; i++)
		use(&prompts[i].look, 1);
}
