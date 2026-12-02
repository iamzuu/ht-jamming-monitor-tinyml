# pelatihan — model TinyML deteksi jamming

## Pasang
`pip install -r requirements.txt` (Python 3.10–3.13)

## Alur
1. **Uji pipeline dulu (opsional)**: `python buat_data_sintetis.py` → membuat `dataset_sintetis/`. Data ini TIRUAN, jangan dilaporkan.
2. **Cek dataset**: `python cek_dataset.py dataset/` → `hasil_cek/` (ringkasan, contoh sinyal, sebaran fitur, peringatan kualitas).
3. **Latih**: `python latih_model.py dataset/ --zip3 ../node_sistem`
   - Jendela 1 s (50 frame), **20 fitur** (statistik waktu, duty cycle, crossing rate, lebar pita, korelasi pusat–samping, asimetri, FEI, laju PD, LNA)
   - Split latih/validasi/uji **per sesi** (tidak bocor antar-split), class weight seimbang, early stopping
   - Model MLP 20→24→12→kelas (~860 parameter, ±3,4 KB)

## Keluaran `hasil/`
| File | Isi |
|---|---|
| `model_jamming.h` | Bobot + normalisasi + vektor self-test → salin ke `node_sistem/` (otomatis dengan `--zip3`) |
| `laporan.md` | Metrik multi-kelas, **TinyML vs aturan ambang** (akurasi, presisi, recall, F1, FPR), latensi deteksi, alarm palsu/menit, fitur terpenting, paragraf siap tempel |
| `confusion_matrix.png`, `kurva_latih.png`, `perbandingan.png`, `pentingnya_fitur.png` | Gambar untuk proposal/laporan |
| `model.keras`, `model_int8.tflite` | Model Keras dan TFLite int8 (untuk mencantumkan ukuran / opsi TFLite Micro) |

`fitur.py` harus identik dengan `fitur.h` di firmware. Sudah diuji: selisih fitur C vs Python < 10⁻⁵ dan probabilitas C vs Keras < 10⁻⁶.
