# ESP32 温度记录仪 · P24

上电约 1～2 秒后写入首条记录，此后每分钟写一条。默认离线工作，用启动编号和本次开机秒数定位样本。填入 Wi-Fi 后，校时成功的记录还会带北京时间。

> 读取温度 → 生成时间和状态字段 → 追加 CSV → 检查写卡结果

[主程序](P24_TempLogger/P24_TempLogger.ino) · [完整工程](P24_TempLogger/) · [PlatformIO 配置](P24_TempLogger/platformio.ini) · [编译方式](#编译方式)

## 工作原理

1. **把测温和写卡分开**　DS18B20 完成一次温度转换需要时间。`board::temperature()` 发出转换命令后先返回上一次读数，约 800 毫秒后再取回新结果、校验数据并启动下一次转换。等待期间主循环仍能处理联网和计时。
2. **按开机时间安排记录**　`nextLog` 依据 `esp_timer_get_time()` 计算下次记录时刻，间隔为 60 秒。联网校时只影响记录里的日期时间。若程序错过采样点，就跳到下一个时刻，避免拿一个新读数填满过去几分钟。
3. **让缺失数据可以辨认**　`recordSample()` 遇到无效读数会把温度列留空，并标记 `SENSOR_ERROR`，这样真实的零摄氏度仍能与测量失败区分。程序先把整行发到串口，再由 `appendCsv()` 尝试写卡。

**动手验证**　断电后只留核心板，不插卡、不接探头，按默认离线配置启动。串口应先显示带有 `SENSOR_ERROR` 的记录，再提示写卡失败。约一分钟后应再出现一行，启动编号相同，开机秒数增加约 60。

## 断电接线

先对照原理图核实引脚、驱动和模块工作电压。以下是经典 ESP32 的建议跳线。DS18B20 引脚在 `Board.h` 的 `TEMP_PIN` 修改，卡槽的四个引脚在 `P24_TempLogger.ino` 开头修改。

| 模块信号 | ESP32 接口 |
|---|---|
| DS18B20 的 VDD、GND、DQ | 3.3 V、地、GPIO4，DQ 与 3.3 V 之间需约 4.7 kΩ 上拉，模块自带时无需另加 |
| SPI microSD 的 CS、SCK | GPIO5、GPIO18 |
| SPI microSD 的 MISO（DO）、MOSI（DI） | GPIO19、GPIO23 |

使用逻辑电平兼容 3.3 V 的 SPI 卡槽，按模块资料供电并共地。**GPIO18、19、23 与其他项目的数码管共用。** 本程序不启动数码管。请断开与这些引脚冲突的模块，固定布线无法断开时，改用可用的 SPI 引脚并同步修改代码。GPIO5 是启动配置脚，上电时避免被外部电路强制拉低。

## 准备与验证

1. 使用一张已有 FAT32 文件系统的 microSD 卡，先备份重要数据。断电插卡。本程序会在卡根目录创建或追加 `P24TEMP.CSV`，不会自动格式化卡。若已有其他程序的同名文件，请先另存。
2. Arduino IDE 打开 `P24_TempLogger.ino`。离线时保留 `Settings.h` 中两个空字符串。需要联网校时才填写自己的 2.4 GHz Wi-Fi 名称和密码，分享前清空。只需 ESP32 核心库。
3. 选择匹配的 ESP32 板和端口上传，打开 **115200** 波特率串口监视器。看到两次 `# SD saved` 后，等写入结束再断电取卡，用电子表格打开 CSV。

下面是两条示例记录。第一条尚未校时，第二条已校时。温度保留两位小数，显示位数不代表测量精度。

```csv
boot_id,uptime_s,time_utc8,temp_c,status
B1,1,,24.56,OK
B1,61,2026-01-01 08:01:01,24.63,OK
```

- `boot_id` 通常从 B1 递增。若启动计数无法保存，程序改用 R 开头的临时随机编号。擦除非易失存储会重置计数。
- `uptime_s` 是自本次开机起的秒数。`time_utc8` 无有效时间时留空。校时成功后临时断网仍可沿用系统时钟。
- `temp_c` 是摄氏温度。读数无效时该列留空，`status` 写入 `SENSOR_ERROR`，请检查传感器方向、共地和上拉。

## 排错

卡缺失、供电不足、空间用尽或写入失败时，串口仍会输出记录，并在下个采样点重试。未写入的行不会自动补存。若提示 `unexpected header`，先备份并另存卡上同名文件。请在断电后插拔卡，避免写入过程中断电。

## 编译方式

下载仓库并解压，保留 [P24_TempLogger](P24_TempLogger/) 目录名和内部结构。本文中的工程目录均指这个子目录。

配套文件　[Board.h](P24_TempLogger/Board.h) · [Settings.h](P24_TempLogger/Settings.h)

- **Arduino IDE**　在开发板管理器安装 Espressif 的 esp32 4.0.0，打开 [P24_TempLogger.ino](P24_TempLogger/P24_TempLogger.ino)，选择 ESP32 Dev Module、4 MB Flash 和 Huge APP 分区，点击“验证”。
- **PlatformIO**　在 VS Code 单独打开含有 [platformio.ini](P24_TempLogger/platformio.ini) 的工程目录并点击 Build，或在该目录执行 `pio run`。[pio/main.cpp](P24_TempLogger/pio/main.cpp) 引入同一份主程序。
- **串口**　选择本次识别的 USB 串口，波特率为 115200。同一时刻只允许一个程序占用串口。

个人配置只在本机填写，提交代码前请移除真实凭据。

本项目已按经典 ESP32-WROOM-32 的目标配置完成编译检查，尚未在具体底板上完整实测。烧录会替换当前应用。接线前请断电，按实物确认引脚和驱动型号，ESP32 的 GPIO 使用 3.3 V 逻辑。
