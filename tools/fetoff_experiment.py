#!/usr/bin/env python3
"""Experiment: does driving the MCU's FETOFF lines (PC1 = DFETOFF, PC2 = CFETOFF) really turn the BQ76952's DSG / CHG FETs off?

Since 2026-11-28 the feature is permanent: BQ CFETOFF/DFETOFF Pin Config = 0x12 (from config/bms_settings.csv: active-high + weak pull-up = fail-safe off)
and the MCU drives PC1/PC2 LOW from boot. This script checks that, turns the FETs on, asserts / releases each line, then tests the FAIL-SAFE by
switching PC1/PC2 to inputs (as if the MCU were off). The firmware times each BQ reaction (FET Status 0x7F polled over I2C).
Always ends with ALL_FETS_OFF and PC1/PC2 driven LOW again. Run with the LOAD DISCONNECTED.
Writes data/fetoff_experiment_<timestamp>.csv.   Usage: python3 -I tools/fetoff_experiment.py
"""
import csv, os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bms, dump_log_csv as D
PIN, CFG = 0xFE7E0D00, 0xFE7E0E00
ROOT = bms.ROOT
OUT = os.path.join(ROOT, "data", time.strftime("fetoff_experiment_%Y%m%d_%H%M%S.csv"))

def fs_txt(f):
    if f is None or f == 0xFFFF: return "unreadable"
    return f"0x{f:02X} CHG={f&1} PCHG={(f>>1)&1} DSG={(f>>2)&1} PDSG={(f>>3)&1}"

def fet_now():
    """fresh FET Status from the probe record (refreshed every 0.5 s)"""
    a = D.sym("g_bms_dbg")[0]; b = D.read(a, 0x1C + 8 * 41)
    for i in range(41):
        o = 0x1C + 8 * i
        if b[o] == 0x7F and b[o + 1] == 1: return b[o + 4]
    return None

def cur_now():
    a = D.sym("g_bms_dbg")[0]; b = D.read(a, 0x1C + 8 * 41)
    for i in range(41):
        o = 0x1C + 8 * i
        if b[o] == 0x3A and b[o + 1] == 2:
            v = b[o + 4] | (b[o + 6] << 8); return v - 65536 if v >= 32768 else v
    return None

def pin(out, d_hi, c_hi, label, rows):
    bms.w32("g_fetoff_req", PIN | (out << 4) | (c_hi << 1) | d_hi)
    time.sleep(2.0)                                   # firmware polls for up to 1 s
    r = bms.words("g_fetoff_res", 10)
    time.sleep(1.0); settled = fet_now(); cur = cur_now()
    ms = "no change in 1 s" if r[6] == 0xFFFFFFFF else f"{r[6]} ms"
    idr = r[3]
    print(f"{label:44s} PC1(DFETOFF)={(idr>>1)&1} PC2(CFETOFF)={(idr>>2)&1} | before {fs_txt(r[4])} -> first change {fs_txt(r[5])} after {ms} | ~1.5 s later {fs_txt(settled)} | {cur} mA", flush=True)
    rows.append([label, (idr >> 1) & 1, (idr >> 2) & 1, f"0x{r[4]:02X}", f"0x{r[5]:02X}", "" if r[6] == 0xFFFFFFFF else r[6], f"0x{settled:02X}" if settled is not None else "", cur])
    if cur is not None and abs(cur) > 4500: raise RuntimeError(f"current {cur} mA - a load seems to be attached")
    return settled

def cfg(n, label):
    bms.w32("g_fetoff_req", CFG | n); time.sleep(4)
    r = bms.words("g_fetoff_res", 10)
    res = {0: "OK", 1: "REFUSED (a FET is on)", 2: "BQ did not enter CONFIG_UPDATE", 3: "write failed", 4: "read-back mismatch"}.get(r[8], r[8])
    rb = r[9]
    print(f"{label:44s} result {res} | read back CFETOFF=0x{rb & 0xFF:02X} DFETOFF=0x{(rb >> 8) & 0xFF:02X}", flush=True)
    return r[8] == 0

def pin_cfg_ok():
    out = os.path.join(ROOT, "data", "status", "_fetoff_cfg.csv"); os.makedirs(os.path.dirname(out), exist_ok=True)
    bms.run([sys.executable, "-I", os.path.join(ROOT, "tools", "read_bms_csv.py"), "--samples", "1", "--out", out], capture_output=True)
    c = {x["request_hex"]: x for x in csv.DictReader(open(out[:-4] + "_bq_config.csv"))}
    v = {a: (int(c[a]["data_hex_lsb_first"].split()[0], 16) if c[a]["checksum_ok_vs_request"] == "True" else None) for a in ("0x92FA", "0x92FB")}
    for f in (out, out[:-4] + "_bq_config.csv"): os.remove(f)
    return v

def main():
    rows = []
    v = pin_cfg_ok()
    print(f"BQ Pin Config: CFETOFF=0x{v['0x92FA']:02X} DFETOFF=0x{v['0x92FB']:02X} (want 0x12)")
    if v["0x92FA"] != 0x12 or v["0x92FB"] != 0x12: sys.exit("ABORT: Pin Configs are not 0x12 - run 'python3 tools/bms.py autoconfig now' and retry")
    f0 = fet_now(); print("start:", fs_txt(f0))
    if f0 is None or f0 & 0x0F: sys.exit("ABORT: a FET is already on (or unreadable)")
    try:
        pin(1, 0, 0, "1. MCU drives PC1/PC2 LOW (deasserted)", rows)
        bms.w32("g_bq_fets_on_req", bms.FETON); time.sleep(3)
        f = fet_now(); print(f"{'2. ALL_FETS_ON':44s} {fs_txt(f)}", flush=True)
        if f is None or (f & 0x05) != 0x05: raise RuntimeError("CHG and DSG did not both come on - cannot test")
        pin(1, 1, 0, "3a. DFETOFF HIGH (assert)  -> expect DSG off", rows)
        pin(1, 0, 0, "3b. DFETOFF LOW (release)  -> expect DSG on", rows)
        pin(1, 0, 1, "4a. CFETOFF HIGH (assert)  -> expect CHG off", rows)
        pin(1, 0, 0, "4b. CFETOFF LOW (release)  -> expect CHG on", rows)
        pin(0, 0, 0, "5a. FAIL-SAFE: PC1/PC2 -> inputs (undriven) -> expect both off", rows)
        time.sleep(3); f = fet_now(); print(f"{'5a. ...still off 4.5 s later?':44s} {fs_txt(f)}", flush=True)
        rows.append(["5a. 4.5 s later", "", "", "", "", "", f"0x{f:02X}" if f is not None else "", ""])
        pin(1, 0, 0, "5b. MCU drives LOW again   -> expect both on", rows)
    finally:
        print("--- end state ---", flush=True)
        bms.w32("g_bq_cmd_req", bms.CMD_MAGIC | 1); time.sleep(3); print(f"{'ALL_FETS_OFF':44s} {fs_txt(fet_now())}")
        pin(1, 0, 0, "PC1/PC2 driven LOW (normal running state)", rows)
        with open(OUT, "w", newline="") as fh:
            w = csv.writer(fh); w.writerow(["step", "PC1_DFETOFF", "PC2_CFETOFF", "fet_before", "fet_first_change", "ms_to_change", "fet_1p5s_later", "current_mA"]); w.writerows(rows)
        print("CSV:", os.path.relpath(OUT, ROOT))


if __name__ == "__main__":
    main()
