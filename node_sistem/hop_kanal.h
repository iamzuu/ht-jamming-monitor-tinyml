/*
 * hop_kanal.h — saran kanal HT berbasis kunci bersama (Ascon-XOF128).
 *
 * Node A dan node B memakai KUNCI_BERSAMA dan TABEL_KANAL yang sama,
 * sehingga untuk nomor lompatan (hop) yang sama keduanya selalu
 * menghasilkan kanal dan kode verifikasi yang sama tanpa berkomunikasi.
 *
 *   masukan  = KUNCI (16 byte) || "HOP" || hop (4 byte, little-endian)
 *   keluaran = Ascon-XOF128(masukan), 8 byte
 *              byte 0..3 -> pemilihan kanal
 *              byte 4..5 -> kode verifikasi 4 digit hex
 *   kanal[h] = dipilih dari kanal selain kanal[h-1] dan kanal[h-2]
 *              -> tidak kembali ke kanal yang baru saja di-jamming
 */
#ifndef HOP_KANAL_H
#define HOP_KANAL_H

#include <stdint.h>
#include <string.h>
#include "ascon_xof128.h"
#include "kanal_ht.h"   /* TABEL_KANAL_KHZ, JUMLAH_KANAL, KANAL_AWAL */

/* ================== KONFIGURASI (HARUS SAMA DI SEMUA NODE) ================== */

/* GANTI kunci bawaan ini sebelum dipakai (lihat temuan ISS-10). 128 bit. */
static const uint8_t KUNCI_BERSAMA[16] = {
  0x3A, 0x91, 0x5C, 0x07, 0xE4, 0x2B, 0x88, 0xD6,
  0x10, 0x7F, 0xC3, 0x49, 0xA5, 0x6E, 0x02, 0xBD
};

/* ============================================================================ */

typedef struct {
  uint32_t hop;    /* nomor lompatan */
  uint8_t  kanal;  /* indeks 0..JUMLAH_KANAL-1 (tampilkan +1 ke operator) */
  uint16_t kode;   /* kode verifikasi, tampilkan sebagai %04X */
} HopState;

/* Satu langkah: hitung keluaran XOF untuk nomor hop tertentu */
static void hop_xof(uint32_t hop, uint8_t out[8]) {
  uint8_t in[16 + 3 + 4];
  memcpy(in, KUNCI_BERSAMA, 16);
  in[16] = 'H'; in[17] = 'O'; in[18] = 'P';
  in[19] = (uint8_t)(hop);
  in[20] = (uint8_t)(hop >> 8);
  in[21] = (uint8_t)(hop >> 16);
  in[22] = (uint8_t)(hop >> 24);
  ascon_xof128(out, 8, in, sizeof in);
}

/* Hitung kanal + kode untuk hop tertentu.
 * Rantai dihitung ulang dari hop 0, jadi cukup menyimpan nomor hop di NVS. */
static HopState hop_hitung(uint32_t hop) {
  HopState st;
  uint8_t o[8];
  uint8_t kanal = KANAL_AWAL;   /* kanal sekarang */
  uint8_t sebelum = 0xFF;       /* kanal sebelumnya (belum ada saat hop 0) */
  for (uint32_t h = 1; h <= hop; h++) {
    hop_xof(h, o);
    uint32_t r = (uint32_t)o[0] | ((uint32_t)o[1] << 8) |
                 ((uint32_t)o[2] << 16) | ((uint32_t)o[3] << 24);
    /* kandidat = semua kanal kecuali 2 kanal terakhir yang dipakai */
    uint8_t kandidat[JUMLAH_KANAL], m = 0;
    for (uint8_t i = 0; i < JUMLAH_KANAL; i++)
      if (i != kanal && i != sebelum) kandidat[m++] = i;
    sebelum = kanal;
    kanal = kandidat[r % m];
  }
  hop_xof(hop, o);
  st.hop = hop;
  st.kanal = kanal;
  st.kode = (uint16_t)((o[4] << 8) | o[5]);
  return st;
}

/* Sidik kunci: 4 byte dari Ascon-XOF128(KUNCI || "FPR"), format "AB12-CD34".
 * Dua node dengan sidik yang sama berarti memakai kunci yang sama,
 * tanpa perlu menampilkan kuncinya. */
static void sidik_kunci(char out[10]) {
  static const char HEXDIG[] = "0123456789ABCDEF";
  uint8_t in[16 + 3], o[4];
  memcpy(in, KUNCI_BERSAMA, 16);
  in[16] = 'F'; in[17] = 'P'; in[18] = 'R';
  ascon_xof128(o, 4, in, sizeof in);
  int k = 0;
  for (int i = 0; i < 4; i++) {
    if (i == 2) out[k++] = '-';
    out[k++] = HEXDIG[o[i] >> 4];
    out[k++] = HEXDIG[o[i] & 15];
  }
  out[k] = 0;
}

#endif
