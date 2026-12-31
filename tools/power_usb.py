"""Read-only, chunk-verified SD log transfer. Do not toggle reset lines."""
from datetime import datetime
from pathlib import Path
import time,re,sys
import battery_report

def checksum(data):
    h=2166136261
    for b in data:
        h=((h^b)*16777619)&0xffffffff
    return h

def fetch(port,offset):
    for attempt in range(4):
        port.write(f"\r\nsd power {offset}\r\n".encode())
        deadline=time.monotonic()+1.6
        while time.monotonic()<deadline:
            line=port.read_until(b'\n',512).strip()
            if line.startswith(b'PWR2 ERR'): raise RuntimeError("存储卡读取失败 "+line.decode('ascii','replace'))
            if b'sd: mounted' in line: raise RuntimeError("旧固件不支持导出，请先更新码表固件")
            m=re.fullmatch(rb'PWR2 (\d+) (\d+) ([0-9a-f]{0,384}) ([0-9a-f]{8})',line)
            if not m or int(m[1])!=offset or len(m[3])%2: continue
            payload=bytes.fromhex(m[3].decode())
            size=int(m[2])
            if len(payload)==min(192,size-offset) and checksum(payload)==int(m[4],16):
                return size,payload
    raise RuntimeError(f"偏移 {offset} 处响应超时或校验失败，请重试")

def download(port,path):
    size=None
    offset=0
    tmp=path.with_suffix('.part')
    with tmp.open('xb') as f:
        while size is None or offset<size:
            total,data=fetch(port,offset)
            if size is None:
                size=total
                if not data.startswith(b'uptime_ms,event,elapsed_s,screen_s,percent,mV,current_mA,design_mAh,used_mAh,covered_ms'):
                    raise RuntimeError("文件为空或表头异常")
            if total<size: raise RuntimeError("导出期间文件变短，请重试")
            data=data[:size-offset]
            f.write(data)
            offset+=len(data)
            if offset%12288==0: print(offset,'/',size,flush=True)
    tmp.rename(path)
    return path

def main():
    import device as flash_nav
    import serial
    path=Path(__file__).resolve().parent/datetime.now().strftime("Power-USB-%Y%m%d-%H%M%S-%f.csv")
    with serial.Serial(None,115200,timeout=.35,write_timeout=2) as port:
        port.port=flash_nav.port()
        port.dtr=port.rts=False
        port.open()
        time.sleep(.4)
        download(port,path)
    print("已校验并导出",path)
    battery_report.analyze(path)
if __name__=='__main__':
    try: main()
    except (RuntimeError,OSError,ValueError) as exc:
        print("导出失败",exc)
        sys.exit(1)
