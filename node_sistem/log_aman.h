/*
 * log_aman.h — log kejadian jamming yang dirantai tag Ascon-XOF128.
 *
 *   tag[i] = Ascon-XOF128(KUNCI || "LOG" || tag[i-1] || entri[i])  (16 byte)
 *
 * Mengubah atau menghapus entri di tengah membuat verifikasi gagal mulai entri itu,
 * karena tag tidak bisa dihitung ulang tanpa kunci. Buffer melingkar 32 entri;
 * saat penuh, tag entri yang tertimpa disimpan sebagai "jangkar".
 * Batasan: memotong entri paling baru tidak terdeteksi oleh rantai saja.
 */
#ifndef LOG_AMAN_H
#define LOG_AMAN_H

#include <stdint.h>
#include <string.h>
#include "hop_kanal.h"

#define LOG_MAKS 32

typedef struct __attribute__((packed)) {
  uint32_t seq;         /* nomor urut kejadian */
  uint32_t t_mulai_s;   /* detik sejak node menyala */
  uint16_t durasi_s;
  int8_t   rssi_maks;   /* dBm */
  uint8_t  kanal;       /* 1..16 */
  uint32_t hop;
  uint8_t  metode;      /* 0 ambang, 1 tinyml, 2 AND, 3 OR */
  uint8_t  kelas;       /* indeks kelas ML (255 = tidak ada) */
  uint8_t  prob;        /* % probabilitas jamming maksimum */
} EntriLog;

typedef struct {
  uint32_t jumlah, berikut, seq;
  uint8_t  jangkar[16];
  EntriLog e[LOG_MAKS];
  uint8_t  tag[LOG_MAKS][16];
} StoreLog;

static void log_tag(const uint8_t prev[16], const EntriLog *e, uint8_t out[16]) {
  uint8_t in[16 + 3 + 16 + sizeof(EntriLog)];
  memcpy(in, KUNCI_BERSAMA, 16);
  in[16] = 'L'; in[17] = 'O'; in[18] = 'G';
  memcpy(in + 19, prev, 16);
  memcpy(in + 35, e, sizeof(EntriLog));
  ascon_xof128(out, 16, in, sizeof in);
}

static void log_tambah(StoreLog *s, EntriLog *e) {
  e->seq = ++s->seq;
  uint32_t idx = s->berikut % LOG_MAKS;
  const uint8_t *prev = (s->jumlah == 0) ? s->jangkar : s->tag[(idx + LOG_MAKS - 1) % LOG_MAKS];
  uint8_t tagBaru[16];
  log_tag(prev, e, tagBaru);
  if (s->jumlah == LOG_MAKS) memcpy(s->jangkar, s->tag[idx], 16);   /* entri tertua tertimpa */
  s->e[idx] = *e;
  memcpy(s->tag[idx], tagBaru, 16);
  s->berikut = (idx + 1) % LOG_MAKS;
  if (s->jumlah < LOG_MAKS) s->jumlah++;
}

/* Indeks urutan (0 = tertua) entri pertama yang rusak, atau -1 kalau utuh */
static int log_verifikasi(const StoreLog *s) {
  uint32_t mulai = (s->jumlah < LOG_MAKS) ? 0 : s->berikut;
  const uint8_t *prev = s->jangkar;
  uint8_t t[16];
  for (uint32_t i = 0; i < s->jumlah; i++) {
    uint32_t idx = (mulai + i) % LOG_MAKS;
    log_tag(prev, &s->e[idx], t);
    if (memcmp(t, s->tag[idx], 16) != 0) return (int)i;
    prev = s->tag[idx];
  }
  return -1;
}

static const EntriLog *log_ke(const StoreLog *s, uint32_t i) {   /* i = 0 tertua */
  uint32_t mulai = (s->jumlah < LOG_MAKS) ? 0 : s->berikut;
  return &s->e[(mulai + i) % LOG_MAKS];
}

#endif
