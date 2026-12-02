"""
fitur.py — ekstraksi 20 fitur per jendela. HARUS identik dengan fitur.h di firmware.
Urutan dan definisi fitur: lihat komentar di fitur.h.
"""
import numpy as np

KOLOM_FRAME = ["rssi", "rssi_min", "rssi_max", "rssi_l2", "rssi_l1", "rssi_r1",
               "rssi_r2", "fei_khz", "pd", "lna"]

NAMA_FITUR = ["c_mean", "c_std", "c_min", "c_max", "c_p2p", "c_frac_atas", "c_mad_diff",
              "c_cross", "c_duty", "spread_mean", "side_rel", "near_rel", "far_rel",
              "side_std", "corr_c_side", "fei_std", "fei_abs", "pd_rate", "lna_mean", "asim"]

AMBANG_FITUR_DBM = -70.0
EPS_FITUR = 1e-3  # sama dengan fitur.h


def hitung_fitur(w):
    """w: array (n, 10) dengan kolom KOLOM_FRAME, frame tertua di baris 0."""
    w = np.asarray(w, dtype=np.float64)
    c, cmin, cmax = w[:, 0], w[:, 1], w[:, 2]
    l2, l1, r1, r2 = w[:, 3], w[:, 4], w[:, 5], w[:, 6]
    fei, pd, lna = w[:, 7], w[:, 8], w[:, 9]
    n = len(c)
    side = (l2 + l1 + r1 + r2) / 4.0
    mc, ms = c.mean(), side.mean()
    mn, mx = c.min(), c.max()
    mid = (mn + mx) / 2.0
    atas_mid = c > mid + EPS_FITUR
    stdc = np.sqrt(np.mean((c - mc) ** 2))
    stds = np.sqrt(np.mean((side - ms) ** 2))
    corr = (np.mean((c - mc) * (side - ms)) / (stdc * stds)) if (stdc > 1e-6 and stds > 1e-6) else 0.0
    return np.array([
        mc,
        stdc,
        mn,
        mx,
        mx - mn,
        np.mean(c > AMBANG_FITUR_DBM + EPS_FITUR),
        np.sum(np.abs(np.diff(c))) / (n - 1),
        np.sum(atas_mid[1:] != atas_mid[:-1]) / (n - 1),
        np.mean(atas_mid),
        np.mean(cmax - cmin),
        ms - mc,
        np.mean((l1 + r1) / 2.0) - mc,
        np.mean((l2 + r2) / 2.0) - mc,
        stds,
        corr,
        np.sqrt(np.mean((fei - fei.mean()) ** 2)),
        np.mean(np.abs(fei)),
        np.mean(pd),
        np.mean(lna),
        r1.mean() - l1.mean(),
    ], dtype=np.float64)
