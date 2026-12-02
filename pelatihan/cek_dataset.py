#!/usr/bin/env python3
"""
cek_dataset.py — memeriksa dataset sebelum dilatih.

Pemakaian: python cek_dataset.py [dataset/] [--keluar hasil_cek]

Keluaran (folder hasil_cek/):
  ringkasan.txt          jumlah sesi, frame, dan menit per label + pemeriksaan kualitas
  contoh_sinyal.png      10 detik pertama tiap label (RSSI pusat dan rata-rata samping)
  sebaran_rssi.png       boxplot RSSI pusat per label
  sebaran_fitur.png      boxplot 8 fitur utama per label (jendela 1 s)
"""
import argparse
import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

from data_util import FS, bentuk_jendela, muat_dataset
from fitur import NAMA_FITUR


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("data", nargs="?", default="dataset")
    ap.add_argument("--keluar", default="hasil_cek")
    a = ap.parse_args()
    os.makedirs(a.keluar, exist_ok=True)
    df = muat_dataset(a.data)
    labels = sorted(df["label"].unique())

    baris = ["RINGKASAN DATASET", "=" * 60,
             f"{'label':<14}{'sesi':>6}{'frame':>10}{'menit':>8}{'rssi_mean':>11}{'rssi_std':>10}"]
    peringatan = []
    for lab in labels:
        g = df[df["label"] == lab]
        ns = g["sesi"].nunique()
        baris.append(f"{lab:<14}{ns:>6}{len(g):>10}{len(g) / FS / 60:>8.1f}"
                     f"{g['rssi'].mean():>11.1f}{g['rssi'].std():>10.2f}")
        if ns < 3:
            peringatan.append(f"- Label {lab} baru {ns} sesi. Minimal 3 (disarankan >= 10) untuk split latih/validasi/uji.")
    baris.append(f"{'TOTAL':<14}{df['sesi'].nunique():>6}{len(df):>10}{len(df) / FS / 60:>8.1f}")

    # kualitas sampling per sesi
    dts = df.groupby("sesi")["t_ms"].diff().dropna()
    pct_telat = 100 * np.mean(dts > 25)
    baris += ["", "KUALITAS SAMPLING",
              f"median selang frame : {dts.median():.1f} ms (target 20 ms)",
              f"frame terlambat >25 ms: {pct_telat:.2f} %"]
    if pct_telat > 5:
        peringatan.append("- Lebih dari 5% frame terlambat. Cek baud rate (921600) dan kurangi beban Serial.")
    for k in ["rssi_l2", "rssi_l1", "rssi_r1", "rssi_r2", "fei_khz", "pd", "lna"]:
        if df[k].std() < 1e-6:
            peringatan.append(f"- Kolom {k} konstan di seluruh dataset; fiturnya tidak akan membantu model.")
    if "jarak_m" in df.columns:
        baris += ["", "SESI PER JARAK (m)", df.groupby(["label", "jarak_m"])["sesi"].nunique().to_string()]
    baris += ["", "PERINGATAN"] + (peringatan or ["- tidak ada"])
    teks = "\n".join(baris)
    print(teks)
    open(os.path.join(a.keluar, "ringkasan.txt"), "w").write(teks + "\n")

    # contoh sinyal
    fig, ax = plt.subplots(len(labels), 1, figsize=(10, 2.2 * len(labels)), sharex=True)
    ax = np.atleast_1d(ax)
    for i, lab in enumerate(labels):
        s = df[df["label"] == lab]["sesi"].iloc[0]
        g = df[df["sesi"] == s].head(10 * FS)
        t = (g["t_ms"] - g["t_ms"].iloc[0]) / 1000
        side = g[["rssi_l2", "rssi_l1", "rssi_r1", "rssi_r2"]].mean(axis=1)
        ax[i].plot(t, g["rssi"], label="pusat", lw=1)
        ax[i].plot(t, side, label="rata-rata samping", lw=1, alpha=0.8)
        ax[i].axhline(-70, color="r", ls="--", lw=0.8)
        ax[i].set_ylabel("dBm")
        ax[i].set_title(f"{lab} (sesi {s})", fontsize=9)
        ax[i].legend(fontsize=7, loc="upper right")
    ax[-1].set_xlabel("detik")
    fig.tight_layout()
    fig.savefig(os.path.join(a.keluar, "contoh_sinyal.png"), dpi=130)

    # sebaran RSSI
    fig, ax = plt.subplots(figsize=(7, 4))
    ax.boxplot([df[df["label"] == l]["rssi"] for l in labels], showfliers=False)
    ax.set_xticks(range(1, len(labels) + 1)); ax.set_xticklabels(labels)
    ax.set_ylabel("RSSI pusat (dBm)")
    fig.tight_layout()
    fig.savefig(os.path.join(a.keluar, "sebaran_rssi.png"), dpi=130)

    # sebaran fitur
    X, y, _, _, _ = bentuk_jendela(df, 50, 25)
    pilih = ["c_mean", "c_std", "c_duty", "spread_mean", "side_rel", "corr_c_side", "fei_std", "pd_rate"]
    fig, ax = plt.subplots(2, 4, figsize=(13, 6))
    for k, nama in enumerate(pilih):
        j = NAMA_FITUR.index(nama)
        a_ = ax.flat[k]
        a_.boxplot([X[y == l, j] for l in labels], showfliers=False)
        a_.set_xticks(range(1, len(labels) + 1)); a_.set_xticklabels(labels)
        a_.set_title(nama, fontsize=9)
        a_.tick_params(axis="x", labelsize=7, rotation=30)
    fig.tight_layout()
    fig.savefig(os.path.join(a.keluar, "sebaran_fitur.png"), dpi=130)
    print(f"\nGambar tersimpan di {a.keluar}/")


if __name__ == "__main__":
    main()
