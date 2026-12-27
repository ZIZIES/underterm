/* predict.c by itself, for predict.mjs: reads what happens on stdin, a line each, and says what is shown.
 *   L rtt how                      the line
 *   T time serial hex              typed ("-": no text)
 *   F time written settled secret  a frame
 *   K time                         time passes
 *   S y x visible cols cell...     the screen from now on: a cell is text:looks:fg:half
 *   N                              from nothing
 * After T, F, L and K: "-", or y x reach late and the cells of the row. Then when it changes by itself. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../predict.h"

static Cell row[4096];
static Screen s = { .row = row };

static void
say(double t)
{
	Guess g;
	int i;

	if (!predict_guess(&g, t)) {
		printf("- %.0f\n", predict_due());
		return;
	}
	printf("%d %d %d", g.y, g.x, g.late);
	for (i = 0; i < g.cols; i++)
		printf(" %x:%x:%x:%d", g.cells[i].text, g.cells[i].looks, g.cells[i].fg, g.cells[i].half);
	printf(" %.0f\n", predict_due());
}

int
main(void)
{
	static char l[1 << 17];
	unsigned char text[256];
	char hex[512];
	double t = 0, rtt;
	unsigned a, b, looks;
	int c, n, i;
	char *p;

	setvbuf(stdout, NULL, _IOLBF, 0); /* predict.mjs waits for the answers */
	while (fgets(l, sizeof(l), stdin)) {
		switch (*l) {
		case 'N':
			predict_forget();
			continue;
		case 'S':
			for (p = l + 1, i = -4; (p = strchr(p, ' ')); i++) {
				p++;
				if (i == -4)
					s.y = atoi(p);
				else if (i == -3)
					s.x = atoi(p);
				else if (i == -2)
					s.visible = atoi(p);
				else if (i == -1)
					s.cols = atoi(p);
				else if (i < 4096 && sscanf(p, "%x:%x:%x:%d", &row[i].text, &looks, (unsigned *)&row[i].fg, &c) == 4) {
					row[i].looks = looks;
					row[i].half = c;
					row[i].bg = row[i].line = NOCOLOUR;
				}
			}
			continue;
		case 'L':
			sscanf(l + 1, "%lf %d", &rtt, &c);
			predict_line(rtt, c, t);
			break;
		case 'T':
			sscanf(l + 1, "%lf %u %511s", &t, &a, hex);
			for (n = 0; hex[2*n] && hex[2*n] != '-' && sscanf(hex + 2 * n, "%2x", &b) == 1; n++)
				text[n] = b;
			predict_typed(a, n ? text : NULL, n, &s, t);
			break;
		case 'F':
			sscanf(l + 1, "%lf %u %u %d", &t, &a, &b, &c);
			predict_frame(a, b, c, &s, t);
			break;
		case 'K':
			sscanf(l + 1, "%lf", &t);
			predict_tick(&s, t);
			break;
		}
		say(t);
	}
	return 0;
}
