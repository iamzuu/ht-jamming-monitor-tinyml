/*
 * node_sistem.ino — Node monitor pasif deteksi jamming HT (TinyML + aturan ambang)
 *                   dengan saran kanal berbasis kunci Ascon-XOF128
 * Perangkat : ESP32 / ESP32-S3 + SX1278 (Ra-02) + OLED SSD1306 (tanpa komponen lain)
 * Library   : Adafruit SSD1306, Adafruit GFX
 *
 * Fitur:
 *  - Pengukuran frame sama persis dengan node_dataset (10 kolom, 20 ms)
 *  - Deteksi: TinyML (20 fitur, jendela 1 s, inferensi tiap 0,5 s, konfirmasi 3x)
 *    dan aturan ambang (RSSI > -70 dBm >= 10 s); 4 mode: AMBANG, TINYML, AND, OR
 *  - Saran kanal dari Ascon-XOF128(kunci, hop): node A dan B selalu sama tanpa komunikasi
 *  - Cek kebersihan kanal tujuan, kode verifikasi, sidik kunci antar-node
 *  - Log kejadian jamming dirantai tag Ascon (anti-manipulasi), tersimpan di flash
 *  - Self-test saat boot: test vector Ascon resmi, model C vs Keras, rantai log
 *  - 4 halaman OLED + alarm layar berkedip; benchmark waktu kripto dan inferensi
 *
 * Tombol BOOT: klik = lompat kanal (hop+1) | klik ganda = ganti halaman | tahan 2 s = batal (hop-1)
 * Serial 115200: ketik h untuk daftar perintah.
 */
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>
#define TOMBOL_TAHAN_MS 2000
#include "pins.h"
#include "kanal_ht.h"
#include "sx1278_fsk.h"
#include "tombol.h"
#include "fitur.h"
#include "hop_kanal.h"
#include "log_aman.h"
#include "ml_infer.h"

/* ===================== KONFIGURASI ===================== */
#define SAMPLE_MS         20       /* harus sama dengan node_dataset */
#define LANGKAH_INFER     25       /* inferensi tiap 0,5 s */
#define K_KONFIRMASI      3        /* sama dengan latih_model.py */
#define K_LEPAS           4
#define AMBANG_PROB_JAM   0.6f
#define AMBANG_RSSI_DBM   -70.0f
#define DURASI_AMBANG_FR  500      /* 10 s x 50 frame */
#define KANAL_BERSIH_DBM  -100.0f  /* tujuan dianggap bersih bila RSSI di bawah ini */
#define TAMPIL_PINDAH_MS  15000
#define BAUD              115200
/* ======================================================= */

enum Metode { M_AMBANG = 0, M_TINYML, M_AND, M_OR };
const char *NAMA_METODE[] = {"AMBANG", "TINYML", "AND", "OR"};
const char *NAMA_HALAMAN[] = {"MONITOR", "SPEKTRUM", "SCAN", "INFO"};

Adafruit_SSD1306 oled(128, 64, &Wire, -1);
Preferences prefs;
StoreLog logStore;

/* ---------- state ---------- */
HopState st, saran;
uint8_t  metode = ML_TERSEDIA ? M_TINYML : M_AMBANG;
uint8_t  halaman = 0;
Frame    jendela[ML_JENDELA], linier[ML_JENDELA], fr;
uint16_t idxJendela = 0, frameSejakInfer = 0;
uint32_t nFrame = 0, runAmbang = 0;
bool     stAmbang = false, stMl = false, jamming = false;
uint8_t  runJ = 0, runN = 0;
float    fitur[N_FITUR], prob[ML_N_KELAS], pJam = 0;
int      kelasMl = -1;
uint32_t tInferUs = 0, tFiturUs = 0;
float    rssiTujuan = 0;
uint32_t cekTujuanBerikut = 0, waktuLompat = 0, scanBerikut = 0;
float    hasilScan[JUMLAH_KANAL];
char     sidik[10];
bool     logUtuh = true;
/* kejadian berjalan */
uint32_t kejMulai = 0;
float    kejRssiMaks = -127, kejProbMaks = 0;
uint8_t  kejKelas = 255;
uint32_t frameBerikut = 0, oledBerikut = 0, logSerialBerikut = 0;
float    sumRssi = 0, sumSide = 0;
uint16_t nRata = 0;

/* ---------- hop ---------- */
uint32_t ukurXofUs() {
  uint8_t o[8];
  uint32_t t0 = micros();
  hop_xof(st.hop, o);
  return micros() - t0;
}

void terapkanHop(uint32_t hopBaru) {
  st = hop_hitung(hopBaru);
  saran = hop_hitung(hopBaru + 1);
  prefs.putUInt("hop", st.hop);
  sx_set_khz(TABEL_KANAL_KHZ[st.kanal]);
  nFrame = 0; runAmbang = 0; stAmbang = stMl = false; runJ = runN = 0; idxJendela = 0;
  cekTujuanBerikut = 0;
  Serial.printf("# HOP %lu kanal=%u freq_khz=%lu kode=%04X saran_berikut=%u t_xof_us=%lu\n",
                (unsigned long)st.hop, st.kanal + 1, (unsigned long)TABEL_KANAL_KHZ[st.kanal],
                st.kode, saran.kanal + 1, (unsigned long)ukurXofUs());
}

/* ---------- log ---------- */
void simpanLog() { prefs.putBytes("log", &logStore, sizeof(logStore)); }

void muatLog() {
  if (prefs.getBytesLength("log") == sizeof(logStore)) prefs.getBytes("log", &logStore, sizeof(logStore));
  else memset(&logStore, 0, sizeof(logStore));
  logUtuh = (log_verifikasi(&logStore) < 0);
}

void cetakLog() {
  Serial.printf("# LOG %lu entri (maks %d)\n", (unsigned long)logStore.jumlah, LOG_MAKS);
  Serial.println("seq,t_mulai_s,durasi_s,rssi_maks,kanal,hop,metode,kelas,prob_pct,tag");
  uint32_t mulai = (logStore.jumlah < LOG_MAKS) ? 0 : logStore.berikut;
  for (uint32_t i = 0; i < logStore.jumlah; i++) {
    const EntriLog *e = log_ke(&logStore, i);
    const uint8_t *t = logStore.tag[(mulai + i) % LOG_MAKS];
#if ML_TERSEDIA
    const char *kl = e->kelas < ML_N_KELAS ? ML_LABEL[e->kelas] : "-";
#else
    const char *kl = "-";
#endif
    Serial.printf("%lu,%lu,%u,%d,%u,%lu,%s,%s,%u,", (unsigned long)e->seq, (unsigned long)e->t_mulai_s,
                  e->durasi_s, e->rssi_maks, e->kanal, (unsigned long)e->hop, NAMA_METODE[e->metode % 4],
                  kl, e->prob);
    for (int k = 0; k < 8; k++) Serial.printf("%02X", t[k]);
    Serial.println("...");
  }
}

void verifikasiLog() {
  int r = log_verifikasi(&logStore);
  logUtuh = (r < 0);
  if (r < 0) Serial.printf("# VERIFIKASI LOG: UTUH (%lu entri)\n", (unsigned long)logStore.jumlah);
  else Serial.printf("# VERIFIKASI LOG: RUSAK mulai entri ke-%d (urutan dari yang tertua)\n", r + 1);
}

/* ---------- kejadian ---------- */
void kejadianMulai() {
  kejMulai = millis();
  kejRssiMaks = fr.rssi;
  kejProbMaks = pJam;
  kejKelas = 255;
  Serial.printf("# JAMMING_MULAI metode=%s ambang=%d ml=%d p_jam=%.2f kanal=%u\n",
                NAMA_METODE[metode], stAmbang, stMl, pJam, st.kanal + 1);
}

void kejadianSelesai() {
  EntriLog e;
  memset(&e, 0, sizeof e);
  e.t_mulai_s = kejMulai / 1000;
  e.durasi_s = (uint16_t)min<uint32_t>((millis() - kejMulai) / 1000, 65535);
  e.rssi_maks = (int8_t)constrain((int)kejRssiMaks, -127, 0);
  e.kanal = st.kanal + 1;
  e.hop = st.hop;
  e.metode = metode;
  e.kelas = kejKelas;
  e.prob = (uint8_t)(kejProbMaks * 100);
  log_tambah(&logStore, &e);
  simpanLog();
  Serial.printf("# JAMMING_SELESAI seq=%lu durasi_s=%u rssi_maks=%d\n", (unsigned long)e.seq, e.durasi_s, e.rssi_maks);
}

/* ---------- deteksi ---------- */
void inferensi() {
  for (int i = 0; i < ML_JENDELA; i++) linier[i] = jendela[(idxJendela + i) % ML_JENDELA];
  uint32_t t0 = micros();
  hitung_fitur(linier, ML_JENDELA, fitur);
  tFiturUs = micros() - t0;
#if ML_TERSEDIA
  t0 = micros();
  ml_prediksi(fitur, prob);
  tInferUs = micros() - t0;
  pJam = ml_prob_jam(prob);
  kelasMl = 0;
  for (int k = 1; k < ML_N_KELAS; k++) if (prob[k] > prob[kelasMl]) kelasMl = k;
  if (pJam >= AMBANG_PROB_JAM) { runJ++; runN = 0; } else { runN++; runJ = 0; }
  if (!stMl && runJ >= K_KONFIRMASI) stMl = true;
  if (stMl && runN >= K_LEPAS) stMl = false;
#endif
}

bool gabung() {
  switch (metode) {
    case M_TINYML: return ML_TERSEDIA ? stMl : stAmbang;
    case M_AND:    return stAmbang && stMl;
    case M_OR:     return stAmbang || stMl;
    default:       return stAmbang;
  }
}

/* ---------- self-test ---------- */
bool selfTest(bool tampilkan) {
  static const uint8_t KAT0[8] = {0x47, 0x3D, 0x5E, 0x61, 0x64, 0xF5, 0x8B, 0x39};  /* Msg = "" */
  static const uint8_t KAT1[8] = {0x51, 0x43, 0x0E, 0x04, 0x38, 0xEC, 0xDF, 0x64};  /* Msg = 00 */
  uint8_t o[8], m = 0;
  ascon_xof128(o, 8, &m, 0);
  bool okAscon = memcmp(o, KAT0, 8) == 0;
  ascon_xof128(o, 8, &m, 1);
  okAscon = okAscon && memcmp(o, KAT1, 8) == 0;
#if ML_TERSEDIA
  float d = ml_selftest();
  bool okMl = d < 1e-4f;
#else
  float d = 0;
  bool okMl = true;
#endif
  logUtuh = (log_verifikasi(&logStore) < 0);
  Serial.printf("# SELFTEST ascon_kat=%s model=%s(maxdiff=%.2e) log=%s\n", okAscon ? "OK" : "GAGAL",
                ML_TERSEDIA ? (okMl ? "OK" : "GAGAL") : "TIDAK_ADA", d, logUtuh ? "UTUH" : "RUSAK");
  if (tampilkan) {
    oled.clearDisplay();
    oled.setTextSize(1);
    oled.setCursor(0, 0);  oled.print("SELF-TEST");
    oled.setCursor(0, 14); oled.printf("Ascon KAT : %s", okAscon ? "OK" : "GAGAL");
    oled.setCursor(0, 26); oled.printf("Model     : %s", ML_TERSEDIA ? (okMl ? "OK" : "GAGAL") : "BELUM ADA");
    oled.setCursor(0, 38); oled.printf("Log       : %s", logUtuh ? "UTUH" : "RUSAK");
    oled.setCursor(0, 50); oled.printf("Kunci %s", sidik);
    oled.display();
    delay(2500);
  }
  return okAscon && okMl;
}

void benchmark() {
  const int N = 1000;
  uint8_t o[8];
  uint32_t t0 = micros();
  for (int i = 0; i < N; i++) hop_xof((uint32_t)i, o);
  float tx = (float)(micros() - t0) / N;
  EntriLog e; uint8_t tg[16], prev[16] = {0};
  memset(&e, 0, sizeof e);
  t0 = micros();
  for (int i = 0; i < N; i++) { e.seq = i; log_tag(prev, &e, tg); }
  float tl = (float)(micros() - t0) / N;
  t0 = micros();
  for (int i = 0; i < 100; i++) hitung_fitur(linier, ML_JENDELA, fitur);
  float tf = (float)(micros() - t0) / 100;
  float ti = 0;
#if ML_TERSEDIA
  t0 = micros();
  for (int i = 0; i < N; i++) ml_prediksi(fitur, prob);
  ti = (float)(micros() - t0) / N;
#endif
  uint32_t t1 = micros();
  sx_ukur_frame(&fr);
  uint32_t tfr = micros() - t1;
  Serial.printf("# BENCH CPU=%luMHz | Ascon-XOF128 hop (23B->8B) %.2f us | tag log (%uB->16B) %.2f us | "
                "fitur %.1f us | inferensi %.1f us | ukur frame %lu us\n",
                (unsigned long)getCpuFrequencyMhz(), tx, (unsigned)(35 + sizeof(EntriLog)), tl, tf, ti,
                (unsigned long)tfr);
}

/* ---------- Serial ---------- */
String baris;
void cetakBantuan() {
  Serial.println(F("# Perintah: h bantuan | s status | b benchmark | t self-test | m0-m3 metode (AMBANG/TINYML/AND/OR)"));
  Serial.println(F("#   l tampilkan log | v verifikasi log | xHAPUS hapus log | 0 reset hop | k sidik kunci | p0-p3 halaman"));
}

void cetakStatus() {
  Serial.printf("# STATUS hop=%lu kanal=%u freq_khz=%lu kode=%04X metode=%s ambang=%d ml=%d p_jam=%.2f "
                "kelas=%s jamming=%d log=%lu(%s) kunci=%s model=\"%s\"\n",
                (unsigned long)st.hop, st.kanal + 1, (unsigned long)TABEL_KANAL_KHZ[st.kanal], st.kode,
                NAMA_METODE[metode], stAmbang, stMl, pJam,
                (ML_TERSEDIA && kelasMl >= 0) ? ML_LABEL[kelasMl] : "-", jamming,
                (unsigned long)logStore.jumlah, logUtuh ? "UTUH" : "RUSAK", sidik, ML_INFO);
}

void prosesPerintah(String p) {
  p.trim();
  if (p == "h") cetakBantuan();
  else if (p == "s") cetakStatus();
  else if (p == "b") benchmark();
  else if (p == "t") selfTest(false);
  else if (p == "l") cetakLog();
  else if (p == "v") verifikasiLog();
  else if (p == "k") Serial.printf("# SIDIK_KUNCI %s\n", sidik);
  else if (p == "0") { terapkanHop(0); waktuLompat = millis(); }
  else if (p == "xHAPUS") { memset(&logStore, 0, sizeof logStore); simpanLog(); logUtuh = true; Serial.println("# LOG DIHAPUS"); }
  else if (p.length() == 2 && p[0] == 'm' && p[1] >= '0' && p[1] <= '3') {
    metode = p[1] - '0';
    if (!ML_TERSEDIA && metode != M_AMBANG) Serial.println("# Model belum ada: TINYML/AND/OR memakai aturan ambang saja");
    prefs.putUChar("metode", metode);
    Serial.printf("# METODE %s\n", NAMA_METODE[metode]);
  } else if (p.length() == 2 && p[0] == 'p') halaman = (p[1] - '0') % 4;
  else if (p.length()) Serial.println("# Perintah tidak dikenal, ketik h");
}

void cekSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') { prosesPerintah(baris); baris = ""; }
    else if (baris.length() < 16) baris += c;
  }
}

/* ---------- OLED ---------- */
int tinggiBar(float dbm, int maks) {
  int h = (int)((dbm + 130.0f) * maks / 110.0f);
  return h < 0 ? 0 : (h > maks ? maks : h);
}

void tengah(const char *t, int y, int ukuran) {
  int16_t x1, y1; uint16_t w, h;
  oled.setTextSize(ukuran);
  oled.getTextBounds(t, 0, 0, &x1, &y1, &w, &h);
  oled.setCursor((128 - w) / 2, y);
  oled.print(t);
  oled.setTextSize(1);
}

void layarJamming() {
  char b[24];
  oled.fillRect(0, 0, 128, 10, SSD1306_WHITE);
  oled.setTextColor(SSD1306_BLACK);
  tengah("!! KEMUNGKINAN JAMMING", 1, 1);
  oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 12);
#if ML_TERSEDIA
  if (stMl && kelasMl >= 0) oled.printf("%s %.0f%%", ML_LABEL[kelasMl], pJam * 100);
  else
#endif
  oled.printf("RSSI %.0f dBm %lus", fr.rssi, (unsigned long)((millis() - kejMulai) / 1000));
  snprintf(b, sizeof b, "KANAL %u", saran.kanal + 1);
  oled.setCursor(0, 23); oled.print("Pindah ke:");
  tengah(b, 32, 2);
  oled.setCursor(0, 49);
  oled.printf("Tujuan %s %.0f", rssiTujuan < KANAL_BERSIH_DBM ? "bersih" : "TERISI", rssiTujuan);
  oled.setCursor(0, 57); oled.print("Klik BOOT = lompat");
}

void layarPindah() {
  char b[24];
  tengah("PINDAHKAN HT KE:", 0, 1);
  snprintf(b, sizeof b, "KANAL %u", st.kanal + 1);
  tengah(b, 11, 2);
  snprintf(b, sizeof b, "(%.3f MHz)", TABEL_KANAL_KHZ[st.kanal] / 1000.0);
  tengah(b, 29, 1);
  oled.setCursor(0, 42); oled.printf("Lompatan #%lu", (unsigned long)st.hop);
  oled.setCursor(0, 54); oled.printf("Kode verifikasi %04X", st.kode);
}

void halMonitor() {
  char b[24];
  oled.setCursor(0, 0); oled.printf("MONITOR %s", NAMA_METODE[metode]);
  oled.setCursor(92, 0); oled.printf("#%lu", (unsigned long)st.hop);
  snprintf(b, sizeof b, "KANAL %u", st.kanal + 1);
  tengah(b, 11, 2);
  snprintf(b, sizeof b, "%.3f MHz", TABEL_KANAL_KHZ[st.kanal] / 1000.0);
  tengah(b, 29, 1);
  oled.setCursor(0, 41); oled.printf("RSSI %.0f", fr.rssi);
  if (runAmbang) oled.printf(" ^%lus", (unsigned long)(runAmbang / 50));
#if ML_TERSEDIA
  oled.setCursor(78, 41); oled.printf("ML%3.0f%%", pJam * 100);
#endif
  oled.setCursor(0, 54); oled.printf("Kode %04X", st.kode);
  oled.setCursor(70, 54); oled.print(nFrame < ML_JENDELA ? "mulai.." : "AMAN");
}

void halSpektrum() {
  float v[5] = {fr.rssi_l2, fr.rssi_l1, fr.rssi, fr.rssi_r1, fr.rssi_r2};
  const char *lb[5] = {"-2", "-1", "C", "+1", "+2"};
  oled.setCursor(0, 0); oled.print("SPEKTRUM");
  for (int i = 0; i < 5; i++) {
    int x = i * 13, h = tinggiBar(v[i], 34);
    oled.fillRect(x, 46 - h, 10, h, SSD1306_WHITE);
    oled.setCursor(x + (i == 2 ? 2 : 0), 50); oled.print(lb[i]);
  }
  oled.setCursor(0, 57); oled.printf("FEI %.1fk G%u", fr.fei_khz, fr.lna);
#if ML_TERSEDIA
  for (int k = 0; k < ML_N_KELAS && k < 5; k++) {
    oled.setCursor(68, 10 + k * 10);
    char nm[6]; strncpy(nm, ML_LABEL[k], 5); nm[5] = 0;
    oled.printf("%-5s%3.0f", nm, prob[k] * 100);
  }
#else
  oled.setCursor(68, 20); oled.print("model");
  oled.setCursor(68, 30); oled.print("belum ada");
#endif
}

void halScan() {
  oled.setCursor(0, 0); oled.print("SCAN 16 KANAL");
  for (int i = 0; i < JUMLAH_KANAL; i++) {
    int x = i * 8, h = tinggiBar(hasilScan[i], 38);
    if (i == st.kanal) oled.drawRect(x, 50 - h, 7, h + 1, SSD1306_WHITE);
    else oled.fillRect(x, 50 - h, 7, h + 1, SSD1306_WHITE);
    if (i == saran.kanal) oled.drawFastHLine(x, 52, 7, SSD1306_WHITE);
  }
  oled.setCursor(0, 56); oled.print("kotak=skrg garis=saran");
}

void halInfo() {
  uint32_t up = millis() / 1000;
  oled.setCursor(0, 0);  oled.printf("INFO  up %luj%02lum", (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60));
  oled.setCursor(0, 10); oled.printf("Kejadian: %lu", (unsigned long)logStore.seq);
  oled.setCursor(0, 19); oled.printf("Log %lu  %s", (unsigned long)logStore.jumlah, logUtuh ? "UTUH" : "RUSAK!");
  oled.setCursor(0, 28); oled.printf("Kunci %s", sidik);
  oled.setCursor(0, 37); oled.printf("Fitur %luus ML %luus", (unsigned long)tFiturUs, (unsigned long)tInferUs);
  oled.setCursor(0, 46); oled.printf("Model: %s", ML_TERSEDIA ? (ML_SINTETIS ? "SINTETIS!" : "OK") : "belum");
  oled.setCursor(0, 55); oled.printf("Metode %s", NAMA_METODE[metode]);
}

void tampil() {
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  if (jamming) layarJamming();
  else if (waktuLompat && millis() - waktuLompat < TAMPIL_PINDAH_MS) layarPindah();
  else switch (halaman) {
    case 0: halMonitor(); break;
    case 1: halSpektrum(); break;
    case 2: halScan(); break;
    default: halInfo(); break;
  }
  oled.display();
  oled.invertDisplay(jamming && (millis() / 500) % 2);   /* alarm: layar berkedip */
}

/* ---------- setup / loop ---------- */
void setup() {
  Serial.begin(BAUD);
  tombol_begin();
  if (PIN_LED >= 0) pinMode(PIN_LED, OUTPUT);
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  Wire.setClock(400000);
  if (!oled.begin(SSD1306_SWITCHCAPVCC, 0x3C)) Serial.println("# ERROR OLED tidak terdeteksi");
  oled.setTextColor(SSD1306_WHITE);

  prefs.begin("hopnode", false);
  metode = prefs.getUChar("metode", metode);
  muatLog();
  sidik_kunci(sidik);
  for (int i = 0; i < JUMLAH_KANAL; i++) hasilScan[i] = -127;
#if ML_TERSEDIA
  for (int k = 0; k < ML_N_KELAS; k++) prob[k] = 0;
#endif

  if (!sx_begin(TABEL_KANAL_KHZ[KANAL_AWAL])) {
    Serial.println("# ERROR SX1278 tidak terdeteksi, cek kabel SPI");
    oled.clearDisplay(); oled.setCursor(0, 0); oled.print("SX1278 TIDAK TERBACA"); oled.display();
    while (true) delay(1000);
  }
  Serial.printf("# READY node_sistem | model: %s | kunci %s\n", ML_INFO, sidik);
  selfTest(true);
  terapkanHop(prefs.getUInt("hop", 0));
  cetakBantuan();
  Serial.println("t_s,rssi,side_rel,ambang,ml,kelas,p_jam,jamming,hop,kanal");
}

void loop() {
  uint32_t now = millis();
  switch (tombol_baca()) {
    case TB_KLIK:       terapkanHop(st.hop + 1); waktuLompat = millis(); break;
    case TB_KLIK_GANDA: halaman = (halaman + 1) % 4; break;
    case TB_TAHAN:      if (st.hop > 0) { terapkanHop(st.hop - 1); waktuLompat = millis(); } break;
    default: break;
  }
  cekSerial();

  /* frame + deteksi */
  if ((int32_t)(now - frameBerikut) >= 0) {
    frameBerikut += SAMPLE_MS;
    if ((int32_t)(now - frameBerikut) > SAMPLE_MS) frameBerikut = now + SAMPLE_MS;
    sx_ukur_frame(&fr);
    jendela[idxJendela] = fr;
    idxJendela = (idxJendela + 1) % ML_JENDELA;
    nFrame++;
    runAmbang = (fr.rssi > AMBANG_RSSI_DBM) ? runAmbang + 1 : 0;
    stAmbang = runAmbang >= DURASI_AMBANG_FR;
    if (nFrame >= ML_JENDELA && ++frameSejakInfer >= LANGKAH_INFER) { frameSejakInfer = 0; inferensi(); }
    sumRssi += fr.rssi;
    sumSide += (fr.rssi_l2 + fr.rssi_l1 + fr.rssi_r1 + fr.rssi_r2) / 4 - fr.rssi;
    nRata++;

    bool baru = gabung();
    if (baru && !jamming) kejadianMulai();
    if (!baru && jamming) kejadianSelesai();
    jamming = baru;
    if (jamming) {
      if (fr.rssi > kejRssiMaks) kejRssiMaks = fr.rssi;
      if (pJam > kejProbMaks) kejProbMaks = pJam;
#if ML_TERSEDIA
      if (stMl && kelasMl >= 0 && ML_ADALAH_JAM[kelasMl]) kejKelas = kelasMl;
#endif
      if ((int32_t)(now - cekTujuanBerikut) >= 0) {          /* cek kanal tujuan tiap 2 s */
        rssiTujuan = sx_rssi_di(TABEL_KANAL_KHZ[saran.kanal], 3);
        cekTujuanBerikut = now + 2000;
      }
    }
    if (PIN_LED >= 0) digitalWrite(PIN_LED, jamming && (now / 250) % 2);
  }

  /* scan 16 kanal saat halaman SCAN (tidak saat jamming) */
  if (halaman == 2 && !jamming && (int32_t)(now - scanBerikut) >= 0) {
    for (int i = 0; i < JUMLAH_KANAL; i++) hasilScan[i] = sx_rssi_di(TABEL_KANAL_KHZ[i], 2);
    scanBerikut = millis() + 1500;
  }

  /* log Serial tiap detik */
  if ((int32_t)(now - logSerialBerikut) >= 0 && nRata) {
    logSerialBerikut = now + 1000;
    Serial.printf("%lu,%.1f,%.1f,%d,%d,%s,%.2f,%d,%lu,%u\n", (unsigned long)(now / 1000), sumRssi / nRata,
                  sumSide / nRata, stAmbang, stMl, (ML_TERSEDIA && kelasMl >= 0) ? ML_LABEL[kelasMl] : "-",
                  pJam, jamming, (unsigned long)st.hop, st.kanal + 1);
    sumRssi = sumSide = 0;
    nRata = 0;
  }

  if ((int32_t)(now - oledBerikut) >= 0) {
    oledBerikut = now + 200;
    tampil();
  }
}
