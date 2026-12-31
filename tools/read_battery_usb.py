import device as f
import serial,time,re
from datetime import datetime
def capture():
    with serial.Serial(None,115200,timeout=.2,write_timeout=2) as s:
        s.port=f.port()
        s.dtr=False
        s.rts=False
        s.open()
        path=f.ROOT/('Battery-USB-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f')+'.log')
        with path.open('xb') as out:
            print('日志位置',path,flush=True)
            time.sleep(.4)
            for cmd in ('log','sys','battery','sd','rtc'):
                s.write(('\r\n'+cmd+'\r\n').encode())
                stop=time.monotonic()+(2.5 if cmd=='log' else 1.1)
                while time.monotonic()<stop:
                    out.write(s.read(4096))
                out.flush()
    t=path.read_bytes().decode('utf8','replace')
    for line in t.splitlines():
        if re.search('battery:|sys: up|sd: mounted|BQ27220|rtc:',line,re.I):print(line[:200])
    up=re.findall(r'sys: up ([0-9.]+) s',t)
    if up:print('本次开机时长约 %.1f 分钟，含接线时间'%(float(up[-1])/60))
    else:print('未获得运行时长，请保留日志。')
    print("电流和功率为瞬时读数，负值放电，正值充电。历史耗电请查看 USB 导出的 CSV。")
if __name__=='__main__':
    try:capture()
    except (RuntimeError,OSError) as e:print('读取失败',e);raise SystemExit(1)
