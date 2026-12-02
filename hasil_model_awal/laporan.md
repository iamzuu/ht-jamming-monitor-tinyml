# Laporan Pelatihan Model TinyML Deteksi Jamming


Tanggal: 2026-11-07 | Dataset: `dsplit` | Seed: 42

## Dataset
- 12 sesi, 12004 frame (4.0 menit), 4 kelas: JAM_KONSTAN, JAM_PULSA, NORMAL, PTT
- Jendela 50 frame (1 s); langkah latih 10 frame, langkah evaluasi 25 frame (sama dengan firmware)
- Split per sesi (berstrata label), jadi jendela dari satu sesi tidak muncul di dua bagian:

| Label | Sesi latih | Sesi validasi | Sesi uji |
|---|---|---|---|
| JAM_KONSTAN | 1 | 1 | 1 |
| JAM_PULSA | 1 | 1 | 1 |
| NORMAL | 1 | 1 | 1 |
| PTT | 1 | 1 | 1 |

## Model
- 20 fitur → Dense 24 (ReLU) → Dropout 0,1 → Dense 12 (ReLU) → Dense 4 (softmax)
- 856 parameter; bobot float32 di firmware 3424 byte; TFLite int8 4440 byte
- Normalisasi z-score dari data latih; fitur konstan: pd_rate
- Dilatih 83 epoch (early stopping, patience 25), class weight seimbang

## Hasil multi-kelas (data uji)
Akurasi: **0.801**
```
              precision    recall  f1-score   support

 JAM_KONSTAN      1.000     1.000     1.000        39
   JAM_PULSA      0.946     0.897     0.921        39
      NORMAL      0.692     0.462     0.554        39
         PTT      0.611     0.846     0.710        39

    accuracy                          0.801       156
   macro avg      0.812     0.801     0.796       156
weighted avg      0.812     0.801     0.796       156

```
Confusion matrix (baris = sebenarnya, kolom = prediksi, urutan ['JAM_KONSTAN', 'JAM_PULSA', 'NORMAL', 'PTT']):
```
[[39  0  0  0]
 [ 0 35  4  0]
 [ 0  0 18 21]
 [ 0  2  4 33]]
```

## Jamming vs bukan jamming: TinyML vs aturan ambang (per jendela 1 s)
| Metode | Akurasi | Presisi | Recall | F1 | FPR |
|---|---|---|---|---|---|
| TinyML (p_jam ≥ 0.6) | 0.955 | 0.973 | 0.936 | 0.954 | 0.026 |
| Aturan ambang (> −70 dBm ≥ 10 s) | 0.635 | 1.000 | 0.269 | 0.424 | 0.000 |

## Tingkat kejadian (emulasi firmware: konfirmasi 3× inferensi, lepas 4×)
| Metode | Sesi jamming terdeteksi | Median latensi | Alarm palsu di sesi non-jamming |
|---|---|---|---|
| TinyML | 2/2 | 2.2 s | 0 (0.00/menit) |
| Aturan ambang | 1/2 | 10.0 s | 0 (0.00/menit) |

Latensi dihitung dari awal sesi rekam (jamming sudah aktif sejak awal sesi).

## Fitur paling berpengaruh (permutation importance, penurunan F1)
1. `asim` (0.177)
2. `c_mad_diff` (0.093)
3. `side_rel` (0.061)
4. `corr_c_side` (0.031)
5. `side_std` (0.029)

## Paragraf siap tempel
Model TinyML berupa jaringan saraf tiruan 2 lapis tersembunyi dengan 856 parameter
(3424 byte bobot float32) dilatih dari 12 sesi rekaman SX1278 (4.0 menit)
menggunakan 20 fitur statistik, spektral, dan FEI per jendela 1 detik. Pada data uji yang dipisah per sesi,
model mencapai akurasi multi-kelas 0.801 dan F1 deteksi jamming 0.954, dibandingkan
F1 0.424 untuk aturan ambang RSSI > −70 dBm selama 10 detik. Median latensi deteksi model
2.2 s, sedangkan aturan ambang 10.0 s.
