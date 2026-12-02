/*
 * fitur.h — ekstraksi 20 fitur dari satu jendela frame (default 50 frame = 1 s).
 * HARUS identik dengan pelatihan/fitur.py. Urutan jendela: frame tertua di w[0].
 *
 *  0 c_mean       rata-rata RSSI pusat
 *  1 c_std        simpangan baku RSSI pusat
 *  2 c_min        RSSI pusat minimum
 *  3 c_max        RSSI pusat maksimum
 *  4 c_p2p        max - min
 *  5 c_frac_atas  proporsi frame dengan RSSI > -70 dBm
 *  6 c_mad_diff   rata-rata |selisih RSSI antar-frame|
 *  7 c_cross      laju lintasan titik tengah (min+max)/2 (+EPS)
 *  8 c_duty       proporsi frame di atas titik tengah
 *  9 spread_mean  rata-rata (rssi_max - rssi_min) di dalam frame
 * 10 side_rel     rata-rata 4 titik samping - rata-rata pusat   (lebar pita)
 * 11 near_rel     rata-rata +-100 kHz - rata-rata pusat
 * 12 far_rel      rata-rata +-200 kHz - rata-rata pusat
 * 13 side_std     simpangan baku rata-rata 4 titik samping
 * 14 corr_c_side  korelasi Pearson pusat vs samping
 * 15 fei_std      simpangan baku FEI
 * 16 fei_abs      rata-rata |FEI|
 * 17 pd_rate      proporsi frame dengan preamble detect
 * 18 lna_mean     rata-rata gain LNA
 * 19 asim         rata-rata +100 kHz - rata-rata -100 kHz  (asimetri spektrum)
 */
#ifndef FITUR_H
#define FITUR_H

#include <math.h>
#include "frame.h"

#define N_FITUR 20
#define AMBANG_FITUR_DBM -70.0
#define EPS_FITUR 1e-3   /* RSSI berlangkah 0,5 dB: hindari hasil beda float32/float64 saat nilai tepat di batas */

static const char *NAMA_FITUR[N_FITUR] = {
  "c_mean", "c_std", "c_min", "c_max", "c_p2p", "c_frac_atas", "c_mad_diff",
  "c_cross", "c_duty", "spread_mean", "side_rel", "near_rel", "far_rel",
  "side_std", "corr_c_side", "fei_std", "fei_abs", "pd_rate", "lna_mean", "asim"
};

static void hitung_fitur(const Frame *w, int n, float out[N_FITUR]) {
  double sc = 0, scc = 0, mn = w[0].rssi, mx = w[0].rssi, atas = 0, mad = 0, sp = 0;
  double ss = 0, sss = 0, scs = 0, snear = 0, sfar = 0, sfei = 0, sfei2 = 0, sfeiabs = 0;
  double spd = 0, slna = 0, sl1 = 0, sr1 = 0;

  for (int i = 0; i < n; i++) {
    double c = w[i].rssi;
    double side = ((double)w[i].rssi_l2 + w[i].rssi_l1 + w[i].rssi_r1 + w[i].rssi_r2) / 4.0;
    sc += c;
    if (c < mn) mn = c;
    if (c > mx) mx = c;
    if (c > AMBANG_FITUR_DBM + EPS_FITUR) atas += 1;
    if (i > 0) mad += fabs(c - (double)w[i - 1].rssi);
    sp += (double)w[i].rssi_max - w[i].rssi_min;
    ss += side;
    snear += ((double)w[i].rssi_l1 + w[i].rssi_r1) / 2.0;
    sfar += ((double)w[i].rssi_l2 + w[i].rssi_r2) / 2.0;
    sfei += w[i].fei_khz;
    sfeiabs += fabs((double)w[i].fei_khz);
    spd += w[i].pd;
    slna += w[i].lna;
    sl1 += w[i].rssi_l1;
    sr1 += w[i].rssi_r1;
  }
  double mc = sc / n, ms = ss / n, mfei = sfei / n;
  double mid = (mn + mx) / 2.0;
  double cross = 0, duty = 0;
  for (int i = 0; i < n; i++) {
    double c = w[i].rssi;
    double side = ((double)w[i].rssi_l2 + w[i].rssi_l1 + w[i].rssi_r1 + w[i].rssi_r2) / 4.0;
    scc += (c - mc) * (c - mc);
    sss += (side - ms) * (side - ms);
    scs += (c - mc) * (side - ms);
    sfei2 += ((double)w[i].fei_khz - mfei) * ((double)w[i].fei_khz - mfei);
    if (c > mid + EPS_FITUR) duty += 1;
    if (i > 0 && ((c > mid + EPS_FITUR) != ((double)w[i - 1].rssi > mid + EPS_FITUR))) cross += 1;
  }
  double stdc = sqrt(scc / n), stds = sqrt(sss / n);

  out[0]  = (float)mc;
  out[1]  = (float)stdc;
  out[2]  = (float)mn;
  out[3]  = (float)mx;
  out[4]  = (float)(mx - mn);
  out[5]  = (float)(atas / n);
  out[6]  = (float)(mad / (n - 1));
  out[7]  = (float)(cross / (n - 1));
  out[8]  = (float)(duty / n);
  out[9]  = (float)(sp / n);
  out[10] = (float)(ms - mc);
  out[11] = (float)(snear / n - mc);
  out[12] = (float)(sfar / n - mc);
  out[13] = (float)stds;
  out[14] = (stdc > 1e-6 && stds > 1e-6) ? (float)((scs / n) / (stdc * stds)) : 0.0f;
  out[15] = (float)sqrt(sfei2 / n);
  out[16] = (float)(sfeiabs / n);
  out[17] = (float)(spd / n);
  out[18] = (float)(slna / n);
  out[19] = (float)(sr1 / n - sl1 / n);
}

#endif
