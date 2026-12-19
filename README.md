# Door sensor ESP32-C6

Board Nano ESP32-C6 (Muse Lab V1711, 8 MB flash, DIO mode) + magnetic contact + buzzer
+ up to 3 PIR motion sensors + 4 LEDs. Posts door state (open/closed) and PIR motion to
TIQN ERP qua HTTPS. Hiển thị trên /door_control dưới dạng monitor-only door card, và
Telegram alert dùng dữ liệu này.

Board được định danh bằng **MAC address**. `DOOR_ID` trong `secrets.h` chỉ dùng trong giai đoạn
chuyển tiếp (transition period), server sẽ tự map MAC → door.

Server side: `customize_erpnext/network/door/sensor.py`, `network/door/README.md` section 13.

First door: **Canteen**, `door_id = production_canteen` (16/12/2026).

## Cấu trúc project

```
door-sensor/
├── include/
│   ├── config.h            # Pins, timing, URL, OTA settings
│   ├── root_ca.h           # ISRG Root X1 + X2 (Let's Encrypt CA)
│   ├── secrets.example.h   # Template - copy thành secrets.h
│   └── secrets.h           # (git-ignored) Wi-Fi, API token, door ID
├── src/
│   └── main.cpp            # Toàn bộ firmware (2 task: loop + netTask)
├── platformio.ini          # Build config (pioarduino 61.04.00, Arduino core 4.0.0)
└── README.md
```

## Wiring

| Part | Board pin | Notes |
|---|---|---|
| Magnetic contact (2-wire, NC, ~1 m) | **GPIO2** và **GND** | internal pull-up; khuyến nghị gắn tụ 100 nF từ GPIO2 đến GND chống nhiễu |
| Buzzer MH-FMD (active, 3 pin) | **GPIO10** (I/O), **3V3** (VCC), **GND** | active LOW, xem mục "Buzzer" bên dưới |
| Green LED — cửa đóng (Vf 3.6 V) | **GPIO18** → transistor Q1 | LED cấp nguồn từ **5 V**, xem mục "LEDs from 5 V" bên dưới |
| Red LED — cửa mở (Vf 3.9 V) | **GPIO19** → transistor Q2 | dây đổi so với v1.0 (trước là blue) |
| Blue LED — trạng thái (Vf 3.6 V) | **GPIO20** → transistor Q3 | dây đổi so với v1.0 (trước là red) |
| White LED — PIR motion | **GPIO11** → transistor Q4 | LED mới, cùng mạch 5V như các LED khác |
| PIR slot 1 (Hikvision DS-PDP18-EG2) | **GPIO21** | NC dry contact, xem mục "PIR" bên dưới |
| PIR slot 2 | **GPIO22** | (tùy chọn, cùng cách đấu) |
| PIR slot 3 | **GPIO23** | (tùy chọn, cùng cách đấu) |
| UPS mini 5V output | **5V** + **GND** pins (hoặc cổng USB) | adapter cấp nguồn trực tiếp, 18650 chỉ là backup |

> Số in trên board Nano ESP32-C6 chính là số GPIO. VD: chân ghi "2" = GPIO2.

### LEDs from 5 V (LEDs cần 3.6 / 3.6 / 3.9 V)

GPIO chỉ cho 3.3 V, thấp hơn Vf của LED → LED sẽ tối hoặc rất mờ.
Mỗi LED được cấp nguồn từ chân **5V** của board, đóng ngắt bởi transistor NPN nhỏ (S8050 / 2N2222 / BC337)
hoặc N-MOSFET logic level (AO3400, 2N7002). Logic GPIO không đổi (HIGH = sáng).

```
5V ── R_led ──►|── LED ── C (Q)            GPIO ── 1 kΩ ── B (Q)        E (Q) ── GND
```

| LED | R_led (≈5 mA từ 5 V) | Sáng hơn (≈10 mA) |
|---|---|---|
| Green 3.6 V (cửa đóng) | 270 Ω | 150 Ω |
| Red 3.9 V (cửa mở) | 220 Ω | 110 Ω |
| Blue 3.6 V (trạng thái) | 270 Ω | 150 Ω |
| White ~3.2 V (PIR motion) | 330 Ω | 180 Ω |

R_led = (5 − Vf − ~0.1 V transistor) / I. PWM 40% trong `config.h` (`LED_DUTY`) vẫn dim LED.
Ở 5 mA, đặt 255 nếu quá mờ. Với MOSFET: dùng 100 Ω thay 1 kΩ trên gate, thêm 100 kΩ từ gate xuống GND.

Không dùng GPIO 4/5/8/9/15 (strapping; GPIO8 = on-board RGB LED), 12/13 (USB), 16/17 (UART).

### Buzzer MH-FMD

Module buzzer active 3 chân (VCC / GND / I/O), kích mức **thấp** (LOW = kêu), có sẵn transistor PNP trên module.

- I/O → **GPIO10** trực tiếp (không cần điện trở).
- VCC → **3V3** của board. **Không dùng 5V**: PNP trên module cấp 5V thì GPIO mức cao 3.3V không tắt được → kêu liên tục.
- GND → GND board.

Firmware dùng IDF gpio API (`gpio_set_level(HIGH)` trước `gpio_set_direction(OUTPUT)`) để tránh beep khi khởi động.
Nếu vẫn bíp rất ngắn lúc reset: thêm điện trở 10 kΩ kéo I/O lên 3V3 (chấp nhận được).

### PIR Hikvision DS-PDP18-EG2

Cảm biến hồng ngoại phát hiện chuyển động, nguồn **12V riêng** (không lấy từ board), GND chung.

```
3V3 ── 10kΩ ──┬── 1kΩ ── ALARM (PIR) ── GND (chung)
              │
              ├── 100nF ── GND (sát board, chống nhiễu dây dài)
              │
              └── GPIOxx (21/22/23)
```

- Jumper EOL trên PIR = không điện trở → ALARM là tiếp điểm khô NC (thường đóng).
- NC: yên = LOW (mạch kín), chuyển động = HIGH (mạch hở). Đứt dây = "chuyển động" (an toàn).
- Nếu PIR dùng tiếp điểm NO: đổi `PIR_LEVEL_MOTION` trong `config.h` sang `LOW`.
- Đo lại bằng đồng hồ khi lắp để xác nhận NC/NO.
- Mỗi board tối đa 3 khe PIR (slot 1/2/3). Server bật/tắt từng khe qua field `pirs` trong response.
  Khe không bật thì firmware không đọc (pull-up giữ HIGH, không ảnh hưởng).

### On-board RGB LED (GPIO8)

Board có sẵn WS2812 trên chân GPIO8 (strapping pin, chỉ ghi sau boot). Firmware mirror trạng thái LED rời,
ưu tiên từ cao xuống thấp:

1. **OTA**: chạy vòng green → red → blue (cùng nhịp 300 ms)
2. **Blue sáng** (status blink / error): xanh dương
3. **White sáng** (motion blink): trắng
4. **Cửa**: xanh lá (đóng) / đỏ (mở)

Khi blue/white đang ở pha tắt → hiện màu cửa. Chỉ ghi WS2812 khi màu thực sự đổi.
Độ sáng: `ONBOARD_RGB_DIM` trong `config.h` (mặc định 20/255).

## LEDs

| LED | Pattern | Ý nghĩa |
|---|---|---|
| Green (cửa đóng) | sáng liên tục | door closed |
| Red (cửa mở) | sáng liên tục | door open |
| Blue (trạng thái) | tắt | ERP nhận report OK |
| Blue | chớp 150 ms | vừa gửi 1 report (khi link OK) |
| Blue | nhấp nháy nhanh (5/s) | không có Wi-Fi |
| Blue | nhấp nháy chậm (1/s) | Wi-Fi OK nhưng ERP không phản hồi, retry mỗi 5 s |
| Blue | nháy đôi, nghỉ 2 s | ERP từ chối: sai token (401/403), hoặc sensor chưa Enabled |
| Blue | sáng liên tục | đang khởi động |
| White (motion) | nháy 250/250 ms | PIR đang phát hiện chuyển động (tắt sau 10 s yên) |
| White | tắt | không có khe PIR nào bật hoặc yên |
| Cả 4 | lần lượt, 1 vòng | lamp test khi bật nguồn (green → red → blue → white, 300 ms) |
| OTA | green → red → blue lặp | đang tải + flash OTA firmware (white tắt) |

Door LEDs theo contact cục bộ, kể cả khi mất mạng. Tất cả LED tắt = mất nguồn hoặc board treo.

## Build và flash qua USB (VS Code + PlatformIO)

### Yêu cầu

- VS Code + extension **PlatformIO IDE**
- Cáp USB-C nối vào cổng **UART** trên board (không phải cổng USB)

### Các bước

1. Mở folder `door-sensor` trong VS Code.
2. Copy `include/secrets.example.h` thành `include/secrets.h`, điền thông tin:
   - `WIFI_SSID` / `WIFI_PASSWORD`: Wi-Fi 2.4 GHz tại nơi lắp
   - `API_TOKEN`: ERP > User `esp32_door@tiqn.com.vn` > Settings > API Access > **Generate Keys**. Nhập dạng `api_key:api_secret`
   - `DOOR_ID`: không cần (board tự định danh bằng MAC). Chỉ define nếu cần map vào door cũ (transition period)
   - **`secrets.h` nằm trong .gitignore: không commit, không gửi qua chat/ticket**
3. Lần build đầu tiên PlatformIO tải pioarduino platform (~1 GB, vài phút).
4. Click PlatformIO **Upload** (hoặc `pio run -t upload -e usb`).
5. Click **Monitor** (hoặc `pio device monitor`) để xem Serial 115200.

### Đổi board mới / đổi door

Board tự định danh bằng MAC — không cần sửa firmware khi đổi board hay lắp thêm cửa mới.
`secrets.h` chỉ chứa Wi-Fi + API_TOKEN, dùng chung cho mọi board (cùng user `esp32_door`).
Board mới cắm vào → ERP tự tạo Door Sensor (disabled) → admin nhập Location + bật.

## Build file .bin (cho OTA hoặc lưu trữ)

```bash
# Build firmware
pio run -e usb

# File output:
#   .pio/build/usb/firmware.bin          ← file này dùng cho OTA
#   .pio/build/usb/firmware.factory.bin  ← full image (bootloader + partitions + app)
```

File `firmware.bin` (~1.2 MB) là file upload lên ERP server cho OTA.
File `firmware.factory.bin` (~1.3 MB) chỉ dùng khi flash lần đầu qua USB.

### Tính MD5 cho OTA

```bash
# Linux/Mac
md5sum .pio/build/usb/firmware.bin

# Windows (PowerShell)
Get-FileHash .pio/build/usb/firmware.bin -Algorithm MD5

# Windows (Git Bash / MSYS2)
md5sum .pio/build/usb/firmware.bin
```

Server ERP cần `md5` và `size` (bytes) của `firmware.bin` khi tạo OTA record.

## OTA (Over-The-Air update)

Firmware hỗ trợ OTA qua ERP server. Board **không cần tháo** khi cập nhật firmware mới.

### Cách hoạt động

1. Board gửi heartbeat mỗi 60 s. ERP server kiểm tra có firmware mới không.
2. Nếu có, ERP trả thêm field `ota` trong response:
   ```json
   {
     "ok": true,
     "ota": {
       "version": "2.1.0",
       "url": "https://erp.tiqn.com.vn:8888/api/method/customize_erpnext.network.door.sensor.firmware",
       "size": 1243725,
       "md5": "a1b2c3d4e5f6..."
     }
   }
   ```
3. Board tải firmware từ URL (có gửi header `Authorization: token ...`, giống khi report).
4. Flash vào OTA partition, reboot.
5. Firmware mới chạy, gửi report. Chỉ khi nhận được `ok:true` từ ERP thì mới xác nhận firmware hợp lệ
   (`esp_ota_mark_app_valid_cancel_rollback()`).
6. Nếu firmware mới không nhận được `ok:true` trong 30 phút → reboot → bootloader tự rollback về firmware cũ.

### Bảo vệ rollback (NVS)

- Trước khi flash: board lưu version đang tải vào NVS key `pending`.
- Sau boot firmware mới + nhận `ok:true`: xóa `pending` → xác nhận thành công.
- Nếu rollback xảy ra (firmware cũ boot lại): phát hiện `pending != FW_VERSION`, lưu vào key `skip` → **bỏ qua version đó vĩnh viễn**, không thử lại.
- Nếu tải firmware lỗi (HTTP fail, flash fail, MD5 sai): chờ **30 phút** mới thử lại (cooldown).

### Quy trình đẩy OTA lên server

1. Sửa `FW_VERSION` trong `include/config.h` (ví dụ: `"2.1.0"`)
2. Build: `pio run -e usb`
3. Lấy file `.pio/build/usb/firmware.bin`, tính MD5 và size
4. Upload file lên ERP và tạo OTA record với version, URL, size, md5
5. Board sẽ tự phát hiện trong vòng 60 s (heartbeat tiếp theo) và bắt đầu tải

### LED khi OTA

- 3 LED (green → red → blue) chạy vòng mỗi 300 ms, white tắt. RGB on-board mirror cùng vòng.
- Animation chạy từ `loop()` nên mượt khi đang tải firmware.
- Sau khi flash xong → board reboot → lamp test → hoạt động bình thường.
- OTA lỗi → đèn về hiển thị bình thường ngay.

### Dual OTA partition

Board dùng partition table `default_8MB.csv` với 2 app partition (app0 + app1).
Firmware mới được flash vào partition trống, firmware cũ vẫn còn nguyên.
Nếu rollback → bootloader quay lại partition cũ, không mất firmware.

## Bench test (trước khi lắp đặt)

1. Điền `secrets.h` (Wi-Fi, API_TOKEN), flash, bật nguồn.
   - Lamp test (4 LED lần lượt: green → red → blue → white) → buzzer test beep ngắn → blue steady → blue tắt.
   - ERP tự thêm Door Sensor mới (tên từ MAC, vd `c6-db7714`) ở trạng thái **disabled** → blue nháy đôi. Bình thường.
   - Vào ERP tick **Enabled** (và nhập Location): trong 60 s blue LED tắt. Blue chớp 150 ms mỗi lần gửi report.
   - Serial hiện `[http] body: {...}` với heartbeat đầu tiên — kiểm tra có `"health":{...}` và `"reset":"power_on"`.
2. **Door**: di chuyển nam châm: green và red đổi sau ~500 ms (debounce). Blue chớp 1 lần khi gửi change.
   Trên /door_control card cập nhật trong ~15 s. Nếu đảo ngược, sửa `SENSOR_LEVEL_OPEN` trong `config.h`.
3. **Buzzer**: trong ERP Door Settings, đặt giờ làm sao cho hiện tại là "ngoài giờ". Chờ heartbeat
   → Serial hiện `[alarm] armed`. Mở cửa (hoặc rút nam châm) → buzzer kêu. Đóng cửa → buzzer tắt.
4. **PIR + White LED**: trong ERP bật slot 1 (`pirs:[1]`). Chờ heartbeat → Serial `[pir] slot 1 enabled`.
   - Chưa có PIR thật: rút/cắm dây nối GPIO21 ↔ GND để giả lập motion/quiet.
   - Có PIR: vẫy tay trước PIR → Serial `[pir] slot 1 motion`, **white LED nháy**.
     Đứng yên 10 s → `[pir] slot 1 quiet`, white tắt.
   - Nếu `alarm` armed + `pir_buzzer` true: PIR motion cũng kích buzzer (kêu 30 s sau motion cuối).
   - Tắt khe trên ERP: white không nháy nữa.
5. **Mạng**: tắt Wi-Fi hoặc rút mạng: blue blink nhanh, door LEDs và white LED vẫn hoạt động.
   Mở/đóng cửa vài lần, rồi nối lại mạng. Mọi thay đổi xuất hiện trong log (queued, tối đa 32 event).
6. **OTA**: nạp firmware mới → LED chạy vòng (green → red → blue, 300 ms mỗi đèn), white tắt.
   OTA lỗi (ngắt mạng giữa chừng) → đèn về bình thường, board vẫn chạy.
7. **Health kiểm tra**: rút điện cắm lại → `reset=power_on`. Sau OTA → `reset=software`.
   Kiểm tra `wifi_drops` tăng khi rút/cắm lại mạng.
8. **UPS**: rút adapter: UPS giữ board hoạt động (blue vẫn tắt).
9. Lắp board vào vị trí thật. Vào ERP nhập Location cho Door Sensor.

## Serial log

Serial 115200, format:

```
[sys] door sensor fw 1.0.0, MAC AC:EB:E6:DB:77:14, reset=power_on
[door] at boot: CLOSED
[wifi] connected 10.0.1.81 rssi=-45
[http] body: {"mac":"AC:EB:E6:DB:77:14","state":"closed","event":"heartbeat",...,"health":{"temp_c":47.5,"heap_free":182340,"heap_min":151200,"uptime_s":65,"reset":"power_on","wifi_drops":0},"pir":{}}
[http] boot closed age=1523ms -> 200
[ota] firmware validated (rollback cancelled)
[sys] server door_id: production_canteen
[alarm] armed (outside working hours)
[pir] slot 1 enabled
[door] OPEN
[http] change open age=520ms -> 200
[pir] slot 1 motion
[http] motion open age=0ms -> 200
[pir] slot 1 quiet
[http] heartbeat closed age=0ms -> 200
```

Các prefix:
- `[sys]` — khởi động (kèm reset reason), door_id từ server
- `[door]` — thay đổi trạng thái cửa
- `[wifi]` — kết nối / mất Wi-Fi
- `[http]` — gửi report, mã HTTP response. Body heartbeat đầu tiên in đầy đủ (không có token)
- `[ota]` — OTA update (tải, flash, rollback, skip, cooldown)
- `[alarm]` — armed/disarmed, timeout
- `[pir]` — slot enabled/disabled, motion/quiet

## Behaviour

- **Debounce 500 ms** (cửa có tay đẩy tự đóng, dội ngắn khi khép). Giờ sự kiện (`age_ms`) lấy từ lúc
  **bắt đầu đổi trạng thái** (trước debounce), tính lại mỗi lần gửi/gửi lại. Mỗi thay đổi được queue.
  Sau boot, queue đi ra từ cũ đến mới. Event chỉ xóa khỏi queue khi ERP trả 200.
  Queue đầy (32) → drop event cũ nhất (giữ event mới nhất).
- `boot` gửi 1 lần với state khi bật nguồn. `heartbeat` mỗi 60 s, bỏ qua nếu vừa gửi gì đó.
  ERP đánh dấu door offline sau 5 phút im lặng.
- **MAC identification**: board gửi `mac` (AA:BB:CC:DD:EE:FF) trong mọi report. Server tự map MAC → door.
  Board mới: ERP tự thêm Door Sensor tắt tên `c6-ddeeff`, admin nhập Location + bật.
- **HTTPS** đến `erp.tiqn.com.vn:8888`, verify cert ISRG Root X1 + X2 (`include/root_ca.h`), keep-alive.
  Cần DNS nhà máy (`erp.tiqn.com.vn` → `10.0.1.20`).
- **Wi-Fi**: chỉ 2.4 GHz (C6), không modem sleep (cắm điện). Mất Wi-Fi 60 s → restart Wi-Fi.
- **Watchdog 60 s**. Không gửi được gì trong 30 phút → reboot. ERP từ chối (blue nháy đôi) không trigger reboot.
- **Health**: event `boot` và `heartbeat` gửi kèm `"health":{temp_c, heap_free, heap_min, uptime_s, reset, wifi_drops}`.
  ERP nhận sẵn, hiện trong Door Sensor record. `reset` = lý do reset gần nhất (power_on / software / watchdog / ...).
  `wifi_drops` = số lần mất Wi-Fi từ lúc boot.

### Alarm (buzzer ngoài giờ làm)

Server trả `"alarm": true/false` trong response heartbeat và change:
- `true` = ngoài giờ làm (theo Door Settings trên ERP; Chủ nhật + ngày lễ cả ngày, trừ khi có tăng ca).
- Buzzer kêu khi `alarm = true` **VÀ** (cửa mở **HOẶC** PIR phát hiện chuyển động trong 30 s gần nhất).
- Khi buzzer đang kêu: heartbeat tăng lên mỗi 10 s (thay vì 60 s) để nhận lệnh mute sớm.
- Mute: người dùng tắt buzzer từ /door_control → server trả `alarm: false` trong thời gian mute.
- Timeout: không nhận `alarm` từ server trong 5 phút → tự tắt buzzer (không kêu mãi vì giá trị cũ).
- Pattern: beep 500 ms on / 500 ms off.

### PIR (phát hiện chuyển động)

Server bật/tắt từng khe PIR qua field `pirs` (array slot numbers) trong response. Chưa nhận `pirs` = không đọc PIR nào.

**Lọc trạng thái (asymmetric debounce)**:
- Yên → chuyển động: chân giữ mức ≥ **200 ms** → trigger ngay. Gửi event `motion` với `pir_slot`.
- Chuyển động → yên: chân giữ mức yên liên tục ≥ **10 s** → mới tính là yên. Gửi 1 heartbeat ngay (với `pir:{}` showing false). Người đi lại làm PIR nháy liên tục → vẫn là 1 lần "chuyển động" dài.
- Giữa 2 lần gửi do PIR: cách nhau ≥ **5 s**. Trong lúc chờ, chỉ gửi trạng thái mới nhất (không xếp hàng).

**Heartbeat `pir:{}`**: mọi heartbeat luôn gửi trạng thái PIR thực tế (true/false) của các khe đang bật. Giá trị 30 s linger chỉ dùng cho buzzer, không ảnh hưởng status gửi lên server.

**`pir_buzzer`**: server trả `true/false` — có cho buzzer kêu khi PIR phát hiện chuyển động hay không (cấu hình trong Door Settings).

## Lỗi thường gặp

### Flash không được / board không nhận

| Triệu chứng | Nguyên nhân | Cách sửa |
|---|---|---|
| Không tìm thấy COM port | Cáp USB chỉ sạc, không có data | Đổi cáp USB-C có data. Thử cắm cổng USB khác |
| Upload failed: could not open port | Cổng COM sai hoặc đang bị Monitor giữ | Tắt Monitor, kiểm tra `upload_port` trong `platformio.ini` (mặc định COM4) |
| Upload failed, board reset liên tục | Board bị kẹt | Giữ nút BOOT, nhấn RESET, thả BOOT, rồi upload |
| `assert failed: __esp_sys_init_fn_init_flash` (crash khi boot) | Flash mode sai (QIO thay vì DIO) | Kiểm tra `board_build.flash_mode = dio` trong `platformio.ini`. Flash erase toàn bộ: `pio run -t erase -e usb` rồi upload lại |

### Wi-Fi / mạng

| Triệu chứng | Nguyên nhân | Cách sửa |
|---|---|---|
| Blue blink nhanh liên tục | Sai SSID/password hoặc Wi-Fi 5 GHz only | Kiểm tra `secrets.h`. ESP32-C6 chỉ hỗ trợ 2.4 GHz |
| Blue blink chậm (Wi-Fi OK nhưng ERP lỗi) | ERP server down, sai URL, cert hết hạn, DNS không resolve | Ping `erp.tiqn.com.vn` từ cùng mạng. Kiểm tra `REPORT_URL` trong `config.h`. Nếu cert ISRG hết hạn → update `root_ca.h` |
| Blue nháy đôi | Token sai hoặc sensor disabled | Kiểm tra `API_TOKEN` trong `secrets.h`. Vào ERP kiểm tra Door Sensor có Enabled không |
| MAC hiện 00:00:00:00:00:00 | `WiFi.macAddress()` gọi trước `WiFi.mode()` | Đã fix trong firmware (gọi `WiFi.mode(WIFI_STA)` trước) |

### OTA

| Triệu chứng | Nguyên nhân | Cách sửa |
|---|---|---|
| OTA không bắt đầu | Board chưa nhận heartbeat, hoặc `FW_VERSION` chưa đổi | Chờ tối đa 60 s. Kiểm tra ERP trả field `ota` trong heartbeat response. Version trong OTA record phải khác `FW_VERSION` hiện tại |
| `[ota] download HTTP 401` | Server không chấp nhận token cho endpoint firmware | Kiểm tra user `esp32_door` có quyền truy cập API firmware |
| `[ota] download HTTP 404` | URL firmware sai hoặc file chưa upload | Kiểm tra URL trong OTA record trên ERP |
| `[ota] verify failed` | MD5 không khớp hoặc file bị corrupt | Build lại, tính lại MD5, upload lại lên ERP |
| `[ota] X.Y.Z skipped (rollback)` | Version đó đã rollback trước đó, board bỏ qua vĩnh viễn | Sửa bug, build với version mới (ví dụ X.Y.Z+1), tạo OTA record mới |
| `[ota] in cooldown, N min left` | Lần tải trước thất bại, đang chờ 30 phút | Chờ hết cooldown, hoặc reboot board (reset cooldown RAM) |
| Firmware mới boot nhưng rollback | Firmware mới không nhận `ok:true` trong 30 phút | Kiểm tra log Serial. Có thể lỗi HTTPS, token, hoặc `DOOR_ID` sai trong firmware mới |

### PlatformIO

| Triệu chứng | Nguyên nhân | Cách sửa |
|---|---|---|
| `penv has invalid, current interpreter is 3.12` | Python environment hỏng | Xóa folder `.platformio/penv/`, restart VS Code, PlatformIO tự tạo lại |
| Build lỗi `secrets.h not found` | Chưa tạo secrets.h | Copy `secrets.example.h` thành `secrets.h` và điền thông tin |
| Build lần đầu rất lâu | Tải platform + toolchain ~1 GB | Bình thường, chờ. Lần sau build nhanh (~20 s) |

## Wokwi (simulation)

`diagram.json` + `wokwi.toml` = cùng wiring cho extension **Wokwi for VS Code** (build trước, rồi
"Wokwi: Start Simulator"). Trên wokwi.com có thể paste `diagram.json`. Trong simulator Wi-Fi
là `Wokwi-GUEST` và ERP trên LAN nhà máy không tới được → blue LED blink chậm. Chỉ dùng
simulator để kiểm tra door LEDs, test gửi report trên board thật trong Wi-Fi nhà máy.

## Phase 2 (later): mains lost / low battery

Reserved pins: GPIO0 = adapter present (10k/20k divider từ adapter 5 V, **trước** UPS) và
GPIO1 = cell voltage (100k/100k divider). Board sẽ gửi `power` / `battery_mv`. ERP bỏ qua
unknown fields nên không ảnh hưởng gì.
