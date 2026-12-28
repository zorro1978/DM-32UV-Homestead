#include <stdint.h>
__attribute__((weak)) uint32_t crypt_rx_mi(void) { return 0; }
__attribute__((weak)) int crypt_rx_state(void) { return 0; }
__attribute__((weak)) int crypt_type(void) { return 0; }
__attribute__((weak)) int crypt_chan_lock(void) { return 0; }
__attribute__((weak)) int codec_ready(void) { return 1; }
__attribute__((weak)) int crypt_farm_seal(uint32_t s, uint32_t n, uint8_t f, uint8_t *p, int l, uint8_t m[2]) { (void)s;(void)n;(void)f;(void)p;(void)l; m[0]=0; m[1]=0; return 0; }
__attribute__((weak)) int crypt_farm_open(uint32_t s, uint32_t n, uint8_t f, uint8_t *p, int l, const uint8_t m[2]) { (void)s;(void)n;(void)f;(void)p;(void)l;(void)m; return 1; }
__attribute__((weak)) int flash_read(uint32_t a, void *o, uint32_t l) { (void)a;(void)o;(void)l; return 0; }
__attribute__((weak)) int flash_save(uint32_t a, const void *i, uint32_t l) { (void)a;(void)i;(void)l; return 1; }
