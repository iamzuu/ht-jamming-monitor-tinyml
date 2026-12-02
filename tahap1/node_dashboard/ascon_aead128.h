/* Ascon-AEAD128 (NIST SP 800-232) - implementasi ringkas, satu file.
   Diverifikasi terhadap KAT resmi ascon-c (LWC_AEAD_KAT_128_128.txt). */
#ifndef ASCON_AEAD128_H
#define ASCON_AEAD128_H
#include <stdint.h>
#include <string.h>

static inline uint64_t asc_ror(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }
static inline uint64_t asc_load(const uint8_t* b, size_t n) {
  uint64_t x = 0; for (size_t i = 0; i < n; i++) x |= (uint64_t)b[i] << (8 * i); return x;
}
static inline void asc_store(uint8_t* b, uint64_t x, size_t n) {
  for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(x >> (8 * i));
}
static inline uint64_t asc_pad(size_t n) { return (uint64_t)0x01 << (8 * n); }

static void asc_perm(uint64_t s[5], int rounds) {
  for (int r = 12 - rounds; r < 12; r++) {
    s[2] ^= (uint64_t)(((0xf - r) << 4) | r);
    s[0] ^= s[4]; s[4] ^= s[3]; s[2] ^= s[1];
    uint64_t t0 = ~s[0] & s[1], t1 = ~s[1] & s[2], t2 = ~s[2] & s[3], t3 = ~s[3] & s[4], t4 = ~s[4] & s[0];
    s[0] ^= t1; s[1] ^= t2; s[2] ^= t3; s[3] ^= t4; s[4] ^= t0;
    s[1] ^= s[0]; s[0] ^= s[4]; s[3] ^= s[2]; s[2] = ~s[2];
    s[0] ^= asc_ror(s[0], 19) ^ asc_ror(s[0], 28);
    s[1] ^= asc_ror(s[1], 61) ^ asc_ror(s[1], 39);
    s[2] ^= asc_ror(s[2], 1)  ^ asc_ror(s[2], 6);
    s[3] ^= asc_ror(s[3], 10) ^ asc_ror(s[3], 17);
    s[4] ^= asc_ror(s[4], 7)  ^ asc_ror(s[4], 41);
  }
}

static void asc_init_ad(uint64_t s[5], uint64_t k0, uint64_t k1,
                        const uint8_t* n, const uint8_t* ad, size_t adlen) {
  s[0] = 0x00001000808c0001ULL; s[1] = k0; s[2] = k1;
  s[3] = asc_load(n, 8); s[4] = asc_load(n + 8, 8);
  asc_perm(s, 12);
  s[3] ^= k0; s[4] ^= k1;
  if (adlen) {
    while (adlen >= 16) {
      s[0] ^= asc_load(ad, 8); s[1] ^= asc_load(ad + 8, 8);
      asc_perm(s, 8); ad += 16; adlen -= 16;
    }
    if (adlen >= 8) { s[0] ^= asc_load(ad, 8); s[1] ^= asc_load(ad + 8, adlen - 8) ^ asc_pad(adlen - 8); }
    else            { s[0] ^= asc_load(ad, adlen) ^ asc_pad(adlen); }
    asc_perm(s, 8);
  }
  s[4] ^= 0x8000000000000000ULL;
}

static void asc_final(uint64_t s[5], uint64_t k0, uint64_t k1, uint8_t tag[16]) {
  s[2] ^= k0; s[3] ^= k1;
  asc_perm(s, 12);
  asc_store(tag, s[3] ^ k0, 8); asc_store(tag + 8, s[4] ^ k1, 8);
}

/* c harus berukuran mlen; tag 16 byte */
static void ascon_aead128_encrypt(uint8_t* c, uint8_t tag[16], const uint8_t* m, size_t mlen,
                                  const uint8_t* ad, size_t adlen,
                                  const uint8_t n[16], const uint8_t k[16]) {
  uint64_t s[5], k0 = asc_load(k, 8), k1 = asc_load(k + 8, 8);
  asc_init_ad(s, k0, k1, n, ad, adlen);
  while (mlen >= 16) {
    s[0] ^= asc_load(m, 8); s[1] ^= asc_load(m + 8, 8);
    asc_store(c, s[0], 8); asc_store(c + 8, s[1], 8);
    asc_perm(s, 8); m += 16; c += 16; mlen -= 16;
  }
  if (mlen >= 8) {
    s[0] ^= asc_load(m, 8); s[1] ^= asc_load(m + 8, mlen - 8);
    asc_store(c, s[0], 8); asc_store(c + 8, s[1], mlen - 8);
    s[1] ^= asc_pad(mlen - 8);
  } else {
    s[0] ^= asc_load(m, mlen); asc_store(c, s[0], mlen); s[0] ^= asc_pad(mlen);
  }
  asc_final(s, k0, k1, tag);
}
#endif
