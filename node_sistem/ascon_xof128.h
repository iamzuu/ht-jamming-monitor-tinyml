/*
 * ascon_xof128.h — Ascon-XOF128 (NIST SP 800-232), satu file, tanpa library.
 * Diuji terhadap test vector resmi ascon-c (LWC_XOF_KAT_128_512.txt).
 *
 * Pemakaian:
 *   uint8_t out[8];
 *   ascon_xof128(out, sizeof out, input, inputLen);
 */
#ifndef ASCON_XOF128_H
#define ASCON_XOF128_H

#include <stdint.h>
#include <stddef.h>

#define ASCON_XOF128_IV 0x0000080000CC0003ULL

static inline uint64_t ascon_ror(uint64_t x, int n) {
  return (x >> n) | (x << (64 - n));
}

/* Muat/simpan 8 byte little-endian (sesuai SP 800-232) */
static inline uint64_t ascon_load(const uint8_t *b, size_t n) {
  uint64_t x = 0;
  for (size_t i = 0; i < n; i++) x |= (uint64_t)b[i] << (8 * i);
  return x;
}
static inline void ascon_store(uint8_t *b, uint64_t x, size_t n) {
  for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(x >> (8 * i));
}

/* Permutasi Ascon-p[12] */
static void ascon_p12(uint64_t s[5]) {
  static const uint8_t RC[12] = {0xf0, 0xe1, 0xd2, 0xc3, 0xb4, 0xa5,
                                 0x96, 0x87, 0x78, 0x69, 0x5a, 0x4b};
  uint64_t x0 = s[0], x1 = s[1], x2 = s[2], x3 = s[3], x4 = s[4], t0, t1, t2, t3, t4;
  for (int r = 0; r < 12; r++) {
    x2 ^= RC[r];
    /* substitution layer */
    x0 ^= x4; x4 ^= x3; x2 ^= x1;
    t0 = ~x0 & x1; t1 = ~x1 & x2; t2 = ~x2 & x3; t3 = ~x3 & x4; t4 = ~x4 & x0;
    x0 ^= t1; x1 ^= t2; x2 ^= t3; x3 ^= t4; x4 ^= t0;
    x1 ^= x0; x0 ^= x4; x3 ^= x2; x2 = ~x2;
    /* linear diffusion layer */
    x0 ^= ascon_ror(x0, 19) ^ ascon_ror(x0, 28);
    x1 ^= ascon_ror(x1, 61) ^ ascon_ror(x1, 39);
    x2 ^= ascon_ror(x2, 1)  ^ ascon_ror(x2, 6);
    x3 ^= ascon_ror(x3, 10) ^ ascon_ror(x3, 17);
    x4 ^= ascon_ror(x4, 7)  ^ ascon_ror(x4, 41);
  }
  s[0] = x0; s[1] = x1; s[2] = x2; s[3] = x3; s[4] = x4;
}

/* Ascon-XOF128: out = XOF(in), panjang keluaran bebas (outlen byte) */
static void ascon_xof128(uint8_t *out, size_t outlen, const uint8_t *in, size_t inlen) {
  uint64_t s[5] = {ASCON_XOF128_IV, 0, 0, 0, 0};
  ascon_p12(s);

  /* absorb: rate 8 byte */
  while (inlen >= 8) {
    s[0] ^= ascon_load(in, 8);
    ascon_p12(s);
    in += 8; inlen -= 8;
  }
  s[0] ^= ascon_load(in, inlen);
  s[0] ^= 0x01ULL << (8 * inlen);   /* padding */
  ascon_p12(s);

  /* squeeze */
  while (outlen > 8) {
    ascon_store(out, s[0], 8);
    ascon_p12(s);
    out += 8; outlen -= 8;
  }
  ascon_store(out, s[0], outlen);
}

#endif
