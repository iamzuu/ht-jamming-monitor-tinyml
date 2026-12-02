/*
  Node Monitor Pasif Deteksi Jamming Kanal HT + Dashboard Terenkripsi
  ESP32 (DevKit V1) + SX1278 (Ra-02) + Buzzer + LED + OLED

  ESP32 membuat Wi-Fi sendiri (access point). Buka http://192.168.4.1
  Data status dienkripsi Ascon-AEAD128 di ESP32, lalu didekripsi di browser
  dengan kunci yang dimasukkan pengguna. Kunci tidak pernah dikirim lewat Wi-Fi.

  Tahap 1: membaca RSSI kanal HT, menghitung fitur per jendela,
  merekam dataset lewat Serial (CSV), dan alarm sementara berbasis aturan.
  Fungsi predict() nanti diganti model TinyML hasil pelatihan.

  Library (Library Manager):
    - RadioLib (versi 6.x atau lebih baru)
    - Adafruit SSD1306 + Adafruit GFX Library (untuk OLED 0,96" I2C 128x64)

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
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include "ascon_aead128.h"
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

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

// OLED SSD1306 I2C
const int PIN_SDA = 21;
const int PIN_SCL = 22;
const uint8_t OLED_ADDR = 0x3C;     // ganti 0x3D jika OLED tidak tampil

// Pengambilan sampel
const int SAMPLE_MS   = 10;                       // 1 sampel RSSI tiap 10 ms
const int WINDOW_N    = 100;                      // 100 sampel = jendela 1 detik
const int STEP_N      = 50;                       // geser 0,5 detik

// Ambang
// Normal (kanal kosong) sekitar -100 dBm, saat HT bicara sekitar -47 dBm.
// Sinyal dianggap AKTIF jika RSSI di atas ambang ini (titik tengah keduanya).
const float RSSI_ACTIVE_DBM  = -70.0;
const float JAM_SECONDS      = 10.0;  // aktif terus >= 10 s => KEMUNGKINAN JAMMING

// Wi-Fi dashboard
const char* AP_SSID = "NodeMonitor-HT";
const char* AP_PASS = "monitor123";      // minimal 8 karakter
const char* NODE_ID = "N01";             // associated data (diautentikasi, tidak dienkripsi)

// Kunci Ascon-AEAD128 (16 byte). GANTI sebelum dipakai, lalu masukkan versi hex-nya di dashboard.
// Contoh di bawah = 000102030405060708090a0b0c0d0e0f
const uint8_t ASCON_KEY[16] = {0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,
                               0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f};
// ================================================

SX1278 radio = new Module(PIN_NSS, PIN_DIO0, PIN_RST, PIN_DIO1);
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
bool oledOk = false;
WebServer server(80);
uint8_t bootSalt[8];          // acak tiap menyala, agar nonce tidak berulang setelah reset
uint64_t msgCounter = 0;      // nomor urut pesan (bagian kedua nonce)
float lastRssi = -120, lastActive = 0, lastRun = 0;
bool resyncTiming = false;    // ISS-04: atur ulang jadwal sampling setelah kalibrasi

const char PAGE[] PROGMEM = R"rawliteral(
<!doctype html><html lang="id"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Node Monitor HT</title>
<style>
body{font-family:Arial,sans-serif;background:#fff;color:#000;margin:0;padding:16px;max-width:640px}
h1{font-size:20px;margin:0 0 4px}small{color:#555}
#st{font-size:28px;font-weight:bold;padding:12px;margin:12px 0;border:2px solid #000;text-align:center}
#st.jam{background:#000;color:#fff}
table{border-collapse:collapse;width:100%;margin:8px 0}td{border-bottom:1px solid #ccc;padding:6px 4px;font-size:15px}
td:first-child{color:#555;width:45%}
.mono{font-family:monospace;font-size:12px;word-break:break-all}
input{font-family:monospace;width:100%;box-sizing:border-box;padding:6px;margin:4px 0}
button{padding:6px 10px;margin:4px 4px 0 0;border:1px solid #000;background:#fff;cursor:pointer}
</style></head><body>
<h1>Node Monitor Kanal HT</h1><small>Data dari node dienkripsi Ascon-AEAD128 dan didekripsi di browser ini</small>
<p>Kunci (32 digit hex):<input id="key" placeholder="masukkan kunci"><button onclick="setKey()">Pakai kunci</button></p>
<div id="st">Masukkan kunci</div>
<table>
<tr><td>Frekuensi</td><td id="f">-</td></tr>
<tr><td>RSSI</td><td id="r">-</td></tr>
<tr><td>Sinyal aktif</td><td id="a">-</td></tr>
<tr><td>Lama sinyal aktif</td><td id="t">-</td></tr>
<tr><td>Nomor urut pesan</td><td id="cnt">-</td></tr>
<tr><td>Verifikasi tag</td><td id="v">-</td></tr>
<tr><td>Waktu enkripsi di ESP32</td><td id="us">-</td></tr>
<tr><td>Diterima / ditolak</td><td id="ok">0 / 0</td></tr>
</table>
<p>Ciphertext yang diterima:</p><div class="mono" id="ct">-</div>
<p><button onclick="testForge()">Uji pesan palsu</button><button onclick="testReplay()">Uji pesan ulang</button></p>
<div id="log" class="mono"></div>
<script>
// Ascon-AEAD128 (NIST SP 800-232) - dekripsi di browser, memakai BigInt
const ASCON = (() => {
  const M = (1n << 64n) - 1n;
  const ror = (x, n) => ((x >> BigInt(n)) | (x << BigInt(64 - n))) & M;
  const ld = (b, o, n) => { let x = 0n; for (let i = 0; i < n; i++) x |= BigInt(b[o + i]) << BigInt(8 * i); return x; };
  const st = (b, o, x, n) => { for (let i = 0; i < n; i++) b[o + i] = Number((x >> BigInt(8 * i)) & 0xffn); };
  const pad = n => 1n << BigInt(8 * n);
  function perm(s, rounds) {
    for (let r = 12 - rounds; r < 12; r++) {
      s[2] ^= BigInt(((0xf - r) << 4) | r);
      s[0] ^= s[4]; s[4] ^= s[3]; s[2] ^= s[1];
      const t = s.map((v, i) => (~v & M) & s[(i + 1) % 5]);
      for (let i = 0; i < 5; i++) s[i] ^= t[(i + 1) % 5];
      s[1] ^= s[0]; s[0] ^= s[4]; s[3] ^= s[2]; s[2] = ~s[2] & M;
      s[0] ^= ror(s[0], 19) ^ ror(s[0], 28);
      s[1] ^= ror(s[1], 61) ^ ror(s[1], 39);
      s[2] ^= ror(s[2], 1) ^ ror(s[2], 6);
      s[3] ^= ror(s[3], 10) ^ ror(s[3], 17);
      s[4] ^= ror(s[4], 7) ^ ror(s[4], 41);
    }
  }
  // mengembalikan Uint8Array plaintext, atau null jika tag tidak valid
  function decrypt(k, n, ad, c, tag) {
    const k0 = ld(k, 0, 8), k1 = ld(k, 8, 8);
    const s = [0x00001000808c0001n, k0, k1, ld(n, 0, 8), ld(n, 8, 8)];
    perm(s, 12); s[3] ^= k0; s[4] ^= k1;
    let o = 0, L = ad.length;
    if (L) {
      while (L >= 16) { s[0] ^= ld(ad, o, 8); s[1] ^= ld(ad, o + 8, 8); perm(s, 8); o += 16; L -= 16; }
      if (L >= 8) { s[0] ^= ld(ad, o, 8); s[1] ^= ld(ad, o + 8, L - 8) ^ pad(L - 8); }
      else s[0] ^= ld(ad, o, L) ^ pad(L);
      perm(s, 8);
    }
    s[4] ^= 0x8000000000000000n;
    const m = new Uint8Array(c.length); o = 0; L = c.length;
    while (L >= 16) {
      const c0 = ld(c, o, 8), c1 = ld(c, o + 8, 8);
      st(m, o, s[0] ^ c0, 8); st(m, o + 8, s[1] ^ c1, 8);
      s[0] = c0; s[1] = c1; perm(s, 8); o += 16; L -= 16;
    }
    if (L >= 8) {
      const c0 = ld(c, o, 8), c1 = ld(c, o + 8, L - 8);
      st(m, o, s[0] ^ c0, 8); st(m, o + 8, s[1] ^ c1, L - 8);
      s[0] = c0;
      const mask = (1n << BigInt(8 * (L - 8))) - 1n;
      s[1] = ((s[1] & ~mask & M) | c1) ^ pad(L - 8);
    } else {
      const c0 = ld(c, o, L);
      st(m, o, s[0] ^ c0, L);
      const mask = L ? (1n << BigInt(8 * L)) - 1n : 0n;
      s[0] = ((s[0] & ~mask & M) | c0) ^ pad(L);
    }
    s[2] ^= k0; s[3] ^= k1; perm(s, 12);
    const t = new Uint8Array(16); st(t, 0, s[3] ^ k0, 8); st(t, 8, s[4] ^ k1, 8);
    let d = 0; for (let i = 0; i < 16; i++) d |= t[i] ^ tag[i];
    return d === 0 ? m : null;
  }
  return { decrypt };
})();

let KEY=null,last=null,lastSalt='',lastCnt=-1,okN=0,badN=0;
const hex=s=>Uint8Array.from(s.match(/../g)||[],x=>parseInt(x,16));
const $=id=>document.getElementById(id);
function setKey(){const k=$('key').value.trim();if(!/^[0-9a-fA-F]{32}$/.test(k)){alert('Kunci harus 32 digit hex');return}KEY=hex(k);}
function log(s){$('log').innerHTML=new Date().toLocaleTimeString()+' '+s+'<br>'+$('log').innerHTML.slice(0,2000)}
function process(m,label){
  const n=hex(m.n),salt=m.n.slice(0,16),cnt=parseInt(m.n.slice(16),16);
  const ct=hex(m.c),tag=hex(m.t),ad=new TextEncoder().encode(m.id);
  const p=ASCON.decrypt(KEY,n,ad,ct,tag);
  if(!p){badN++;$('v').textContent='TIDAK VALID (ditolak)';log((label||'')+'pesan ditolak: tag tidak valid');return false}
  if(salt===lastSalt&&cnt<=lastCnt){badN++;$('v').textContent='Valid, tetapi pesan ulang (ditolak)';log((label||'')+'pesan ditolak: nomor urut '+cnt+' sudah pernah diterima');return false}
  lastSalt=salt;lastCnt=cnt;okN++;
  const d=JSON.parse(new TextDecoder().decode(p));
  $('f').textContent=d.f.toFixed(3)+' MHz';$('r').textContent=d.r.toFixed(1)+' dBm';
  $('a').textContent=d.a+' %';$('t').textContent=d.t.toFixed(1)+' s';$('cnt').textContent=cnt;
  $('v').textContent='Valid';
  const st=$('st');st.textContent=d.s==='JAMMING'?'KEMUNGKINAN JAMMING':(d.s==='AKTIF'?'Komunikasi':'Kanal kosong');
  st.className=d.s==='JAMMING'?'jam':'';
  return true;
}
async function poll(){
  try{const m=await (await fetch('/data')).json();last=m;
    $('ct').textContent=m.c;$('us').textContent=m.us+' µs';
    if(KEY)process(m);}catch(e){}
  $('ok').textContent=okN+' / '+badN;
}
function testForge(){if(!last||!KEY)return;const m={...last};const b=hex(m.c);b[0]^=1;
  m.c=Array.from(b,x=>x.toString(16).padStart(2,'0')).join('');process(m,'[uji palsu] ');$('ok').textContent=okN+' / '+badN}
function testReplay(){if(!last||!KEY)return;process(last,'[uji ulang] ');$('ok').textContent=okN+' / '+badN}
setInterval(poll,1000);
</script></body></html>
)rawliteral";

float buf[WINDOW_N];
int   bufCount = 0;
float noiseFloor = -110.0;
float activeRun = 0.0;          // lama sinyal aktif berturut-turut (detik)
int   label = 0;
bool  logging = false;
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

void oledMsg(const char* l1, const char* l2) {
  if (!oledOk) return;
  oled.clearDisplay();
  oled.setTextSize(1); oled.setTextColor(SSD1306_WHITE);
  oled.setCursor(0, 20); oled.println(l1);
  oled.setCursor(0, 34); oled.println(l2);
  oled.display();
}

// Tampilan: frekuensi, RSSI sekarang, noise floor, persen aktif, status, bar RSSI
void oledShow(float rssi, float activeRatio, float run) {
  if (!oledOk) return;
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);

  oled.setTextSize(1);
  oled.setCursor(0, 0);
  oled.printf("Frek: %.3f MHz", FREQ_MHZ);

  oled.setTextSize(2);
  oled.setCursor(0, 12);
  oled.printf("%.0f dBm", rssi);

  // bar RSSI: -120 dBm (kosong) sampai -20 dBm (penuh)
  int w = constrain((int)((rssi + 120.0) * 128.0 / 100.0), 0, 128);
  oled.drawRect(0, 31, 128, 6, SSD1306_WHITE);
  oled.fillRect(0, 31, w, 6, SSD1306_WHITE);

  oled.setTextSize(1);
  oled.setCursor(0, 40);
  oled.printf("Ambang %.0f Aktif %3.0f%%", RSSI_ACTIVE_DBM, activeRatio * 100);

  if (jamAlarm) {
    oled.fillRect(0, 51, 128, 13, SSD1306_WHITE);
    oled.setTextColor(SSD1306_BLACK);
    oled.setCursor(2, 54);
    oled.print("KEMUNGKINAN JAMMING");
  } else if (run > 0) {
    oled.setCursor(0, 54);
    oled.printf("Komunikasi %.1f s", run);
  } else {
    oled.setCursor(0, 54);
    oled.print("Kanal kosong");
  }
  if (logging) {                     // tanda sedang merekam
    oled.setTextColor(jamAlarm ? SSD1306_BLACK : SSD1306_WHITE);
    oled.setCursor(110, 54); oled.print("REC");
  }
  oled.display();
}

void calibrate() {
  oledMsg("Kalibrasi noise...", "Semua HT diam");
  Serial.println("# Kalibrasi noise floor 3 detik, pastikan semua HT diam...");
  float sum = 0; int n = 0;
  unsigned long t0 = millis();
  while (millis() - t0 < 3000) { sum += readRssi(); n++; delay(SAMPLE_MS); }
  noiseFloor = sum / n;
  Serial.printf("# Noise floor = %.1f dBm, ambang aktif = %.1f dBm\n",
                noiseFloor, RSSI_ACTIVE_DBM);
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
  float thr = RSSI_ACTIVE_DBM;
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
  jamAlarm = (pred == 1);

  digitalWrite(PIN_LED_JAM, jamAlarm ? HIGH : LOW);
  digitalWrite(PIN_LED_OK,  jamAlarm ? LOW  : HIGH);
  digitalWrite(PIN_BUZZER,  jamAlarm ? HIGH : LOW);
}

// ---------- dashboard terenkripsi ----------
void toHex(char* out, const uint8_t* b, size_t n) {
  static const char* H = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) { out[2*i] = H[b[i] >> 4]; out[2*i+1] = H[b[i] & 15]; }
  out[2*n] = 0;
}

void handleData() {
  char pt[128];
  const char* st = jamAlarm ? "JAMMING" : (lastRun > 0 ? "AKTIF" : "KOSONG");
  int len = snprintf(pt, sizeof(pt), "{\"f\":%.3f,\"r\":%.1f,\"a\":%.0f,\"t\":%.1f,\"s\":\"%s\"}",
                     FREQ_MHZ, lastRssi, lastActive * 100, lastRun, st);

  uint8_t nonce[16];                       // 8 byte salt acak + 8 byte counter
  memcpy(nonce, bootSalt, 8);
  msgCounter++;
  for (int i = 0; i < 8; i++) nonce[8 + i] = (uint8_t)(msgCounter >> (8 * (7 - i)));

  uint8_t ct[128], tag[16];
  unsigned long t0 = micros();
  ascon_aead128_encrypt(ct, tag, (const uint8_t*)pt, len,
                        (const uint8_t*)NODE_ID, strlen(NODE_ID), nonce, ASCON_KEY);
  unsigned long us = micros() - t0;

  char nH[33], cH[257], tH[33];
  toHex(nH, nonce, 16); toHex(cH, ct, len); toHex(tH, tag, 16);
  String js = String("{\"id\":\"") + NODE_ID + "\",\"n\":\"" + nH + "\",\"c\":\"" + cH +
              "\",\"t\":\"" + tH + "\",\"us\":" + us + "}";
  server.send(200, "application/json", js);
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
      resyncTiming = true;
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

  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);
  oledOk = oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (!oledOk) Serial.println("# OLED tidak terdeteksi, lanjut tanpa OLED");
  oledMsg("Node Monitor HT", "Memulai SX1278...");

  for (int i = 0; i < 8; i++) bootSalt[i] = (uint8_t)esp_random();
  WiFi.softAP(AP_SSID, AP_PASS);
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/data", handleData);
  server.begin();
  Serial.printf("# Dashboard: sambung ke Wi-Fi %s, buka http://%s\n",
                AP_SSID, WiFi.softAPIP().toString().c_str());

  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_NSS);

  // Mode FSK dipakai hanya untuk menerima dan membaca RSSI (node tidak memancar)
  int st = radio.beginFSK(FREQ_MHZ, 4.8, 5.0, RX_BW_KHZ);
  if (st != RADIOLIB_ERR_NONE) {
    Serial.printf("# SX1278 gagal, kode %d. Cek kabel NSS/MISO/3V3.\n", st);
    oledMsg("SX1278 GAGAL", "Cek kabel SPI/3V3");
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
  server.handleClient();
  if (resyncTiming) { next = millis(); resyncTiming = false; }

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
  oledShow(buf[WINDOW_N - 1], f.activeRatio, f.run);
  lastRssi = buf[WINDOW_N - 1]; lastActive = f.activeRatio; lastRun = f.run;

  if (logging) {
    Serial.printf("%lu,%s,%.1f,%.1f,%.2f,%.2f,%.1f,%.1f,%.1f,%.2f,%.1f,%d\n",
                  millis(), LABEL_NAME[label], f.minv, f.maxv, f.mean, f.stdv,
                  f.p25, f.p50, f.p75, f.activeRatio, f.run, pred);
  } else {
    Serial.printf("RSSI %.1f dBm | aktif %3.0f%% | run %4.1f s | %s\n",
                  buf[WINDOW_N - 1], f.activeRatio * 100, f.run,
                  jamAlarm ? "KEMUNGKINAN JAMMING" : (f.run > 0 ? "komunikasi" : "kanal kosong"));
  }
}
