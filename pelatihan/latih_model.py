#!/usr/bin/env python3
"""
latih_model.py — melatih model TinyML deteksi jamming dari dataset node_dataset,
mengevaluasinya terhadap aturan ambang, lalu menghasilkan file untuk ESP32.

Pemakaian:
  python latih_model.py dataset/                       (data asli)
  python latih_model.py dataset_sintetis/              (uji pipeline)
  python latih_model.py dataset/ --zip3 ../node_sistem
Opsi: --epoch 300 --jendela 50 --langkah 10 --seed 42 --keluar hasil

Keluaran (folder hasil/):
  model_jamming.h        bobot model + normalisasi + vektor uji -> salin ke node_sistem/
  model.keras            model Keras
  model_int8.tflite      model TFLite int8 (untuk dokumentasi ukuran / TFLite Micro)
  laporan.md             metrik lengkap + paragraf siap tempel
  kurva_latih.png, confusion_matrix.png, pentingnya_fitur.png, perbandingan.png
"""
import argparse
import datetime
import os
import shutil

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from sklearn.metrics import (accuracy_score, classification_report, confusion_matrix,
                             f1_score, precision_score, recall_score)
from sklearn.utils.class_weight import compute_class_weight

from data_util import FS, adalah_jam, bentuk_jendela, muat_dataset
from fitur import NAMA_FITUR

# harus sama dengan firmware node_sistem
LANGKAH_FIRMWARE = 25       # inferensi tiap 0,5 s
K_KONFIRMASI = 3            # jamming dinyatakan setelah 3 inferensi berturut-turut
K_LEPAS = 4                 # alarm berhenti setelah 4 inferensi normal berturut-turut
AMBANG_PROB_JAM = 0.6       # jumlah probabilitas kelas JAM_*


# ---------------------------------------------------------------- split per sesi
def split_sesi(grup, y, seed):
    """Split berstrata per label di tingkat SESI (jendela satu sesi tidak terpecah)."""
    rng = np.random.default_rng(seed)
    latih, val, uji = [], [], []
    for lab in sorted(set(y)):
        sesi = np.array(sorted(set(grup[y == lab])))
        if len(sesi) < 3:
            raise SystemExit(f"Label {lab} hanya punya {len(sesi)} sesi. Minimal 3 sesi per label.")
        rng.shuffle(sesi)
        n_uji = max(1, int(round(0.15 * len(sesi))))
        n_val = max(1, int(round(0.15 * len(sesi))))
        uji += list(sesi[:n_uji])
        val += list(sesi[n_uji:n_uji + n_val])
        latih += list(sesi[n_uji + n_val:])
    return set(latih), set(val), set(uji)


# ---------------------------------------------------------------- emulasi firmware
def emulasi_konfirmasi(prob_jam):
    """Status alarm per inferensi dengan aturan konfirmasi firmware."""
    status, run_j, run_n, alarm = [], 0, 0, False
    for p in prob_jam:
        if p >= AMBANG_PROB_JAM:
            run_j, run_n = run_j + 1, 0
        else:
            run_n, run_j = run_n + 1, 0
        if not alarm and run_j >= K_KONFIRMASI:
            alarm = True
        elif alarm and run_n >= K_LEPAS:
            alarm = False
        status.append(alarm)
    return np.array(status)


def evaluasi_kejadian(prob_jam, ambang, y, grup, t):
    """Metrik tingkat sesi: deteksi, latensi, alarm palsu per menit."""
    hasil = {"model": {"lat": [], "terdeteksi": 0, "n_jam": 0, "alarm_palsu": 0, "menit_normal": 0.0},
             "ambang": {"lat": [], "terdeteksi": 0, "n_jam": 0, "alarm_palsu": 0, "menit_normal": 0.0}}
    for s in sorted(set(grup)):
        m = grup == s
        jam = adalah_jam(y[m][0])
        tt = t[m]
        st = {"model": emulasi_konfirmasi(prob_jam[m]), "ambang": ambang[m]}
        for nama, a in st.items():
            h = hasil[nama]
            if jam:
                h["n_jam"] += 1
                if a.any():
                    h["terdeteksi"] += 1
                    h["lat"].append(float(tt[np.argmax(a)]))
            else:
                h["menit_normal"] += (tt[-1] - tt[0] + 1.0) / 60.0
                h["alarm_palsu"] += int(np.sum(a[1:] & ~a[:-1]) + a[0])
    return hasil


# ---------------------------------------------------------------- ekspor C
def c_float(v):
    t = f"{float(v):.9g}"
    if not any(ch in t for ch in ".eEn"):
        t += ".0"
    return t + "f"


def fmt_arr(a):
    a = np.asarray(a, dtype=np.float32).ravel()
    baris = []
    for i in range(0, len(a), 8):
        baris.append("  " + ", ".join(c_float(v) for v in a[i:i + 8]))
    return "{\n" + ",\n".join(baris) + "\n}"


def tulis_header(path, model, kelas, mean, skala, uji_x, uji_p, info, sintetis):
    dense = [l for l in model.layers if l.__class__.__name__ == "Dense"]
    dims = [dense[0].get_weights()[0].shape[0]] + [l.get_weights()[1].shape[0] for l in dense]
    L = []
    L.append("/* model_jamming.h - DIHASILKAN OTOMATIS oleh latih_model.py. Jangan diedit manual.")
    L.append(f" * {info}")
    if sintetis:
        L.append(" * !! DILATIH DARI DATA SINTETIS - hanya untuk uji pipeline, bukan hasil penelitian !!")
    L.append(" */")
    L += ["#ifndef MODEL_JAMMING_H", "#define MODEL_JAMMING_H", "", "#include <stdint.h>", ""]
    L.append("#define ML_TERSEDIA 1")
    L.append(f"#define ML_SINTETIS {1 if sintetis else 0}")
    L.append(f"#define ML_N_FITUR {dims[0]}")
    L.append(f"#define ML_N_KELAS {dims[-1]}")
    L.append("#define ML_JENDELA 50")
    L.append(f"#define ML_N_LAPISAN {len(dense)}")
    L.append(f"#define ML_MAKS_NEURON {max(dims)}")
    L.append(f'#define ML_INFO "{info}"')
    L.append("")
    L.append("static const char *ML_LABEL[ML_N_KELAS] = {" + ", ".join(f'"{k}"' for k in kelas) + "};")
    L.append("static const uint8_t ML_ADALAH_JAM[ML_N_KELAS] = {" +
             ", ".join("1" if adalah_jam(k) else "0" for k in kelas) + "};")
    L.append("static const float ML_MEAN[ML_N_FITUR] = " + fmt_arr(mean) + ";")
    L.append("static const float ML_SKALA[ML_N_FITUR] = " + fmt_arr(skala) + ";")
    L.append("static const uint16_t ML_DIM[ML_N_LAPISAN + 1] = {" + ", ".join(map(str, dims)) + "};")
    for i, l in enumerate(dense):
        W, B = l.get_weights()
        L.append(f"static const float ML_W{i}[{W.size}] = " + fmt_arr(W) + ";  /* [in][out] */")
        L.append(f"static const float ML_B{i}[{B.size}] = " + fmt_arr(B) + ";")
    L.append("static const float *const ML_W[ML_N_LAPISAN] = {" +
             ", ".join(f"ML_W{i}" for i in range(len(dense))) + "};")
    L.append("static const float *const ML_B[ML_N_LAPISAN] = {" +
             ", ".join(f"ML_B{i}" for i in range(len(dense))) + "};")
    L.append("")
    L.append("/* vektor uji: fitur mentah -> probabilitas keluaran Keras (self-test firmware) */")
    L.append(f"#define ML_N_UJI {len(uji_x)}")
    L.append("static const float ML_UJI_FITUR[ML_N_UJI][ML_N_FITUR] = {")
    L.append(",\n".join("  " + fmt_arr(v).replace("\n", " ") for v in uji_x))
    L.append("};")
    L.append("static const float ML_UJI_PROB[ML_N_UJI][ML_N_KELAS] = {")
    L.append(",\n".join("  " + fmt_arr(v).replace("\n", " ") for v in uji_p))
    L.append("};")
    L += ["", "#endif", ""]
    open(path, "w").write("\n".join(L))


# ---------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("data", nargs="?", default="dataset")
    ap.add_argument("--keluar", default="hasil")
    ap.add_argument("--jendela", type=int, default=50)
    ap.add_argument("--langkah", type=int, default=10)
    ap.add_argument("--epoch", type=int, default=300)
    ap.add_argument("--seed", type=int, default=42)
    ap.add_argument("--zip3", default=None, help="folder node_sistem untuk disalin model_jamming.h")
    a = ap.parse_args()
    if a.jendela != 50:
        print("PERINGATAN: firmware memakai jendela 50. Ubah ML_JENDELA di firmware kalau mengganti ini.")

    import tensorflow as tf
    tf.keras.utils.set_random_seed(a.seed)
    os.makedirs(a.keluar, exist_ok=True)
    sintetis = ("sintetis" in os.path.abspath(a.data).lower() or
                os.path.exists(os.path.join(a.data if os.path.isdir(a.data) else os.path.dirname(a.data),
                                            "BACA_INI_DATA_SINTETIS.txt")))
    if sintetis:
        print("!! Dataset SINTETIS terdeteksi: hasil hanya untuk uji pipeline. !!")

    # 1) data
    df = muat_dataset(a.data)
    X, y, grup, t, _ = bentuk_jendela(df, a.jendela, a.langkah)
    Xe, ye, ge, te, ambang_e = bentuk_jendela(df, a.jendela, LANGKAH_FIRMWARE)
    kelas = sorted(str(k) for k in set(y))
    idx = {k: i for i, k in enumerate(kelas)}
    s_latih, s_val, s_uji = split_sesi(grup, y, a.seed)
    m_lat = np.isin(grup, list(s_latih))
    m_val = np.isin(grup, list(s_val))
    m_uji = np.isin(ge, list(s_uji))
    print(f"Jendela latih {m_lat.sum()}, validasi {m_val.sum()}, uji {m_uji.sum()} "
          f"| sesi {len(s_latih)}/{len(s_val)}/{len(s_uji)} | kelas {kelas}")

    # 2) normalisasi dari data latih
    mean = X[m_lat].mean(axis=0)
    std = X[m_lat].std(axis=0)
    konstan = [NAMA_FITUR[i] for i in range(len(std)) if std[i] < 1e-9]
    std[std < 1e-9] = 1.0
    skala = 1.0 / std
    norm = lambda Z: ((Z - mean) * skala).astype(np.float32)
    y_int = np.array([idx[k] for k in y])

    # 3) model
    model = tf.keras.Sequential([
        tf.keras.Input(shape=(X.shape[1],)),
        tf.keras.layers.Dense(24, activation="relu"),
        tf.keras.layers.Dropout(0.1),
        tf.keras.layers.Dense(12, activation="relu"),
        tf.keras.layers.Dense(len(kelas), activation="softmax"),
    ])
    model.compile(optimizer=tf.keras.optimizers.Adam(1e-3),
                  loss="sparse_categorical_crossentropy", metrics=["accuracy"])
    bobot = compute_class_weight("balanced", classes=np.arange(len(kelas)), y=y_int[m_lat])
    riwayat = model.fit(norm(X[m_lat]), y_int[m_lat], validation_data=(norm(X[m_val]), y_int[m_val]),
                        epochs=a.epoch, batch_size=64, verbose=0,
                        class_weight=dict(enumerate(bobot)),
                        callbacks=[tf.keras.callbacks.EarlyStopping(patience=25, restore_best_weights=True)])
    n_param = model.count_params()
    print(f"Selesai {len(riwayat.history['loss'])} epoch, {n_param} parameter")

    # 4) evaluasi multi-kelas (jendela uji, langkah firmware)
    P = model.predict(norm(Xe[m_uji]), verbose=0)
    y_uji = np.array([idx[k] for k in ye[m_uji]])
    y_pred = P.argmax(axis=1)
    lap_kelas = classification_report(y_uji, y_pred, labels=range(len(kelas)), target_names=kelas,
                                      digits=3, zero_division=0)
    cm = confusion_matrix(y_uji, y_pred, labels=range(len(kelas)))
    akurasi = accuracy_score(y_uji, y_pred)

    # 5) biner jamming vs bukan: model vs aturan ambang
    jam_idx = [i for i, k in enumerate(kelas) if adalah_jam(k)]
    p_jam = P[:, jam_idx].sum(axis=1) if jam_idx else np.zeros(len(P))
    yb = np.array([adalah_jam(k) for k in ye[m_uji]])
    pb_model = p_jam >= AMBANG_PROB_JAM
    pb_amb = ambang_e[m_uji]

    def biner(pred):
        tn = np.sum(~pred & ~yb)
        fp = np.sum(pred & ~yb)
        return {"akurasi": accuracy_score(yb, pred),
                "presisi": precision_score(yb, pred, zero_division=0),
                "recall": recall_score(yb, pred, zero_division=0),
                "f1": f1_score(yb, pred, zero_division=0),
                "fpr": fp / (fp + tn) if (fp + tn) else 0.0}
    bm, ba = biner(pb_model), biner(pb_amb)
    kej = evaluasi_kejadian(p_jam, ambang_e[m_uji], ye[m_uji], ge[m_uji], te[m_uji])

    # 6) pentingnya fitur (permutation, F1 biner)
    rng = np.random.default_rng(a.seed)
    Xu = Xe[m_uji].copy()
    f1_dasar = bm["f1"]
    penting = []
    for j in range(Xu.shape[1]):
        turun = []
        for _ in range(5):
            Xp = Xu.copy()
            Xp[:, j] = rng.permutation(Xp[:, j])
            pp = model.predict(norm(Xp), verbose=0)[:, jam_idx].sum(axis=1) >= AMBANG_PROB_JAM
            turun.append(f1_dasar - f1_score(yb, pp, zero_division=0))
        penting.append(float(np.mean(turun)))
    urut = np.argsort(penting)[::-1]

    # 7) ekspor header C + vektor uji
    tanggal = datetime.date.today().isoformat()
    info = (f"dilatih {tanggal}, {df['sesi'].nunique()} sesi, akurasi uji {akurasi:.3f}, "
            f"F1 jamming {bm['f1']:.3f}" + (", DATA SINTETIS" if sintetis else ""))
    pilih_uji = []
    for k in range(len(kelas)):
        ii = np.where(y_uji == k)[0]
        if len(ii):
            pilih_uji.append(ii[len(ii) // 2])
    while len(pilih_uji) < 5 and len(pilih_uji) < len(P):
        pilih_uji.append(len(P) // (len(pilih_uji) + 1))
    uji_x = Xe[m_uji][pilih_uji].astype(np.float32)
    uji_p = model.predict(norm(uji_x.astype(np.float64)), verbose=0)
    path_h = os.path.join(a.keluar, "model_jamming.h")
    tulis_header(path_h, model, kelas, mean, skala, uji_x, uji_p, info, sintetis)
    model.save(os.path.join(a.keluar, "model.keras"))
    if a.zip3:
        shutil.copy(path_h, os.path.join(a.zip3, "model_jamming.h"))
        print(f"model_jamming.h disalin ke {a.zip3}")

    # 8) TFLite int8 (dokumentasi ukuran)
    ukuran_tfl = "-"
    try:
        rep = norm(X[m_lat])

        def rep_data():
            for i in range(0, min(len(rep), 500)):
                yield [rep[i:i + 1]]
        conv = tf.lite.TFLiteConverter.from_keras_model(model)
        conv.optimizations = [tf.lite.Optimize.DEFAULT]
        conv.representative_dataset = rep_data
        conv.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
        conv.inference_input_type = tf.int8
        conv.inference_output_type = tf.int8
        tfl = conv.convert()
        open(os.path.join(a.keluar, "model_int8.tflite"), "wb").write(tfl)
        ukuran_tfl = f"{len(tfl)} byte"
    except Exception as e:                                     # noqa: BLE001
        print(f"Konversi TFLite dilewati: {e}")

    # 9) gambar
    h = riwayat.history
    fig, ax = plt.subplots(1, 2, figsize=(10, 3.5))
    ax[0].plot(h["loss"], label="latih"); ax[0].plot(h["val_loss"], label="validasi")
    ax[0].set_title("Loss"); ax[0].set_xlabel("epoch"); ax[0].legend()
    ax[1].plot(h["accuracy"], label="latih"); ax[1].plot(h["val_accuracy"], label="validasi")
    ax[1].set_title("Akurasi"); ax[1].set_xlabel("epoch"); ax[1].legend()
    fig.tight_layout(); fig.savefig(os.path.join(a.keluar, "kurva_latih.png"), dpi=130)

    fig, ax = plt.subplots(figsize=(5.5, 4.5))
    ax.imshow(cm, cmap="Blues")
    ax.set_xticks(range(len(kelas))); ax.set_xticklabels(kelas, rotation=30, fontsize=8)
    ax.set_yticks(range(len(kelas))); ax.set_yticklabels(kelas, fontsize=8)
    for i in range(len(kelas)):
        for j in range(len(kelas)):
            ax.text(j, i, cm[i, j], ha="center", va="center",
                    color="white" if cm[i, j] > cm.max() / 2 else "black")
    ax.set_xlabel("prediksi"); ax.set_ylabel("sebenarnya"); ax.set_title("Confusion matrix (data uji)")
    fig.tight_layout(); fig.savefig(os.path.join(a.keluar, "confusion_matrix.png"), dpi=130)

    fig, ax = plt.subplots(figsize=(7, 5))
    ax.barh([NAMA_FITUR[i] for i in urut][::-1], [penting[i] for i in urut][::-1])
    ax.set_xlabel("penurunan F1 jamming saat fitur diacak"); ax.set_title("Pentingnya fitur")
    fig.tight_layout(); fig.savefig(os.path.join(a.keluar, "pentingnya_fitur.png"), dpi=130)

    fig, ax = plt.subplots(figsize=(7, 3.5))
    met = ["akurasi", "presisi", "recall", "f1"]
    xx = np.arange(len(met))
    ax.bar(xx - 0.2, [bm[m] for m in met], 0.4, label="TinyML")
    ax.bar(xx + 0.2, [ba[m] for m in met], 0.4, label="Aturan ambang")
    ax.set_xticks(xx); ax.set_xticklabels(met); ax.set_ylim(0, 1.05); ax.legend()
    ax.set_title("Deteksi jamming: TinyML vs aturan ambang (data uji)")
    fig.tight_layout(); fig.savefig(os.path.join(a.keluar, "perbandingan.png"), dpi=130)

    # 10) laporan
    def kej_baris(nama, k):
        lat = np.median(k["lat"]) if k["lat"] else float("nan")
        fa = k["alarm_palsu"] / k["menit_normal"] if k["menit_normal"] else 0.0
        return (f"| {nama} | {k['terdeteksi']}/{k['n_jam']} | {lat:.1f} s | "
                f"{k['alarm_palsu']} ({fa:.2f}/menit) |")
    sesi_tabel = ["| Label | Sesi latih | Sesi validasi | Sesi uji |", "|---|---|---|---|"]
    for k in kelas:
        sk = set(grup[y == k])
        sesi_tabel.append(f"| {k} | {len(sk & s_latih)} | {len(sk & s_val)} | {len(sk & s_uji)} |")
    ukuran_c = n_param * 4
    km, ka = kej["model"], kej["ambang"]
    lat_m = np.median(km["lat"]) if km["lat"] else float("nan")
    lat_a = np.median(ka["lat"]) if ka["lat"] else float("nan")
    lap = f"""# Laporan Pelatihan Model TinyML Deteksi Jamming
{"> **PERINGATAN: dilatih dari DATA SINTETIS. Angka di bawah hanya bukti pipeline berjalan, bukan hasil penelitian.**" if sintetis else ""}

Tanggal: {tanggal} | Dataset: `{a.data}` | Seed: {a.seed}

## Dataset
- {df['sesi'].nunique()} sesi, {len(df)} frame ({len(df) / FS / 60:.1f} menit), {len(kelas)} kelas: {", ".join(kelas)}
- Jendela {a.jendela} frame (1 s); langkah latih {a.langkah} frame, langkah evaluasi {LANGKAH_FIRMWARE} frame (sama dengan firmware)
- Split per sesi (berstrata label), jadi jendela dari satu sesi tidak muncul di dua bagian:

{chr(10).join(sesi_tabel)}

## Model
- 20 fitur → Dense 24 (ReLU) → Dropout 0,1 → Dense 12 (ReLU) → Dense {len(kelas)} (softmax)
- {n_param} parameter; bobot float32 di firmware {ukuran_c} byte; TFLite int8 {ukuran_tfl}
- Normalisasi z-score dari data latih{"; fitur konstan: " + ", ".join(konstan) if konstan else ""}
- Dilatih {len(h['loss'])} epoch (early stopping, patience 25), class weight seimbang

## Hasil multi-kelas (data uji)
Akurasi: **{akurasi:.3f}**
```
{lap_kelas}
```
Confusion matrix (baris = sebenarnya, kolom = prediksi, urutan {kelas}):
```
{cm}
```

## Jamming vs bukan jamming: TinyML vs aturan ambang (per jendela 1 s)
| Metode | Akurasi | Presisi | Recall | F1 | FPR |
|---|---|---|---|---|---|
| TinyML (p_jam ≥ {AMBANG_PROB_JAM}) | {bm['akurasi']:.3f} | {bm['presisi']:.3f} | {bm['recall']:.3f} | {bm['f1']:.3f} | {bm['fpr']:.3f} |
| Aturan ambang (> −70 dBm ≥ 10 s) | {ba['akurasi']:.3f} | {ba['presisi']:.3f} | {ba['recall']:.3f} | {ba['f1']:.3f} | {ba['fpr']:.3f} |

## Tingkat kejadian (emulasi firmware: konfirmasi {K_KONFIRMASI}× inferensi, lepas {K_LEPAS}×)
| Metode | Sesi jamming terdeteksi | Median latensi | Alarm palsu di sesi non-jamming |
|---|---|---|---|
{kej_baris("TinyML", km)}
{kej_baris("Aturan ambang", ka)}

Latensi dihitung dari awal sesi rekam (jamming sudah aktif sejak awal sesi).

## Fitur paling berpengaruh (permutation importance, penurunan F1)
{chr(10).join(f"{r + 1}. `{NAMA_FITUR[i]}` ({penting[i]:.3f})" for r, i in enumerate(urut[:5]))}

## Paragraf siap tempel
Model TinyML berupa jaringan saraf tiruan 2 lapis tersembunyi dengan {n_param} parameter
({ukuran_c} byte bobot float32) dilatih dari {df['sesi'].nunique()} sesi rekaman SX1278 ({len(df) / FS / 60:.1f} menit)
menggunakan 20 fitur statistik, spektral, dan FEI per jendela 1 detik. Pada data uji yang dipisah per sesi,
model mencapai akurasi multi-kelas {akurasi:.3f} dan F1 deteksi jamming {bm['f1']:.3f}, dibandingkan
F1 {ba['f1']:.3f} untuk aturan ambang RSSI > −70 dBm selama 10 detik. Median latensi deteksi model
{lat_m:.1f} s, sedangkan aturan ambang {lat_a:.1f} s.
"""
    open(os.path.join(a.keluar, "laporan.md"), "w").write(lap)
    print(lap_kelas)
    print(f"Biner TinyML  : F1 {bm['f1']:.3f}  FPR {bm['fpr']:.3f}")
    print(f"Biner Ambang  : F1 {ba['f1']:.3f}  FPR {ba['fpr']:.3f}")
    print(f"Fitur teratas : {', '.join(NAMA_FITUR[i] for i in urut[:5])}")
    print(f"Hasil tersimpan di {a.keluar}/ (salin model_jamming.h ke folder node_sistem)")


if __name__ == "__main__":
    main()
