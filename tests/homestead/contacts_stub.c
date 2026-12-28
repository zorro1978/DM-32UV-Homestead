// Host tests: the contacts sector write buffer (port.c on the radio)
#include <stdint.h>
uint8_t port_sect[4096];
// dmr.c's replay path (added after these regression tests were written)
int ambe_decode_e0(const uint8_t frame[9], uint8_t bits[49], int *e0_out) { (void)frame; for (int i = 0; i < 49; i++) bits[i] = 0; if (e0_out) *e0_out = 0; return 0; }
