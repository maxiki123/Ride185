# 读取耗电记录

安装 `tools/requirements.txt` 中的依赖，使用支持数据传输的 USB 线。保持码表正常运行，关闭占用串口的监视器。

| 命令 | 用途 |
| --- | --- |
| `python tools/read_battery_usb.py` | 采集接线后的设备状态 |
| `python tools/power_usb.py` | 导出 SD 卡 /bike/power_v2.csv 到 tools/Power-USB-*.csv 并分析 |
| `python tools/battery_report.py 文件路径` | 分析已有 CSV |
| `python tools/test_power.py` | 用合成数据测试分块传输、校验和重试 |

Windows 可双击 tools 下对应 CMD。脚本自动选择 VID 303A、PID 1001 的唯一设备。多台设备时先在 PowerShell 运行 `$env:RIDE185_PORT="COM7"`，换成实际端口，再在同一窗口运行 Python 命令。

放电为负，充电为正。日志按 start、sample、stop 或 removed 分段。elapsed_s 是该段运行秒数，screen_s 是亮屏秒数，covered_ms 是有效采样毫秒数。used_mAh 只计有效区间。percent 为 -1 表示不可用，design_mAh 为芯片报告的设计值，不能据此认定电池实际容量。短时耗电不足以推断完整续航。

对比固件时固定亮度和导航场景，分开测静置和移动导航。出现采样空缺时保留原文件，报告问题前删去设备身份和位置数据。
