/*
 * sx1278_fsk.h — driver minimal SX1278 (Ra-02) mode FSK untuk pengukuran kanal.
 * Tanpa library radio: register diakses langsung lewat SPI.
 *
 * Satu "frame" (dipanggil tiap 20 ms) mengukur:
 *   rssi, rssi_min, rssi_max : 4 sampel RSSI di kanal pusat (jarak ~1 ms)
 *   rssi_l2, rssi_l1,
 *   rssi_r1, rssi_r2         : RSSI di pusat -200, -100, +100, +200 kHz (lebar pita)
 *   fei_khz                  : Frequency Error Indicator (RegFei 0x1D/0x1E)
 *   pd                       : flag Preamble Detect (RegIrqFlags1 bit 1)
 *   lna                      : gain LNA hasil AGC (RegLna bit 7-5, 1 = maks, 6 = min)
 * Durasi satu frame ~12 ms. Node hanya menerima, tidak pernah memancar.
 */
#ifndef SX1278_FSK_H
#define SX1278_FSK_H

#include <Arduino.h>
#include <SPI.h>
#include "pins.h"
#include "frame.h"

/* Koreksi hasil kalibrasi terhadap alat ukur acuan (dB). 0 = tanpa koreksi */
#ifndef RSSI_OFFSET_DB
#define RSSI_OFFSET_DB 0.0f
#endif

/* Titik ukur lebar pita relatif terhadap kanal pusat (kHz) */
static const int32_t OFFSET_KHZ[4] = {-200, -100, 100, 200};

#define SX_REG_OPMODE     0x01
#define SX_REG_FRF_MSB    0x06
#define SX_REG_FRF_MID    0x07
#define SX_REG_FRF_LSB    0x08
#define SX_REG_LNA        0x0C
#define SX_REG_RXCONFIG   0x0D
#define SX_REG_RSSI_CFG   0x0E
#define SX_REG_RSSI_VAL   0x11
#define SX_REG_RXBW       0x12
#define SX_REG_FEI_MSB    0x1D
#define SX_REG_FEI_LSB    0x1E
#define SX_REG_PREAMBLE   0x1F
#define SX_REG_IRQ1       0x3E
#define SX_REG_VERSION    0x42

/* RegOpMode (FSK, LowFrequencyModeOn=1 untuk pita 410-525 MHz) */
#define SX_MODE_SLEEP     0x08
#define SX_MODE_STANDBY   0x09
#define SX_MODE_RX        0x0D

/* RegRxConfig: AGC otomatis, tanpa AFC, tanpa trigger */
#define SX_RXCFG          0x08
#define SX_RESTART_PLL    0x20     /* restart receiver setelah ganti frekuensi */

#define FSTEP_HZ          61.03515625f   /* 32 MHz / 2^19 */

static SPISettings sxSpi(4000000, MSBFIRST, SPI_MODE0);
static uint32_t sxPusatKhz = 0;

static void sx_write(uint8_t reg, uint8_t val) {
  SPI.beginTransaction(sxSpi);
  digitalWrite(PIN_SX_NSS, LOW);
  SPI.transfer(reg | 0x80);
  SPI.transfer(val);
  digitalWrite(PIN_SX_NSS, HIGH);
  SPI.endTransaction();
}

static uint8_t sx_read(uint8_t reg) {
  SPI.beginTransaction(sxSpi);
  digitalWrite(PIN_SX_NSS, LOW);
  SPI.transfer(reg & 0x7F);
  uint8_t v = SPI.transfer(0x00);
  digitalWrite(PIN_SX_NSS, HIGH);
  SPI.endTransaction();
  return v;
}

/* Tulis Frf lalu restart receiver (tetap di mode RX) */
static void sx_tune(uint32_t khz) {
  uint64_t frf = ((uint64_t)khz * 1000ULL << 19) / 32000000ULL;
  sx_write(SX_REG_FRF_MSB, (uint8_t)(frf >> 16));
  sx_write(SX_REG_FRF_MID, (uint8_t)(frf >> 8));
  sx_write(SX_REG_FRF_LSB, (uint8_t)(frf));
  sx_write(SX_REG_RXCONFIG, SX_RXCFG | SX_RESTART_PLL);
}

static inline float sx_rssi() {
  return -(float)sx_read(SX_REG_RSSI_VAL) / 2.0f + RSSI_OFFSET_DB;
}

/* Ganti kanal pusat yang dipantau */
static void sx_set_khz(uint32_t khz) {
  sxPusatKhz = khz;
  sx_tune(khz);
  delay(2);
}

/* RSSI sesaat di frekuensi tertentu (untuk scan kanal), lalu kembali ke pusat */
static float sx_rssi_di(uint32_t khz, uint8_t nSampel) {
  sx_tune(khz);
  delayMicroseconds(1500);
  float s = 0;
  for (uint8_t i = 0; i < nSampel; i++) { s += sx_rssi(); delayMicroseconds(300); }
  sx_tune(sxPusatKhz);
  delayMicroseconds(1500);
  return s / nSampel;
}

/* Inisialisasi. false kalau modul tidak terbaca (cek kabel). */
static bool sx_begin(uint32_t khz) {
  pinMode(PIN_SX_NSS, OUTPUT);
  digitalWrite(PIN_SX_NSS, HIGH);
  pinMode(PIN_SX_RST, OUTPUT);
  digitalWrite(PIN_SX_RST, LOW);
  delay(2);
  digitalWrite(PIN_SX_RST, HIGH);
  delay(10);
  SPI.begin(PIN_SX_SCK, PIN_SX_MISO, PIN_SX_MOSI, PIN_SX_NSS);

  if (sx_read(SX_REG_VERSION) != 0x12) return false;

  sx_write(SX_REG_OPMODE, SX_MODE_SLEEP);
  delay(10);
  sx_write(SX_REG_OPMODE, SX_MODE_STANDBY);
  sx_write(SX_REG_RXBW, 0x0C);       /* RxBw 25 kHz (Mant 20, Exp 4) ~ lebar kanal HT */
  sx_write(SX_REG_RSSI_CFG, 0x02);   /* RSSI smoothing 8 sampel */
  sx_write(SX_REG_PREAMBLE, 0xAA);   /* preamble detector aktif, 2 byte, toleransi 10 */
  sx_write(SX_REG_RXCONFIG, SX_RXCFG);
  sx_write(SX_REG_OPMODE, SX_MODE_RX);
  sx_set_khz(khz);
  return true;
}

/* Ukur satu frame. Durasi ~12 ms. */
static void sx_ukur_frame(Frame *f) {
  /* 1) kanal pusat: 4 sampel RSSI + FEI + PD + LNA */
  float s = 0, mn = 0, mx = -200;
  for (uint8_t i = 0; i < 4; i++) {
    float r = sx_rssi();
    s += r;
    if (i == 0 || r < mn) mn = r;
    if (r > mx) mx = r;
    delayMicroseconds(1000);
  }
  f->rssi = s / 4.0f;
  f->rssi_min = mn;
  f->rssi_max = mx;
  int16_t fei = (int16_t)(((uint16_t)sx_read(SX_REG_FEI_MSB) << 8) | sx_read(SX_REG_FEI_LSB));
  f->fei_khz = fei * FSTEP_HZ / 1000.0f;
  f->pd = (sx_read(SX_REG_IRQ1) & 0x02) ? 1 : 0;
  f->lna = (sx_read(SX_REG_LNA) >> 5) & 0x07;

  /* 2) lebar pita: RSSI di 4 titik sekitar kanal */
  float *tujuan[4] = {&f->rssi_l2, &f->rssi_l1, &f->rssi_r1, &f->rssi_r2};
  for (uint8_t i = 0; i < 4; i++) {
    sx_tune((uint32_t)((int32_t)sxPusatKhz + OFFSET_KHZ[i]));
    delayMicroseconds(1500);
    *tujuan[i] = sx_rssi();
  }

  /* 3) kembali ke pusat (restart juga mengosongkan flag PD untuk frame berikutnya) */
  sx_tune(sxPusatKhz);
  delayMicroseconds(1500);
}

#endif
