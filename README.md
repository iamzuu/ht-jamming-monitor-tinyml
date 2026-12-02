# ht-jamming-monitor-tinyml

Node monitor pasif untuk kanal radio HT (handy talky). ESP32 + SX1278 hanya mendengar (tidak memancar),
mendeteksi jamming dengan model TinyML kecil, lalu menyarankan kanal pindah yang diturunkan dari kunci bersama
dengan Ascon-XOF128. Dua node dengan kunci yang sama selalu menyarankan kanal yang sama tanpa saling berkomunikasi,
jadi penyerang yang tidak tahu kuncinya tidak bisa menebak kanal berikutnya lebih dulu.

Bagian keamanan:

- saran kanal dan kode verifikasi 4 digit dari Ascon-XOF128(kunci | "HOP" | nomor hop)
- sidik kunci `XXXX-XXXX` untuk mengecek dua node memakai kunci yang sama tanpa membuka kuncinya
- log kejadian di flash yang dirantai tag Ascon-XOF128, jadi entri yang diubah bisa dideteksi (`v` di Serial)
- self-test saat boot: vektor resmi Ascon-XOF128, model C vs Keras, rantai log

## Isi

```
node_sistem/        firmware lengkap (deteksi TinyML + saran kanal + log + OLED), lihat README di dalamnya
perekam_dataset/    sketch perekam frame 20 ms + rekam_serial.py (simpan sesi_*.csv untuk pelatihan)
pelatihan/          script Python: cek dataset, ekstraksi fitur, latih MLP, ekspor ke model_jamming.h
hasil_model_awal/   hasil pelatihan pertama (laporan.md, confusion matrix, model int8)
tahap1/             sketch tahap awal: monitor RSSI + aturan ambang, dan versi dashboard Wi-Fi
                    yang datanya dienkripsi Ascon-AEAD128 di ESP32 lalu didekripsi di browser
```

## Hasil awal (hasil_model_awal/laporan.md)

Dataset kecil: 12 sesi, sekitar 4 menit, 4 kelas (JAM_KONSTAN, JAM_PULSA, NORMAL, PTT).
Model MLP 20→24→12→4, 856 parameter (3,4 KB bobot float32).

| jamming vs bukan (per jendela 1 s) | akurasi | recall | FPR |
|---|---|---|---|
| TinyML | 0,955 | 0,936 | 0,026 |
| aturan ambang (> −70 dBm selama 10 s) | 0,635 | 0,269 | 0,000 |

Akurasi multi-kelas baru 0,80. NORMAL dan PTT masih sering tertukar, datanya perlu ditambah.

## Hardware

ESP32 DevKit V1, modul SX1278 (Ra-02) mode FSK, OLED SSD1306 128x64, buzzer, LED. Pin ada di `node_sistem/pins.h`.
Library: RadioLib 6.x, Adafruit SSD1306, Adafruit GFX.

## Keterbatasan

- Kripto hanya mencegah penebakan kanal berikutnya. Jammer reaktif yang memindai semua kanal tetap bisa mengikuti.
- Kunci tertanam di firmware. `KUNCI_BERSAMA` di `hop_kanal.h` adalah kunci bawaan, ganti sebelum dipakai.
- Rantai log tidak mendeteksi kalau entri paling baru dipotong.
- Dataset mentah tidak ikut di repo.

## Alur lengkap

1. Rekam: upload `perekam_dataset/`, lalu `python perekam_dataset/rekam_serial.py COM5 --folder dataset`.
   Pilih label (0-3), ketik `r` untuk mulai, nyalakan HT sesuai skenario, ketik `r` lagi untuk berhenti.
2. Latih: `cd pelatihan && python latih_model.py ../dataset --zip3 ../node_sistem`
3. Upload `node_sistem/`.
