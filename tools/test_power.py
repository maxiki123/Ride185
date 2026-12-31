"""Run with python tools/test_power.py. No hardware or personal logs required."""
from pathlib import Path
import tempfile
import unittest
import power_usb
import battery_report

HEADER = b"uptime_ms,event,elapsed_s,screen_s,percent,mV,current_mA,design_mAh,used_mAh,covered_ms\n"
DATA = HEADER + (b"0,start,0,0,-1,3700,-180,3000,0,0\n"
                 b"10000,sample,10,10,-1,3690,-180,3000,0.5,10000\n"
                 b"26000,stop,20,20,-1,3810,210,3000,1,20000\n")

class FakePort:
    retry = True
    def write(self, cmd):
        self.offset = int(cmd.split()[-1])
    def read_until(self, *args):
        if self.retry:
            self.retry = False
            return b"PWR2 0 999 aa 00000000\n"
        chunk = DATA[self.offset:self.offset+192]
        return f"PWR2 {self.offset} {len(DATA)} {chunk.hex()} {power_usb.checksum(chunk):08x}\n".encode()

class TestLog(unittest.TestCase):
    def test_export(self):
        with tempfile.TemporaryDirectory() as folder:
            file = power_usb.download(FakePort(), Path(folder)/"test.csv")
            self.assertEqual(file.read_bytes(), DATA)
            groups = battery_report.analyze(file)
            self.assertEqual(groups[0][-1][:4], (20,20,20000,1.0))

if __name__ == "__main__":
    unittest.main()
