# 从源码构建

建议使用短英文路径。以下命令从仓库根目录运行。Windows 的 Python 命令可按安装方式换成 `py -3`。

## Android

使用 JDK 17、Gradle 8.2、Android SDK 34 和 Build Tools 34。最低 Android 8，目标 ABI 为 armeabi-v7a 和 arm64-v8a。安装 Android SDK 后设置 ANDROID_HOME，或在 android/local.properties 中配置 sdk.dir。本仓库使用本机 Gradle。

```sh
gradle -p android :app:assembleDebug
gradle -p android :app:signingReport
```

产物在 `android/app/build/outputs/apk/debug/app-debug.apk`。也可以用 Android Studio 打开 android 目录，选择本机 Gradle 8.2。

高德控制台中填写应用 ID `com.bikehud.ride185` 和本机签名证书的 SHA-1。SDK Key 与 Web 服务 Key 分开申请，在手机设置的导航配置里输入。不同签名不能直接覆盖安装，操作前先备份原有轨迹。生产部署应将 Web 服务凭据和请求校验放到受控服务端。

## ESP32-S3

适配微雪 ESP32-S3-Touch-LCD-1.85B，16 MB Flash、8 MB OPI PSRAM。代码中的 amoled175 是沿用的 Halo 端口名，不能据此判断其他型号能直接烧录。

1. 安装 Python 3.11、Arduino CLI，在 Arduino CLI 配置中添加 Espressif 开发板索引。安装依赖。

```sh
python -m pip install -r tools/requirements.txt
arduino-cli core update-index --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core install esp32:esp32@3.3.11 --additional-urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli lib install ArduinoJson@7.4.3
```

2. 从 [Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC) 获取可变字重 TTF，将下方文件名换成实际路径。字体文件由你本地提供。发布派生字体或含字体的固件前保留对应授权与署名。

```sh
python tools/build.py "NotoSansSC-VF.ttf"
```

脚本生成 bike_ink.h 和 src/cjk_font.cpp，再调用 arduino-cli，编译结果放到 out。只生成字体时追加 `--fonts-only`。检查 app 必须能放入 3 MiB 应用分区。

3. 仅在核实板型、备份原固件和数据后执行烧录。将 PORT 替换为实际串口。完整上传可能覆盖原来的分区表和引导程序。

```sh
arduino-cli board list
arduino-cli upload -p PORT --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,FlashMode=qio,PartitionScheme=app3M_fat9M_16MB,USBMode=hwcdc,CDCOnBoot=cdc,UploadSpeed=921600" --input-dir out firmware/PopkaWatch
```

首次启动先检查触摸、屏幕方向、蓝牙和 SD 卡挂载。自行准备地图时使用配套手机端的导出格式，城市底图放卡根目录 CITY.bhm。可选的兼容语音包使用根目录 VOICE.BIN，主题资源使用 KIKI/，文件尺寸与校验值见 KikiAssets.h。不要把无关音频文件改名使用。
