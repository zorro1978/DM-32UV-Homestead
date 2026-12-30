// Homestead host tests: a demo fleet of Private Call contacts (example IDs 1000001..1000005),
// standing in for the contacts list that defines the fleet slots R1..R5.
#include <stdint.h>
#include <string.h>
#include "contacts.h"
static const uint32_t demo_ids[5] = { 1000001u, 1000002u, 1000003u, 1000004u, 1000005u };
int contacts_count(void) { return 5; }
int contacts_get(int i, contact_t *c)
{
	if (i < 0 || i >= 5 || !c) return 0;
	memset(c, 0, sizeof *c);
	c->id = demo_ids[i];
	c->priv = 1;
	c->name[0] = 'R'; c->name[1] = (char)('1' + i); c->name[2] = 0;
	return 1;
}
