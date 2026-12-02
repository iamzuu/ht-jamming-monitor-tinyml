"""
data_util.py — memuat dataset node_dataset dan membentuk jendela + fitur.
Dipakai oleh cek_dataset.py dan latih_model.py.
"""
import glob
import os

import numpy as np
import pandas as pd

from fitur import KOLOM_FRAME, hitung_fitur

FS = 50                      # frame per detik (SAMPLE_MS 20)
AMBANG_RSSI = -70.0          # aturan ambang (Pembatasan Masalah poin d)
DURASI_AMBANG_S = 10.0


def muat_dataset(sumber):
    """sumber: file CSV, folder (semua sesi_*.csv atau dataset_gabungan.csv), atau list."""
    if isinstance(sumber, (list, tuple)):
        files = []
        for s in sumber:
            files += _daftar_file(s)
    else:
        files = _daftar_file(sumber)
    if not files:
        raise SystemExit(f"Tidak ada CSV ditemukan di {sumber}")
    df = pd.concat([pd.read_csv(f) for f in files], ignore_index=True)
    wajib = ["sesi", "t_ms", "label"] + KOLOM_FRAME
    kurang = [k for k in wajib if k not in df.columns]
    if kurang:
        raise SystemExit(f"Kolom tidak ada di dataset: {kurang}. Pakai data dari node_dataset v3.")
    df = df.dropna(subset=wajib).drop_duplicates(subset=["sesi", "t_ms"])
    return df.sort_values(["sesi", "t_ms"]).reset_index(drop=True)


def _daftar_file(s):
    if os.path.isfile(s):
        return [s]
    gab = os.path.join(s, "dataset_gabungan.csv")
    if os.path.isfile(gab):
        return [gab]
    return sorted(glob.glob(os.path.join(s, "sesi_*.csv")))


def status_ambang(rssi):
    """Aturan ambang per frame: True kalau RSSI > -70 dBm terus-menerus >= 10 s."""
    n_perlu = int(DURASI_AMBANG_S * FS)
    run = 0
    out = np.zeros(len(rssi), dtype=bool)
    for i, r in enumerate(rssi):
        run = run + 1 if r > AMBANG_RSSI else 0
        out[i] = run >= n_perlu
    return out


def bentuk_jendela(df, jendela=50, langkah=10):
    """Mengembalikan X (fitur), y (label teks), grup (sesi), t_akhir (detik), ambang (bool)."""
    X, y, grup, t_akhir, ambang = [], [], [], [], []
    for sesi, g in df.groupby("sesi", sort=True):
        frames = g[KOLOM_FRAME].to_numpy(dtype=np.float64)
        st = status_ambang(frames[:, 0])
        lab = g["label"].iloc[0]
        for e in range(jendela, len(frames) + 1, langkah):
            X.append(hitung_fitur(frames[e - jendela:e]))
            y.append(lab)
            grup.append(sesi)
            t_akhir.append(e / FS)
            ambang.append(st[e - 1])
    return (np.array(X), np.array(y), np.array(grup), np.array(t_akhir), np.array(ambang))


def adalah_jam(label):
    return str(label).upper().startswith("JAM")
