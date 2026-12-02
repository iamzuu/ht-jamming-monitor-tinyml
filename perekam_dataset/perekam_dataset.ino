/*
  perekam_dataset — rekam frame kanal HT untuk pelatihan model.
  ESP32 + SX1278 (Ra-02), rangkaian sama dengan node_sistem (lihat pins.h).

  Satu frame tiap 20 ms (50 frame/s), 10 kolom sama dengan frame.h dan pelatihan/fitur.py.
  Simpan ke file di laptop pakai rekam_serial.py (satu file CSV per sesi).

  Perintah Serial (115200):
    0 = JAM_KONSTAN   1 = JAM_PULSA   2 = NORMAL   3 = PTT
    r = mulai / berhenti sesi
    k = pindah ke kanal berikutnya (default KANAL_AWAL di kanal_ht.h)

  Header .h di folder ini disalin dari node_sistem/. Kalau driver di sana diubah, salin ulang.
*/

#include <SPI.h>
#include "pins.h"
#include "kanal_ht.h"
#include "sx1278_fsk.h"

#define SAMPLE_MS 20   // harus sama dengan node_sistem dan FS di pelatihan/data_util.py

const char* LABEL[] = {"JAM_KONSTAN", "JAM_PULSA", "NORMAL", "PTT"};
int label = 2;
int kanal = KANAL_AWAL;
bool rekam = false;
uint32_t tMulai = 0, frameBerikut = 0, nFrame = 0;
Frame fr;

void cekSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c >= '0' && c <= '3') {
      if (rekam) { Serial.println("# label tidak bisa diganti saat merekam"); continue; }
      label = c - '0';
      Serial.printf("# label = %s\n", LABEL[label]);
    } else if (c == 'r') {
      rekam = !rekam;
      if (rekam) {
        tMulai = millis(); nFrame = 0;
        Serial.printf("# MULAI %s %lu\n", LABEL[label], (unsigned long)TABEL_KANAL_KHZ[kanal]);
        Serial.println("t_ms,label,rssi,rssi_min,rssi_max,rssi_l2,rssi_l1,rssi_r1,rssi_r2,fei_khz,pd,lna");
      } else {
        Serial.printf("# SELESAI %lu frame\n", (unsigned long)nFrame);
      }
    } else if (c == 'k' && !rekam) {
      kanal = (kanal + 1) % JUMLAH_KANAL;
      sx_set_khz(TABEL_KANAL_KHZ[kanal]);
      Serial.printf("# kanal %d (%.3f MHz)\n", kanal + 1, TABEL_KANAL_KHZ[kanal] / 1000.0);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);
  if (!sx_begin(TABEL_KANAL_KHZ[kanal])) {
    Serial.println("# ERROR SX1278 tidak terdeteksi, cek kabel SPI");
    while (true) delay(1000);
  }
  Serial.printf("# READY perekam_dataset | kanal %d (%.3f MHz) | label %s\n",
                kanal + 1, TABEL_KANAL_KHZ[kanal] / 1000.0, LABEL[label]);
  Serial.println("# 0-3 pilih label, r mulai/berhenti");
  frameBerikut = millis();
}

void loop() {
  cekSerial();
  uint32_t now = millis();
  if ((int32_t)(now - frameBerikut) < 0) return;
  frameBerikut += SAMPLE_MS;
  if ((int32_t)(now - frameBerikut) > SAMPLE_MS) frameBerikut = now + SAMPLE_MS;

  sx_ukur_frame(&fr);
  if (!rekam) return;
  nFrame++;
  Serial.printf("D,%lu,%s,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.2f,%u,%u\n",
                (unsigned long)(now - tMulai), LABEL[label], fr.rssi, fr.rssi_min, fr.rssi_max,
                fr.rssi_l2, fr.rssi_l1, fr.rssi_r1, fr.rssi_r2, fr.fei_khz, fr.pd, fr.lna);
}
