"""Select a USB serial port without binding releases to a personal device."""
import os
from pathlib import Path
from serial.tools.list_ports import comports
ROOT=Path.cwd()

def port():
    devices=[p.device for p in comports() if (p.vid,p.pid)==(0x303a,0x1001)]
    choice=os.getenv("RIDE185_PORT")
    if choice and choice in devices:
        return choice
    if not choice and len(devices)==1:
        return devices[0]
    raise RuntimeError("请只连接一台 ESP32-S3 或设置 RIDE185_PORT 指定已识别的 USB 串口")
