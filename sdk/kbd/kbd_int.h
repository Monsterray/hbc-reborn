/* kbd_int.h - shared inside the keyboard SDK, not part of its API. */

#ifndef KBD_INT_H
#define KBD_INT_H

#include "kbd.h"

/* One cell of a DAWG: a letter, the first letter that can follow it (its
 * child list), and the next letter that can stand in its place (its sibling).
 * An implicit sibling has no pointer: it is the cell after this cell's whole
 * subtree, which a walk of the subtree finds on the way, or kbd_dawg_skip
 * finds by scanning. */
typedef struct {
	int letter;            /* an index into the alphabet */
	int terminal;          /* a word ends here */
	uint32_t child;        /* 0: none */
	int child_implicit;    /* the child list starts right after the cell */
	uint32_t sibling;      /* an explicit sibling, else 0 */
	int sibling_implicit;
	uint32_t next;         /* the byte after the cell */
} kbd_cell;

/* Reads the cell at `at`. Returns 0 if it is damaged or outside the graph. */
int kbd_dawg_cell(const kbd_dawg *g, uint32_t at, kbd_cell *c);
/* The byte after the subtree of the cell at `at`. *steps counts the bytes
 * scanned. Returns 0 if the file is damaged there. */
int kbd_dawg_skip(const kbd_dawg *g, uint32_t at, uint32_t *to, uint32_t *steps);

#endif
