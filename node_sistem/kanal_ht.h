/*
 * kanal_ht.h — daftar kanal HT. HARUS sama di semua node dan sama dengan
 * memori kanal 1-16 yang diprogram ke WLN KD-C1 lewat CHIRP (tanpa CTCSS/DCS).
 * Contoh: 433,100-434,600 MHz, jarak 100 kHz. Sesuaikan dengan CHIRP kalian.
 */
#ifndef KANAL_HT_H
#define KANAL_HT_H

#include <stdint.h>

#define JUMLAH_KANAL 16
static const uint32_t TABEL_KANAL_KHZ[JUMLAH_KANAL] = {
  433100, 433200, 433300, 433400, 433500, 433600, 433700, 433800,
  433900, 434000, 434100, 434200, 434300, 434400, 434500, 434600
};

/* Kanal awal (indeks 0-based). Indeks 4 = KANAL 5 = 433,500 MHz */
#define KANAL_AWAL 4

#endif
