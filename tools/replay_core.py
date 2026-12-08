"""黑匣子 CSV → GCS 回放帧（纯逻辑，主机可测）。

黑匣子列：t,roll,pitch,yawrate,gyro_r,gyro_p,pid_r,pid_p,pid_y,m1..m4,flags
GCS 的 $D1 还需要 thr/batt/loops；黑匣子没记油门/电压，回放时置 0，
不要把它当成真实值。
"""

import csv

INT_FIELDS = (
    "roll", "pitch", "yawrate",
    "gyro_r", "gyro_p",
    "pid_r", "pid_p", "pid_y",
    "m1", "m2", "m3", "m4", "flags",
)
REQUIRED = ("t",) + INT_FIELDS

GCS_ORDER = (
    "thr", "state", "roll", "pitch", "gx", "gy", "gz",
    "pid_r", "pid_p", "pid_y", "m1", "m2", "m3", "m4",
    "batt", "loops",
)


def load_blackbox(path):
    rows = []
    with open(path, "r", newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if not reader.fieldnames:
            raise ValueError("empty CSV")
        missing = [c for c in REQUIRED if c not in reader.fieldnames]
        if missing:
            raise ValueError("missing columns: " + ", ".join(missing))
        for r in reader:
            try:
                row = {"t": float(r["t"])}
                for k in INT_FIELDS:
                    row[k] = int(float(r[k]))
            except (TypeError, ValueError):
                continue
            rows.append(row)
    if not rows:
        raise ValueError("no valid rows")
    rows.sort(key=lambda x: x["t"])
    return rows


def duration(rows):
    if not rows:
        return 0.0
    return max(0.0, rows[-1]["t"] - rows[0]["t"])


def frame_at(rows, t):
    """返回 (row, index)，row 是 t 之前（含）的最后一条。"""
    if not rows:
        raise ValueError("no rows")
    lo, hi = 0, len(rows) - 1
    while lo < hi:
        mid = (lo + hi + 1) // 2
        if rows[mid]["t"] <= t:
            lo = mid
        else:
            hi = mid - 1
    return rows[lo], lo


def to_gcs_frame(row, idx):
    return {
        "thr": 0,
        "state": 1 if (row["flags"] & 0x01) else 0,
        "roll": row["roll"],
        "pitch": row["pitch"],
        "gx": row["gyro_r"],
        "gy": row["gyro_p"],
        "gz": row["yawrate"],
        "pid_r": row["pid_r"],
        "pid_p": row["pid_p"],
        "pid_y": row["pid_y"],
        "m1": row["m1"],
        "m2": row["m2"],
        "m3": row["m3"],
        "m4": row["m4"],
        "batt": 0,
        "loops": idx,
    }


def to_d1(row, idx):
    """生成 GCS 现有解析器能读的 $D1 行。"""
    f = to_gcs_frame(row, idx)
    return "$D1," + ",".join(str(f[k]) for k in GCS_ORDER) + "\r\n"
