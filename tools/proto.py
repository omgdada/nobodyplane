"""无人机的无线帧与串口帧编解码。

与 docs/protocol.md 逐字节对应。手柄固件、飞控固件、电脑工具都必须和这里一致。

只用标准库，Python 3.8 可跑。
"""

import struct
from dataclasses import dataclass, field

# ---------------------------------------------------------------- 常量

MAGIC_RC = 0xA5
MAGIC_TLM = 0x5A

RC_LEN = 16
TLM_LEN = 16

THR_MIN = 1000
THR_MAX = 2000

STICK_MAX = 500

# flags 位（RC 帧）
F_ARM     = 1 << 0
F_TAKEOFF = 1 << 1
F_LAND    = 1 << 2
F_ESTOP   = 1 << 3
F_MODE    = 1 << 4   # 0=自稳 1=手动
F_CALIB   = 1 << 5
F_LED     = 1 << 6

# health 位（TLM 帧）
H_IMU_OK   = 1 << 0
H_RADIO_OK = 1 << 1
H_LOWBAT   = 1 << 2
H_MOTOR_OK = 1 << 3
H_CALIB    = 1 << 4

# UART 帧类型
UART_TYPE_RC   = 0x01
UART_TYPE_TLM  = 0x02
UART_TYPE_BATT = 0x03
UART_TYPE_LOG  = 0x7F

# BATT 帧 flags
BATT_F_VALID = 1 << 0
BATT_F_LOW   = 1 << 1
BATT_F_CRIT  = 1 << 2
BATT_F_SAT   = 1 << 3

UART_H0 = 0xAA
UART_H1 = 0x55


class State:
    BOOT = 0
    DISARMED = 1
    ARMED = 2
    FLYING = 3
    FAILSAFE = 4
    FAULT = 5

    NAMES = ("BOOT", "DISARMED", "ARMED", "FLYING", "FAILSAFE", "FAULT")

    @classmethod
    def name(cls, v):
        return cls.NAMES[v] if 0 <= v < len(cls.NAMES) else "?"


# ---------------------------------------------------------------- 校验

def crc16_ccitt(data, crc=0xFFFF):
    """CRC16-CCITT-FALSE：poly 0x1021，init 0xFFFF，不反转，xorout 0。"""
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def crc8(data, crc=0x00):
    """CRC8：poly 0x07，init 0x00。"""
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 0x80:
                crc = ((crc << 1) ^ 0x07) & 0xFF
            else:
                crc = (crc << 1) & 0xFF
    return crc


# ---------------------------------------------------------------- 工具

def clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


def deadband(v, band=20):
    """摇杆中位死区，中位强制归零。"""
    return 0 if abs(v) <= band else (v - band if v > 0 else v + band)


# ---------------------------------------------------------------- RC 帧

_FMT = "<BBHhhhBBBB"  # 14 字节，后面接 crc16 = 16


@dataclass
class RCFrame:
    seq: int = 0
    thr: int = THR_MIN
    yaw: int = 0
    pitch: int = 0
    roll: int = 0
    flags: int = 0
    aux: int = 0
    vbat10: int = 0
    rsv: int = 0

    def pack(self):
        body = struct.pack(
            _FMT, MAGIC_RC, self.seq & 0xFF,
            clamp(int(self.thr), 0, 65535),
            clamp(int(self.yaw), -32768, 32767),
            clamp(int(self.pitch), -32768, 32767),
            clamp(int(self.roll), -32768, 32767),
            self.flags & 0xFF, self.aux & 0xFF,
            clamp(int(self.vbat10), 0, 255), self.rsv & 0xFF,
        )
        return body + struct.pack("<H", crc16_ccitt(body))

    @classmethod
    def unpack(cls, buf):
        if len(buf) != RC_LEN:
            raise ValueError("RC 帧长度必须是 %d，收到 %d" % (RC_LEN, len(buf)))
        magic, seq, thr, yaw, pitch, roll, flags, aux, vb, rsv = struct.unpack(_FMT, buf[:14])
        (crc,) = struct.unpack("<H", buf[14:16])
        if magic != MAGIC_RC:
            raise ValueError("RC 帧 magic 错误: 0x%02X" % magic)
        if crc != crc16_ccitt(buf[:14]):
            raise ValueError("RC 帧 CRC 错误")
        return cls(seq=seq, thr=thr, yaw=yaw, pitch=pitch, roll=roll,
                   flags=flags, aux=aux, vbat10=vb, rsv=rsv)


# ---------------------------------------------------------------- TLM 帧

@dataclass
class TLMFrame:
    seq: int = 0
    vbat_mv: int = 0
    roll_d10: int = 0
    pitch_d10: int = 0
    yawrate: int = 0
    state: int = State.BOOT
    health: int = 0
    thr_out: int = 0
    link_q: int = 100

    def pack(self):
        body = struct.pack(
            _FMT, MAGIC_TLM, self.seq & 0xFF,
            clamp(int(self.vbat_mv), 0, 65535),
            clamp(int(self.roll_d10), -32768, 32767),
            clamp(int(self.pitch_d10), -32768, 32767),
            clamp(int(self.yawrate), -32768, 32767),
            int(self.state) & 0xFF, self.health & 0xFF,
            clamp(int(self.thr_out), 0, 255), clamp(int(self.link_q), 0, 255),
        )
        return body + struct.pack("<H", crc16_ccitt(body))

    @classmethod
    def unpack(cls, buf):
        if len(buf) != TLM_LEN:
            raise ValueError("TLM 帧长度必须是 %d，收到 %d" % (TLM_LEN, len(buf)))
        magic, seq, mv, r, p, yr, st, hl, to, lq = struct.unpack(_FMT, buf[:14])
        (crc,) = struct.unpack("<H", buf[14:16])
        if magic != MAGIC_TLM:
            raise ValueError("TLM 帧 magic 错误: 0x%02X" % magic)
        if crc != crc16_ccitt(buf[:14]):
            raise ValueError("TLM 帧 CRC 错误")
        return cls(seq=seq, vbat_mv=mv, roll_d10=r, pitch_d10=p, yawrate=yr,
                   state=st, health=hl, thr_out=to, link_q=lq)


# ---------------------------------------------------------------- BATT 帧

_BATT_FMT = "<HHBB"


@dataclass
class BattFrame:
    """nRF51822 -> STM32 的电池电压上报（UART TYPE=0x03，payload 6 字节）。"""
    mv: int = 0
    adc_raw: int = 0
    pct: int = 0
    flags: int = 0

    def pack(self):
        return struct.pack(
            _BATT_FMT,
            clamp(int(self.mv), 0, 65535),
            clamp(int(self.adc_raw), 0, 65535),
            clamp(int(self.pct), 0, 255),
            self.flags & 0xFF,
        )

    @classmethod
    def unpack(cls, payload):
        if len(payload) != 6:
            raise ValueError("BATT payload 必须是 6 字节，收到 %d" % len(payload))
        mv, raw, pct, flags = struct.unpack(_BATT_FMT, payload)
        return cls(mv=mv, adc_raw=raw, pct=pct, flags=flags)


def batt_mv_from_adc(raw, full_mv=3600, div_num=2, div_den=1):
    """nRF51 10 位 ADC -> 电池 mV。与 firmware/nrf51/Core/batt.c 一致。"""
    pin_mv = (int(raw) * full_mv + 511) // 1023
    return pin_mv * div_num // div_den


# ---------------------------------------------------------------- UART 帧

def uart_pack(ftype, payload):
    """AA 55 LEN TYPE PAYLOAD CRC8"""
    if len(payload) > 32:
        raise ValueError("payload 太长: %d" % len(payload))
    body = struct.pack("<BB", len(payload), ftype & 0xFF) + bytes(payload)
    return bytes((UART_H0, UART_H1)) + body + bytes((crc8(body),))


class UartParser:
    """把串口上收到的字节流切成帧。丢字节后能自动重新同步。"""

    def __init__(self):
        self._buf = bytearray()
        self.good = 0
        self.bad = 0

    def feed(self, data):
        self._buf.extend(data)
        frames = []
        while True:
            # 找帧头
            i = 0
            while i < len(self._buf) - 1:
                if self._buf[i] == UART_H0 and self._buf[i + 1] == UART_H1:
                    break
                i += 1
            if i:
                del self._buf[:i]
            if len(self._buf) < 2:
                break
            if self._buf[0] != UART_H0 or self._buf[1] != UART_H1:
                del self._buf[:1]
                continue
            if len(self._buf) < 4:
                break
            length = self._buf[2]
            total = 4 + length + 1
            if length > 32:
                del self._buf[:2]
                self.bad += 1
                continue
            if len(self._buf) < total:
                break
            body = bytes(self._buf[2:4 + length])
            if crc8(body) != self._buf[4 + length]:
                del self._buf[:2]
                self.bad += 1
                continue
            frames.append((body[1], body[2:]))
            del self._buf[:total]
            self.good += 1
        return frames


# ---------------------------------------------------------------- 自检

if __name__ == "__main__":
    rc = RCFrame(seq=7, thr=1500, yaw=-20, pitch=100, roll=-100,
                 flags=F_ARM | F_MODE, vbat10=40)
    raw = rc.pack()
    assert len(raw) == RC_LEN
    print("RC  ", raw.hex(" "))
    back = RCFrame.unpack(raw)
    assert back.thr == 1500 and back.yaw == -20 and back.pitch == 100
    assert back.roll == -100 and back.flags == (F_ARM | F_MODE)
    print("RC  roundtrip OK")

    tlm = TLMFrame(seq=3, vbat_mv=3900, roll_d10=123, pitch_d10=-45,
                   yawrate=12, state=State.FLYING, health=H_IMU_OK | H_RADIO_OK,
                   thr_out=55, link_q=98)
    raw = tlm.pack()
    assert len(raw) == TLM_LEN
    print("TLM ", raw.hex(" "))
    back = TLMFrame.unpack(raw)
    assert back.roll_d10 == 123 and back.state == State.FLYING
    print("TLM roundtrip OK")

    p = UartParser()
    stream = uart_pack(UART_TYPE_RC, rc.pack()) + b"\x00\xffgarbage" + uart_pack(UART_TYPE_TLM, tlm.pack())
    got = p.feed(stream)
    assert len(got) == 2, got
    assert got[0][0] == UART_TYPE_RC and got[1][0] == UART_TYPE_TLM
    print("UART reframing OK, good=%d bad=%d" % (p.good, p.bad))

    batt = BattFrame(mv=3980, adc_raw=565, pct=78, flags=BATT_F_VALID)
    raw = uart_pack(UART_TYPE_BATT, batt.pack())
    print("BATT", raw.hex(" "))
    got = UartParser().feed(raw)
    assert len(got) == 1 and got[0][0] == UART_TYPE_BATT
    back = BattFrame.unpack(got[0][1])
    assert back.mv == 3980 and back.pct == 78 and back.flags == BATT_F_VALID
    assert batt_mv_from_adc(597) == 4202
    print("BATT roundtrip OK")

    print("crc16('123456789') = 0x%04X (expect 0x29B1)" % crc16_ccitt(b"123456789"))
