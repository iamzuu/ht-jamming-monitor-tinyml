/*
  Node Monitor Pasif Deteksi Jamming Kanal HT
  ESP32 (DevKit V1) + SX1278 (Ra-02) + Buzzer + LED

  Tahap 1: membaca RSSI kanal HT, menghitung fitur per jendela,
  merekam dataset lewat Serial (CSV), dan alarm sementara berbasis aturan.
  Fungsi predict() nanti diganti model TinyML hasil pelatihan.

  Library: RadioLib (Library Manager, versi 6.x atau lebih baru)

  Perintah Serial Monitor (115200, kirim dengan Enter):
    0  = label IDLE        (semua HT diam)
    1  = label NORMAL      (HT A dan B bercakap)
    2  = label JAMMING     (HT C memancar terus)
    3  = label JAM_SUARA   (HT C memancar saat HT A/B bercakap)
    r  = mulai / berhenti merekam CSV
    c  = kalibrasi ulang noise floor (pastikan semua HT diam)
*/

#include <RadioLib.h>
#include <SPI.h>

// ================== PENGATURAN ==================
// Frekuensi kanal HT (MHz). Samakan dengan kanal 10 di CHIRP.
// Ganti ke 450.125 jika kanal 10 tetap memakai frekuensi bawaan.
const float FREQ_MHZ = 433.500;

// Lebar pita terima FSK (kHz). Pilihan valid SX1278: 10.4, 12.5, 15.6, 20.8, 25.0
const float RX_BW_KHZ = 15.6;

// Pin SX1278 (Ra-02) -> ESP32
const int PIN_NSS  = 5;
const int PIN_DIO0 = 26;
const int PIN_RST  = 14;
const int PIN_DIO1 = 27;
const int PIN_SCK  = 18;
const int PIN_MISO = 19;
const int PIN_MOSI = 23;

// Pin output
const int PIN_BUZZER = 25;   // lewat transistor S8050
const int PIN_LED_OK = 32;   // hijau
const int PIN_LED_JAM = 33;  // merah

// Pengambilan sampel
const int SAMPLE_MS   = 10;                       // 1 sampel RSSI tiap 10 ms
const int WINDOW_N    = 100;                      // 100 sampel = jendela 1 detik
const int STEP_N      = 50;                       // geser 0,5 detik

// Ambang
const float ACTIVE_MARGIN_DB = 15.0;  // sinyal aktif jika RSSI > noise floor + 15 dB
const float JAM_SECONDS      = 15.0;  // sinyal aktif terus > 15 s dianggap jamming (aturan sementara)
const int   VOTE_N           = 5;     // jamalarm aktif jika 3 dari 5 prediksi terakhir = jamming
const int   VOTE_ON          = 3;
// ================================================

SX1278 radio = new Module(PIN_NSS, PIN_DIO0, PIN_RST, PIN_DIO1);

float buf[WINDOW_N];
int   bufCount = 0;
float noiseFloor = -110.0;
float activeRun = 0.0;          // lama sinyal aktif berturut-turut (detik)
int   label = 0;
bool  logging = false;
int   votes[VOTE_N] = {0};
int   voteIdx = 0;
bool  jamAlarm = false;
const char* LABEL_NAME[] = {"IDLE", "NORMAL", "JAMMING", "JAM_SUARA"};

struct Features {
  float minv, maxv, mean, stdv, p25, p50, p75, activeRatio, run;
};

// ---------- utilitas ----------
float readRssi() {
  // false = RSSI kanal saat ini (bukan RSSI paket), true = tidak memaksa mode terima ulang
  return radio.getRSSI(false, true);
}

void calibrate() {
  Serial.println("# Kalibrasi noise floor 3 detik, pastikan semua HT diam...");
  float sum = 0; int n = 0;
  unsigned long t0 = millis();
  while (millis() - t0 < 3000) { sum += readRssi(); n++; delay(SAMPLE_MS); }
  noiseFloor = sum / n;
  Serial.printf("# Noise floor = %.1f dBm, ambang aktif = %.1f dBm\n",
                noiseFloor, noiseFloor + ACTIVE_MARGIN_DB);
}

int cmpFloat(const void* a, const void* b) {
  float x = *(const float*)a, y = *(const float*)b;
  return (x > y) - (x < y);
}

float percentile(float* sorted, int n, float p) {
  float idx = p * (n - 1);
  int lo = (int)idx; int hi = min(lo + 1, n - 1);
  return sorted[lo] + (idx - lo) * (sorted[hi] - sorted[lo]);
}

Features computeFeatures() {
  Features f;
  float s[WINDOW_N];
  memcpy(s, buf, sizeof(buf));
  qsort(s, WINDOW_N, sizeof(float), cmpFloat);

  float sum = 0, sq = 0; int active = 0;
  float thr = noiseFloor + ACTIVE_MARGIN_DB;
  for (int i = 0; i < WINDOW_N; i++) {
    sum += buf[i]; sq += buf[i] * buf[i];
    if (buf[i] > thr) active++;
  }
  f.minv = s[0];
  f.maxv = s[WINDOW_N - 1];
  f.mean = sum / WINDOW_N;
  f.stdv = sqrt(max(0.0f, sq / WINDOW_N - f.mean * f.mean));
  f.p25 = percentile(s, WINDOW_N, 0.25);
  f.p50 = percentile(s, WINDOW_N, 0.50);
  f.p75 = percentile(s, WINDOW_N, 0.75);
  f.activeRatio = (float)active / WINDOW_N;

  // lama sinyal aktif berturut-turut, diperbarui tiap langkah 0,5 s
  if (f.activeRatio > 0.9) activeRun += STEP_N * SAMPLE_MS / 1000.0;
  else activeRun = 0;
  f.run = activeRun;
  return f;
}

// ---------- klasifikasi ----------
// Aturan sementara. Nanti diganti fungsi model TinyML (mis. hasil emlearn/micromlgen).
// Keluaran: 1 = jamming, 0 = bukan jamming
int predict(const Features& f) {
  return (f.run >= JAM_SECONDS) ? 1 : 0;
}

void updateAlarm(int pred) {
  votes[voteIdx] = pred; voteIdx = (voteIdx + 1) % VOTE_N;
  int s = 0; for (int i = 0; i < VOTE_N; i++) s += votes[i];
  if (s >= VOTE_ON) jamAlarm = true;
  else if (s == 0) jamAlarm = false;

  digitalWrite(PIN_LED_JAM, jamAlarm ? HIGH : LOW);
  digitalWrite(PIN_LED_OK,  jamAlarm ? LOW  : HIGH);
  digitalWrite(PIN_BUZZER,  jamAlarm ? HIGH : LOW);
}

// ---------- serial ----------
void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c >= '0' && c <= '3') {
      label = c - '0';
      Serial.printf("# Label = %s\n", LABEL_NAME[label]);
    } else if (c == 'r') {
      logging = !logging;
      Serial.println(logging ? "# Rekam MULAI" : "# Rekam BERHENTI");
      if (logging)
        Serial.println("ms,label,min,max,mean,std,p25,p50,p75,active_ratio,active_run_s,pred");
    } else if (c == 'c') {
      calibrate();
    }
  }
}

// ---------- setup & loop ----------
void setup() {
  Serial.begin(115200);
  delay(500);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LED_OK, OUTPUT);
  pinMode(PIN_LED_JAM, OUTPUT);
  digitalWrite(PIN_LED_OK, HIGH);

  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_NSS);

  // Mode FSK dipakai hanya untuk menerima dan membaca RSSI (node tidak memancar)
  int st = radio.beginFSK(FREQ_MHZ, 4.8, 5.0, RX_BW_KHZ);
  if (st != RADIOLIB_ERR_NONE) {
    Serial.printf("# SX1278 gagal, kode %d. Cek kabel NSS/MISO/3V3.\n", st);
    while (true) { digitalWrite(PIN_LED_JAM, !digitalRead(PIN_LED_JAM)); delay(200); }
  }
  radio.startReceive();
  Serial.printf("# SX1278 OK, %.3f MHz, RxBW %.1f kHz\n", FREQ_MHZ, RX_BW_KHZ);

  // bunyi singkat tanda siap
  digitalWrite(PIN_BUZZER, HIGH); delay(100); digitalWrite(PIN_BUZZER, LOW);

  calibrate();
  Serial.println("# Kirim 0/1/2/3 untuk label, r untuk rekam, c untuk kalibrasi");
}

void loop() {
  static unsigned long next = millis();
  handleSerial();

  if ((long)(millis() - next) < 0) return;
  next += SAMPLE_MS;

  // geser buffer saat penuh
  if (bufCount < WINDOW_N) {
    buf[bufCount++] = readRssi();
    if (bufCount < WINDOW_N) return;
  } else {
    memmove(buf, buf + 1, (WINDOW_N - 1) * sizeof(float));
    buf[WINDOW_N - 1] = readRssi();
  }

  static int stepCounter = 0;
  if (++stepCounter < STEP_N) return;
  stepCounter = 0;

  Features f = computeFeatures();
  int pred = predict(f);
  updateAlarm(pred);

  if (logging) {
    Serial.printf("%lu,%s,%.1f,%.1f,%.2f,%.2f,%.1f,%.1f,%.1f,%.2f,%.1f,%d\n",
                  millis(), LABEL_NAME[label], f.minv, f.maxv, f.mean, f.stdv,
                  f.p25, f.p50, f.p75, f.activeRatio, f.run, pred);
  } else {
    Serial.printf("RSSI %.1f dBm | aktif %3.0f%% | run %4.1f s | %s\n",
                  buf[WINDOW_N - 1], f.activeRatio * 100, f.run,
                  jamAlarm ? "!!! JAMMING !!!" : "normal");
  }
}
