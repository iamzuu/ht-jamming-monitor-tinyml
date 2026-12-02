# node_sistem — firmware lengkap (ESP32 + SX1278 + OLED)

Node monitor pasif: mendeteksi jamming di kanal HT, lalu OLED menyarankan kanal berikutnya dari kunci bersama (Ascon-XOF128). Node A dan B dengan kunci dan hop yang sama selalu menampilkan kanal dan kode yang sama tanpa berkomunikasi. Rangkaian sama dengan sketch di `tahap1/` (pin ada di `pins.h`).

## Sebelum upload (harus sama di semua node)
1. `hop_kanal.h` → ganti `KUNCI_BERSAMA` (16 byte acak).
2. `kanal_ht.h` → isi `TABEL_KANAL_KHZ` sesuai kanal 1–16 di CHIRP.
3. `model_jamming.h` → ganti dengan hasil folder `pelatihan/` (`latih_model.py ... --zip3 ../node_sistem`). Selama masih placeholder, firmware memakai aturan ambang saja.
Serial: 115200 baud.

## Fitur
| Fitur | Keterangan |
|---|---|
| Deteksi TinyML | 20 fitur dari jendela 1 s, inferensi tiap 0,5 s, konfirmasi 3× berturut-turut, lepas 4× |
| Aturan ambang | RSSI > −70 dBm ≥ 10 s (pembanding) |
| Mode deteksi | `m0` AMBANG, `m1` TINYML, `m2` AND, `m3` OR (tersimpan di flash) |
| Saran kanal Ascon-XOF128 | Tidak pernah kembali ke 2 kanal terakhir, hop tersimpan di flash |
| Cek kanal tujuan | Saat jamming, RSSI kanal saran diukur tiap 2 s → "bersih/TERISI" |
| Kode verifikasi + sidik kunci | Kode 4 digit per hop; sidik kunci `XXXX-XXXX` untuk memastikan kedua node memakai kunci yang sama tanpa membuka kuncinya |
| Log anti-manipulasi | 32 kejadian terakhir di flash, setiap entri dirantai tag Ascon-XOF128 16 byte; `v` mendeteksi entri yang diubah |
| Self-test saat boot | Test vector resmi Ascon-XOF128, model C vs Keras, rantai log |
| OLED 4 halaman | MONITOR, SPEKTRUM + probabilitas kelas, SCAN 16 kanal, INFO. Alarm: layar berkedip |
| Benchmark | `b`: waktu Ascon hop, tag log, fitur, inferensi, ukur frame (untuk Tujuan poin e) |

## Tombol BOOT
klik = lompat (hop+1) · klik ganda = ganti halaman · tahan 2 s = batalkan lompatan (hop−1)

## Perintah Serial
`h` bantuan · `s` status · `b` benchmark · `t` self-test · `m0`–`m3` metode · `l` lihat log · `v` verifikasi log · `xHAPUS` hapus log · `0` reset hop · `k` sidik kunci · `p0`–`p3` halaman
Log tiap detik: `t_s,rssi,side_rel,ambang,ml,kelas,p_jam,jamming,hop,kanal`.

## Prosedur operator
1. OLED berkedip dan menampilkan "!! KEMUNGKINAN JAMMING — Pindah ke: KANAL x" beserta status kanal tujuan.
2. Operator A dan B menekan BOOT sekali, putar HT ke kanal itu, lalu saling sebut kode verifikasi.
3. Salah tekan: tahan BOOT 2 s.

## Batasan
- Kripto hanya mencegah penyerang menebak kanal berikutnya lebih dulu; jammer reaktif yang memindai semua kanal tetap bisa mengikuti.
- Perpindahan HT manual; sinkron bergantung jumlah tekan yang sama (dicek dengan kode verifikasi).
- Rantai log tidak mendeteksi pemotongan entri paling baru; kunci tertanam di firmware.
- Pemeriksaan kanal tujuan, scan, dan ukur lebar pita memindahkan frekuensi SX1278 sesaat (node tetap hanya menerima).
