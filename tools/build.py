"""Build only. Flashing is a separate, explicit step."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BOARD = "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,FlashMode=qio,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc,UploadSpeed=921600"

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("font", type=Path, help="Noto Sans SC variable TTF")
    parser.add_argument("--cli", default="arduino-cli")
    parser.add_argument("--fonts-only", action="store_true")
    args = parser.parse_args()
    if not args.font.is_file():
        parser.error("Font file not found")
    subprocess.run([sys.executable, "-X", "utf8", ROOT/"tools/fonts.py", args.font.resolve()], check=True)
    if args.fonts_only:
        return
    if not shutil.which(args.cli):
        parser.error("Install arduino-cli or specify --cli")
    subprocess.run([args.cli, "compile", "--fqbn", BOARD, "--libraries", ROOT/"libraries",
                    "--output-dir", ROOT/"out", ROOT/"firmware/PopkaWatch"], check=True)

if __name__ == "__main__":
    main()
