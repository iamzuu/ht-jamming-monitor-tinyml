"""
Simpan output perekam_dataset ke CSV, satu file per sesi.

  python rekam_serial.py COM5            (Linux: /dev/ttyUSB0)
  python rekam_serial.py COM5 --folder dataset

Perintah ke ESP32 diketik di sini juga: 0-3 label, r mulai/berhenti, k ganti kanal, q keluar.
File: <folder>/sesi_<waktu>_<label>.csv dengan kolom sesi,t_ms,label,<10 kolom frame>.
"""
import argparse
import os
import sys
import threading
import time

import serial

KOLOM = "sesi,t_ms,label,rssi,rssi_min,rssi_max,rssi_l2,rssi_l1,rssi_r1,rssi_r2,fei_khz,pd,lna"


def baca(port, folder, berhenti):
    f = None
    sesi = None
    n = 0
    while not berhenti.is_set():
        baris = port.readline().decode("ascii", "replace").strip()
        if not baris:
            continue
        if baris.startswith("D,"):
            if f:
                f.write(f"{sesi},{baris[2:]}\n")
                n += 1
                if n % 250 == 0:
                    print(f"  {n} frame ({n / 50:.0f} s)")
            continue
        print(baris)
        if baris.startswith("# MULAI"):
            label = baris.split()[2]
            sesi = f"sesi_{time.strftime('%Y%m%d_%H%M%S')}_{label}"
            f = open(os.path.join(folder, sesi + ".csv"), "w", newline="")
            f.write(KOLOM + "\n")
            n = 0
            print(f"  -> {sesi}.csv")
        elif baris.startswith("# SELESAI") and f:
            f.close()
            f = None
    if f:
        f.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--folder", default="dataset")
    a = ap.parse_args()
    os.makedirs(a.folder, exist_ok=True)

    port = serial.Serial(a.port, a.baud, timeout=0.5)
    berhenti = threading.Event()
    t = threading.Thread(target=baca, args=(port, a.folder, berhenti), daemon=True)
    t.start()
    try:
        for baris in sys.stdin:
            cmd = baris.strip()
            if cmd == "q":
                break
            if cmd:
                port.write(cmd.encode("ascii"))
    except KeyboardInterrupt:
        pass
    berhenti.set()
    t.join(timeout=1)
    port.close()


if __name__ == "__main__":
    main()
