 /*
 * tombol.h — satu tombol (BOOT, GPIO0) dengan tiga jenis tekan:
 *   KLIK       : tekan singkat sekali
 *   KLIK_GANDA : dua tekan singkat dalam 400 ms
 *   TAHAN      : ditahan >= TOMBOL_TAHAN_MS (dikirim saat ambang tercapai)
 */
#ifndef TOMBOL_H
#define TOMBOL_H

#include <Arduino.h>
#include "pins.h"

#ifndef TOMBOL_TAHAN_MS
#define TOMBOL_TAHAN_MS 1000
#endif
#define TOMBOL_GANDA_MS 400
#define TOMBOL_DEBOUNCE 30

enum EventTombol { TB_TIDAK = 0, TB_KLIK, TB_KLIK_GANDA, TB_TAHAN };

static bool     tbDitekan = false, tbTahanTerkirim = false, tbMenunggu = false;
static uint32_t tbUbah = 0, tbTekan = 0, tbLepas = 0;

static void tombol_begin() { pinMode(PIN_TOMBOL, INPUT_PULLUP); }

static EventTombol tombol_baca() {
  uint32_t now = millis();
  bool d = (digitalRead(PIN_TOMBOL) == LOW);
  EventTombol ev = TB_TIDAK;

  if (d != tbDitekan && now - tbUbah > TOMBOL_DEBOUNCE) {
    tbDitekan = d;
    tbUbah = now;
    if (d) {
      tbTekan = now;
      tbTahanTerkirim = false;
    } else if (!tbTahanTerkirim) {
      if (tbMenunggu && now - tbLepas < TOMBOL_GANDA_MS) {
        tbMenunggu = false;
        return TB_KLIK_GANDA;
      }
      tbMenunggu = true;
      tbLepas = now;
    }
  }
  if (tbDitekan && !tbTahanTerkirim && now - tbTekan >= TOMBOL_TAHAN_MS) {
    tbTahanTerkirim = true;
    tbMenunggu = false;
    ev = TB_TAHAN;
  }
  if (tbMenunggu && !tbDitekan && now - tbLepas >= TOMBOL_GANDA_MS) {
    tbMenunggu = false;
    ev = TB_KLIK;
  }
  return ev;
}

#endif
