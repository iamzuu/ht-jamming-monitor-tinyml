#!/usr/bin/env python3
"""
buat_data_sintetis.py — membuat dataset TIRUAN berformat sama dengan node_dataset,
HANYA untuk menguji bahwa pipeline (cek_dataset.py, latih_model.py, firmware) berjalan
sebelum data asli terkumpul.

!! JANGAN dipakai sebagai hasil penelitian / dimasukkan ke laporan. !!

Model sinyal (perkiraan kasar):
  NORMAL      : noise floor ~ -117 dBm, FEI acak, samping = noise floor
  PTT         : semburan bicara 2-18 s, sinyal pita sempit (samping jauh lebih rendah),
                FEI berfluktuasi seperti deviasi FM
  JAM_KONSTAN : barrage pita lebar (samping hampir sama dengan pusat) atau CW pita sempit
                dengan FEI stabil
  JAM_PULSA   : jammer on/off dengan periode 0,1-1,5 s

Pemakaian: python buat_data_sintetis.py [--sesi 10] [--durasi 60] [--folder dataset_sintetis]
"""
import argparse
import csv
import os

import numpy as np

LABEL = ["NORMAL", "PTT", "JAM_KONSTAN", "JAM_PULSA"]
FS = 50  # frame per detik
HEADER = ["sesi", "t_ms", "kanal", "freq_khz", "jarak_m", "rssi", "rssi_min", "rssi_max",
          "rssi_l2", "rssi_l1", "rssi_r1", "rssi_r2", "fei_khz", "pd", "lna", "label"]


def lna_dari(level):
    return 6 if level > -40 else 5 if level > -50 else 3 if level > -65 else 1


def q(x):
    """Kuantisasi seperti register RSSI SX1278 (langkah 0,5 dB)."""
    return np.round(np.asarray(x) * 2) / 2


def frame_noise(rng, nf):
    r = q(nf + rng.normal(0, 0.8, 4))
    sides = q(nf + rng.normal(0, 0.8, 4))
    return dict(rssi=r.mean(), rssi_min=r.min(), rssi_max=r.max(), rssi_l2=sides[0],
                rssi_l1=sides[1], rssi_r1=sides[2], rssi_r2=sides[3],
                fei_khz=rng.uniform(-12, 12), pd=int(rng.random() < 0.01), lna=1)


def frame_sinyal(rng, nf, level, lebar, fei, pd_p, spread):
    """lebar: (redaman +-100 kHz, redaman +-200 kHz) dalam dB terhadap pusat."""
    r = q(level + rng.normal(0, spread, 4))
    near = q(np.maximum(nf + rng.normal(0, 0.8, 2), level - lebar[0] + rng.normal(0, 1.5, 2)))
    far = q(np.maximum(nf + rng.normal(0, 0.8, 2), level - lebar[1] + rng.normal(0, 1.5, 2)))
    return dict(rssi=r.mean(), rssi_min=r.min(), rssi_max=r.max(), rssi_l2=far[0],
                rssi_l1=near[0], rssi_r1=near[1], rssi_r2=far[1], fei_khz=fei,
                pd=int(rng.random() < pd_p), lna=lna_dari(level))


def buat_sesi(rng, label, n):
    nf = -117 + rng.normal(0, 1)
    out = []
    if label == "NORMAL":
        for _ in range(n):
            out.append(frame_noise(rng, nf))
    elif label == "PTT":
        i = 0
        while i < n:
            on = int(rng.uniform(2, 18) * FS)
            level = rng.uniform(-75, -40)
            fade = 0.0
            for _ in range(min(on, n - i)):
                fade = 0.97 * fade + rng.normal(0, 0.4)
                out.append(frame_sinyal(rng, nf, level + fade, (rng.uniform(30, 40), rng.uniform(40, 50)),
                                        rng.normal(0, 2.5), 0.03, 1.2))
                i += 1
            off = int(rng.uniform(1, 6) * FS)
            for _ in range(min(off, n - i)):
                out.append(frame_noise(rng, nf))
                i += 1
    elif label == "JAM_KONSTAN":
        level = rng.uniform(-65, -30)
        cw = rng.random() < 0.4
        fei0 = rng.uniform(-5, 5)
        for _ in range(n):
            if cw:
                out.append(frame_sinyal(rng, nf, level, (rng.uniform(28, 35), rng.uniform(40, 48)),
                                        fei0 + rng.normal(0, 0.2), 0.02, 0.3))
            else:
                out.append(frame_sinyal(rng, nf, level, (rng.uniform(0, 3), rng.uniform(1, 5)),
                                        rng.uniform(-12, 12), 0.15, 2.5))
    elif label == "JAM_PULSA":
        level = rng.uniform(-65, -30)
        periode = rng.uniform(0.1, 1.5)
        duty = rng.uniform(0.2, 0.7)
        for k in range(n):
            fase = ((k / FS) % periode) / periode
            if fase < duty:
                f = frame_sinyal(rng, nf, level, (rng.uniform(0, 3), rng.uniform(1, 5)),
                                 rng.uniform(-12, 12), 0.15, 2.5)
                if fase < 1.0 / (FS * periode):          # frame transisi: min = noise floor
                    f["rssi_min"] = float(q(nf))
            else:
                f = frame_noise(rng, nf)
            out.append(f)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sesi", type=int, default=10, help="sesi per label")
    ap.add_argument("--durasi", type=int, default=60, help="detik per sesi")
    ap.add_argument("--folder", default="dataset_sintetis")
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    rng = np.random.default_rng(a.seed)
    os.makedirs(a.folder, exist_ok=True)
    path = os.path.join(a.folder, "dataset_gabungan.csv")
    sesi = 0
    with open(path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(HEADER)
        for label in LABEL:
            for _ in range(a.sesi):
                sesi += 1
                kanal = int(rng.integers(1, 17))
                jarak = float(rng.choice([1, 3, 5, 10]))
                for i, fr in enumerate(buat_sesi(rng, label, a.durasi * FS)):
                    w.writerow([sesi, i * 20, kanal, 433000 + kanal * 100, jarak,
                                f"{fr['rssi']:.3f}", f"{fr['rssi_min']:.1f}", f"{fr['rssi_max']:.1f}",
                                f"{fr['rssi_l2']:.1f}", f"{fr['rssi_l1']:.1f}", f"{fr['rssi_r1']:.1f}",
                                f"{fr['rssi_r2']:.1f}", f"{np.round(fr['fei_khz'] / 0.06103515625) * 0.06103515625:.3f}", fr["pd"], fr["lna"], label])
    with open(os.path.join(a.folder, "BACA_INI_DATA_SINTETIS.txt"), "w") as f:
        f.write("Data di folder ini TIRUAN, dibuat oleh buat_data_sintetis.py untuk menguji pipeline.\n"
                "Jangan dipakai sebagai hasil penelitian.\n")
    print(f"{sesi} sesi sintetis ({a.sesi} per label, {a.durasi} s) -> {path}")
    print("!! Data TIRUAN, hanya untuk uji pipeline. Jangan dilaporkan sebagai hasil. !!")


if __name__ == "__main__":
    main()
