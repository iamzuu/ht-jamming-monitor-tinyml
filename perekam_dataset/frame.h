/*
 * frame.h — satu pengukuran kanal (20 ms). Dipakai firmware dan uji di PC.
 * Urutan kolom sama dengan CSV dataset.
 */
#ifndef FRAME_H
#define FRAME_H

#include <stdint.h>

typedef struct {
  float   rssi, rssi_min, rssi_max;               /* kanal pusat, dBm */
  float   rssi_l2, rssi_l1, rssi_r1, rssi_r2;     /* pusat -200/-100/+100/+200 kHz, dBm */
  float   fei_khz;                                /* frequency error indicator, kHz */
  uint8_t pd;                                     /* preamble detect 0/1 */
  uint8_t lna;                                    /* gain LNA 1 (maks) .. 6 (min) */
} Frame;

#endif
