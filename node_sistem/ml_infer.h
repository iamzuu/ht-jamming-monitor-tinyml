/*
 * ml_infer.h — inferensi model TinyML (MLP) di mikrokontroler tanpa library.
 * Bobot, normalisasi, dan label diambil dari model_jamming.h hasil latih_model.py.
 * Perhitungan: z-score -> Dense+ReLU ... -> Dense -> softmax.
 */
#ifndef ML_INFER_H
#define ML_INFER_H

#include <math.h>
#include "model_jamming.h"

#if ML_TERSEDIA

static void ml_prediksi(const float fitur[ML_N_FITUR], float prob[ML_N_KELAS]) {
  float a[ML_MAKS_NEURON], b[ML_MAKS_NEURON];
  for (int i = 0; i < ML_N_FITUR; i++) a[i] = (fitur[i] - ML_MEAN[i]) * ML_SKALA[i];
  for (int l = 0; l < ML_N_LAPISAN; l++) {
    int nin = ML_DIM[l], nout = ML_DIM[l + 1];
    const float *W = ML_W[l], *B = ML_B[l];
    for (int o = 0; o < nout; o++) {
      float s = B[o];
      for (int i = 0; i < nin; i++) s += a[i] * W[i * nout + o];
      b[o] = (l < ML_N_LAPISAN - 1 && s < 0) ? 0 : s;   /* ReLU kecuali lapisan terakhir */
    }
    for (int o = 0; o < nout; o++) a[o] = b[o];
  }
  float mx = a[0], sum = 0;
  for (int k = 1; k < ML_N_KELAS; k++) if (a[k] > mx) mx = a[k];
  for (int k = 0; k < ML_N_KELAS; k++) { prob[k] = expf(a[k] - mx); sum += prob[k]; }
  for (int k = 0; k < ML_N_KELAS; k++) prob[k] /= sum;
}

/* Jumlah probabilitas semua kelas JAM_* */
static float ml_prob_jam(const float prob[ML_N_KELAS]) {
  float s = 0;
  for (int k = 0; k < ML_N_KELAS; k++) if (ML_ADALAH_JAM[k]) s += prob[k];
  return s;
}

/* Self-test: bandingkan dengan keluaran Keras. Mengembalikan selisih maksimum. */
static float ml_selftest() {
  float p[ML_N_KELAS], maks = 0;
  for (int t = 0; t < ML_N_UJI; t++) {
    ml_prediksi(ML_UJI_FITUR[t], p);
    for (int k = 0; k < ML_N_KELAS; k++) {
      float d = fabsf(p[k] - ML_UJI_PROB[t][k]);
      if (d > maks) maks = d;
    }
  }
  return maks;
}

#endif
#endif
