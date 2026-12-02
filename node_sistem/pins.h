/*
 * pins.h — pemetaan pin. Otomatis memilih ESP32-S3 atau ESP32 biasa.
 * Perangkat: ESP32 + SX1278 (Ra-02) + OLED SSD1306. Tidak perlu tombol tambahan:
 * tombol BOOT bawaan board (GPIO0) dipakai sebagai tombol.
 *
 * Ra-02 (SX1278) : NSS, SCK, MOSI, MISO, RST, 3V3, GND (DIO0 tidak dipakai)
 * OLED SSD1306   : SDA, SCL, 3V3, GND (I2C, alamat 0x3C)
 */
#ifndef PINS_H
#define PINS_H

#if defined(CONFIG_IDF_TARGET_ESP32S3)
  #define PIN_SX_NSS   10
  #define PIN_SX_MOSI  11
  #define PIN_SX_SCK   12
  #define PIN_SX_MISO  13
  #define PIN_SX_RST   14
  #define PIN_OLED_SDA  8
  #define PIN_OLED_SCL  9
#else  /* ESP32 biasa (DevKit V1 / WROOM) */
  #define PIN_SX_NSS    5
  #define PIN_SX_MOSI  23
  #define PIN_SX_SCK   18
  #define PIN_SX_MISO  19
  #define PIN_SX_RST   14
  #define PIN_OLED_SDA 21
  #define PIN_OLED_SCL 22
#endif

#define PIN_TOMBOL     0     /* tombol BOOT bawaan board */

/* LED indikator opsional. -1 = tidak dipakai.
 * ESP32 DevKit V1 punya LED biru di GPIO2 -> isi 2 kalau mau dipakai. */
#define PIN_LED       -1

#endif
