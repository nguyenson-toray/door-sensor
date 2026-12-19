# Bàn giao cho Claude Desktop (máy Windows, VS Code + PlatformIO)

Phân công (16/12/2026): **server ERP** do Claude Code trên server làm (đã xong, đang chạy). **Firmware board** do
Claude Desktop làm trên máy Windows. Thư mục này là spec + bản tham khảo fw 2.0.0. Bản tham khảo này được viết trên
server và chỉ được biên dịch thử, CHƯA chạy trên board thật (16/12: `pio run` OK, pioarduino 61.04.00 = Arduino core 4.0.0, không warning, RAM 14 %, Flash 37 %). Claude Desktop được dùng lại hoặc viết lại, miễn đúng
hợp đồng ở dưới.

## Việc cần làm

Firmware cho ESP32-C6-DevKitC-1-N8 ở cửa Canteen: đọc cảm biến từ, gửi trạng thái về ERP, điều khiển 3 LED.
Đấu nối, bảng LED, cách nạp và các bước test trên bàn: xem `README.md`. Thời gian, chân và URL nằm ở `include/config.h`.

## Hợp đồng với server (KHÔNG được đổi: server đã chạy theo nó)

```
POST https://erp.tiqn.com.vn:8888/api/method/customize_erpnext.network.door.sensor.report
Authorization: token <api_key>:<api_secret>      (user esp32_door@tiqn.com.vn, chỉ role Door Sensor)
Content-Type: application/json
{"door_id":"production_canteen","state":"open|closed","event":"boot|change|heartbeat",
 "age_ms":120,"rssi":-61,"ip":"10.0.1.80","fw":"2.0.0"}
→ 200 {"message":{"ok":true,"changed":<bool>}}
```

- `door_id`: chỉ gồm `[A-Za-z0-9._-]`, tối đa 32 ký tự. Bản test dùng `TEST-C6`; ERP tự thêm nó dưới dạng sensor **tắt**
  và trả `200 ok:false`. Khi lắp thật dùng `production_canteen`.
- `age_ms`: thời gian từ lúc cửa đổi thật tới lúc gửi. Server lấy event_time = lúc nhận − age_ms. Giá trị < 0 hoặc > 24 h
  bị coi là 0.
- Mã trả về:
  - Mọi report đã xử lý đều trả **200**, kể cả report trùng, sensor tắt hay door_id lạ (`ok:false`).
  - 401/403: sai token hoặc thiếu role.
  - 417: dữ liệu sai.
  - Server bỏ qua trường lạ ⇒ có thể gửi thêm `power`/`battery_mv` (GĐ2).
- Heartbeat ≤ 60 s. Sau 5 phút không nhận được gì, ERP coi board offline (đặt trạng thái `unknown` + gửi tin Telegram).
- Cảnh báo do ERP lo: mở/đóng ngoài giờ, cửa bị bỏ mở, offline. Board **không** cần biết giờ làm việc.

## Phần cứng đã chốt

- Cảm biến từ 2 dây **NC**, dây ~1 m: GPIO2 ↔ GND, `INPUT_PULLUP`. LOW = đóng, HIGH = mở, đứt dây = "mở".
- LED: Vf **xanh lá 3,6 V, xanh dương 3,6 V, đỏ 3,9 V**. GPIO chỉ ra 3,3 V nên không đủ ⇒ LED lấy nguồn 5 V và
  đóng/ngắt qua transistor NPN hoặc MOSFET, GPIO18/19/20 vẫn là mức cao = sáng (xem README "LEDs from 5 V").
- Nguồn: UPS mini. Adapter 5 V cấp thẳng cho board, pin 18650 chỉ dự phòng ⇒ không cần deep sleep.
- Wi-Fi: SSID/password ghi cứng trong `include/secrets.h` (không commit). C6 chỉ dùng 2,4 GHz.

## Ý nghĩa LED (user đổi màu 18/12/2026: hoán đổi đỏ ↔ xanh dương)

**Xanh lá** sáng liền = cửa đóng · **đỏ** sáng liền = cửa mở (luôn đọc từ cảm biến tại chỗ, kể cả khi mất mạng).
Đèn **xanh dương** (trạng thái board):
- tắt = ERP đã nhận báo cáo, mọi thứ ổn
- nháy nhanh = mất Wi-Fi
- nháy chậm = có Wi-Fi nhưng ERP không trả lời
- nháy đôi = ERP từ chối (sai token, hoặc sensor chưa được bật trên ERP)
- sáng liền = đang khởi động

Khi bật nguồn, 3 đèn sáng lần lượt 1 vòng: xanh lá → đỏ → xanh dương.

🔴 Chỉ đổi ĐẤU DÂY, không đổi logic firmware: GPIO19 vẫn = "cửa mở" (nay gắn LED đỏ), GPIO20 vẫn = "trạng thái" (nay gắn
LED xanh dương). Không hoán đổi số chân trong code, nếu không hai lần đổi triệt tiêu nhau. Hằng số đang đặt tên theo màu
(`PIN_LED_BLUE` = 19, `PIN_LED_RED` = 20) nên đổi sang tên theo chức năng ở lần build sau: `PIN_LED_OPEN` = 19,
`PIN_LED_STATUS` = 20, `PIN_LED_CLOSED` = 18 (chỉ đổi tên + comment, hành vi giữ nguyên).

## Đèn báo bản 2 (user 19/12/2026) — SPEC cho firmware 1.2.0, chưa build

Không đổi gì ở server / hợp đồng API. Thay phần "Ý nghĩa LED" ở trên khi 1.2.0 chạy.

| Đèn rời | Kiểu | Khi nào |
|---|---|---|
| Xanh lá GPIO18 / đỏ GPIO19 | sáng liền | cửa đóng / cửa mở (như cũ) |
| Xanh dương GPIO20 | như cũ | sáng liền = khởi động · nháy nhanh = mất Wi-Fi · nháy chậm = ERP không trả lời · nháy đôi = ERP từ chối |
| Xanh dương GPIO20 | chớp 1 lần 150 ms | MỚI: mỗi lần bắt đầu gửi 1 report (boot / change / motion / heartbeat), chỉ khi kết nối đang tốt |
| Trắng GPIO11 | nháy 2 lần/giây (250 ms sáng, 250 ms tắt) | MỚI: ít nhất 1 khe PIR đang bật có chuyển động, theo trạng thái ĐÃ LỌC ⇒ tắt sau khi yên 10 s; cả trong lẫn ngoài giờ làm |
| Xanh lá → đỏ → xanh dương | mỗi đèn 300 ms, lặp liên tục, trắng tắt | MỚI: đang tải/ghi OTA, tới khi board khởi động lại; lỗi ⇒ về hiển thị thường ngay |
| Xanh lá → đỏ → xanh dương → trắng | mỗi đèn 300 ms, 1 vòng | vừa bật nguồn / khởi động lại (thử đèn) |

**LED RGB trên board** = cùng màu, cùng nhịp với đèn rời. Chỉ hiện được 1 màu một lúc nên ưu tiên: thử đèn / OTA (đúng màu
đang chạy) > xanh dương đang sáng > trắng đang sáng > màu cửa (xanh lá / đỏ). Xanh dương hay trắng ở nhịp tắt thì hiện màu cửa.

## Lọc rung cửa (user 19/12/2026) — cùng bản firmware 1.2.0

Cửa Canteen có tay đẩy tự đóng: một lượt thường mở 1,5–6 giây, có thể dội ngắn khi khép.
- `DEBOUNCE_MS` cảm biến cửa 50 → **500** (cả mở lẫn đóng). Giờ sự kiện vẫn lấy lúc BẮT ĐẦU đổi trạng thái.
- `age_ms` tính sát lúc gửi body (sau khi đã kết nối/TLS) và tính lại ở mỗi lần gửi lại: log 19/12 có sự kiện lệch giờ, sai thứ tự.
- Hàng đợi đầy: không được bỏ trạng thái mới nhất.

## Board health (user 19/12/2026) — firmware 1.2.0, server đã nhận

Thêm vào **boot** và **heartbeat** (không thêm vào change / motion, không gửi thêm lượt nào):
```
"health":{"temp_c":47.5,"heap_free":182340,"heap_min":151200,"uptime_s":86400,"reset":"power_on","wifi_drops":3}
```
- `temp_c` nhiệt độ chip (`temperatureRead()`) · `heap_free` = `ESP.getFreeHeap()`, `heap_min` = `ESP.getMinFreeHeap()` (byte).
- `uptime_s` = `esp_timer_get_time()/1000000` (không dùng `millis()`: tràn sau 49 ngày).
- `reset` từ `esp_reset_reason()`, đọc 1 lần lúc boot: `power_on` · `brownout` · `watchdog` (INT/TASK/WDT) · `panic` ·
  `software` (gồm OTA) · `other`.
- `wifi_drops`: số lần mất Wi-Fi từ lúc boot (chỉ đếm chuyển đang kết nối → mất, không đếm từng lần thử lại).
- Không đọc được số nào thì bỏ key đó (không gửi NaN: JSON hỏng). Nới bộ đệm body JSON, kiểm không bị cắt. Không gửi % CPU.

## OTA qua HTTP (server làm xong 16/12/2026, khác spec đề xuất ở 2 điểm)

Heartbeat (chỉ heartbeat; boot/change không bao giờ có) có thể trả thêm:

```
→ 200 {"message":{"ok":true,"changed":false,
        "ota":{"version":"1.0.2",
               "url":"https://erp.tiqn.com.vn:8888/api/method/customize_erpnext.network.door.sensor.firmware?version=1.0.2",
               "size":1234567,"md5":"<32 hex>"}}}
```

Không có `ota` ⇒ không cập nhật. Server offer khi `fw` **khác** target (hạ cấp cũng được), sensor đang Enabled.

1. **URL không phải `/files/...`** — file `.bin` chứa mật khẩu Wi-Fi + API token, mà `/files/` là public, không cần
   đăng nhập. Tải bằng **GET kèm header `Authorization: token <api_key>:<api_secret>`** y như POST report
   (core 3.x: `httpUpdate.update(client, url, "", cb)` với `cb(HTTPClient *h)` gọi
   `h->addHeader("Authorization", "token " API_TOKEN)`; hoặc tự tải bằng `HTTPClient` + `Update`).
   Cùng cert ⇒ cùng `root_ca.h`.
   - 200: body = `.bin`, có `Content-Length` và `x-MD5` (HTTPUpdate tự kiểm; nếu tự viết thì `Update.setMD5(md5)`).
   - 403: sai token. 404: version không còn là target (admin vừa đổi) ⇒ bỏ qua, chờ heartbeat sau.
   - Kiểm thêm `size` ≤ dung lượng phân vùng OTA và `md5` trong JSON trùng `x-MD5`.
2. **Chống vòng lặp rollback** — nếu bản mới không chạy được, board quay về bản cũ, gửi `fw` cũ, server lại offer
   ⇒ nạp lại mỗi 60 s mãi. Firmware phải:
   - bật rollback (`esp_ota_mark_app_valid_cancel_rollback()` chỉ gọi sau report đầu tiên nhận **200 ok:true**);
   - khi phát hiện vừa rollback (hoặc tải/kiểm md5 lỗi N lần) ⇒ lưu version đó vào NVS, **bỏ qua** mọi offer cùng
     version; offer version khác thì thử lại;
   - lỗi tải/mạng: chờ ≥ 1 giờ mới thử lại cùng version (không thử mỗi heartbeat).
3. Trong lúc tải: giữ watchdog, không chặn đọc cảm biến quá lâu; sau khi nạp xong gửi report trạng thái hiện tại
   ngay khi boot (event `boot`, `fw` mới).
4. `FW_VERSION` dạng `x.y.z`; admin nhập đúng chuỗi đó ở Door Settings → tab Firmware (OTA).

Quy trình admin: build → Desk **Door Settings** → tab **Firmware (OTA)** → Firmware File: upload `.pio/build/<env>/firmware.bin`, tick
**Private** (Save chặn file Public) → Target Firmware Version = `FW_VERSION` → Save. Xoá target = tắt OTA.

## Buzzer: field `alarm` (server làm xong 17/12/2026)

Mọi **heartbeat** và **change** của sensor đang Enabled trả thêm `"alarm": true|false` (cùng một hàm tính); boot và
sensor tắt thì không có. Khi buzzer đang kêu, board gửi heartbeat mỗi 10 s để nhận lệnh mute sớm: server không chặn /
không giới hạn tần suất, `last_seen` và `ota` vẫn như thường. Server đã làm 17/12/2026.

```
→ 200 {"message":{"ok":true,"changed":false,"alarm":true[,"ota":{...}]}}
```

- `true` = ngoài giờ làm (giờ ở Door Settings; **Chủ nhật + ngày lễ cả ngày**, theo Holiday List, trừ khi hôm đó có
  nhân viên chấm công = tăng ca ⇒ tính như ngày thường). Thứ 7 là ngày làm.
- Board giữ giá trị alarm của heartbeat gần nhất; kêu khi cửa mở và alarm = true; tắt khi cửa đóng hoặc alarm = false.
- Không có field `alarm` (server cũ / heartbeat lỗi): giữ giá trị cũ hay tắt là lựa chọn firmware — đề xuất: mất server
  > 5 phút thì tắt (không kêu mãi vì một giá trị cũ).
- Người dùng tắt được buzzer của 1 board / tất cả từ `/door_control` (30 phút … tới đầu giờ làm; chỉ ngoài giờ làm và khi
  Door Settings bật Allow Muting Buzzers): server trả `alarm: false` trong thời gian đó. Board không cần làm gì thêm.

## Firmware 1.0.0 (bản phát hành đầu tiên, đánh số lại 17/12/2026): 1 firmware cho mọi board — MAC + bảng chân chuẩn + PIR (server làm xong 17/12/2026)

### Bảng chân CHUẨN (mọi board giống nhau; ERP không cấu hình chân, chỉ bật/tắt khe PIR)

| GPIO | Chức năng | Ghi chú |
|---|---|---|
| 2 | Cảm biến từ cửa | như hiện tại, `INPUT_PULLUP` |
| 18 / 19 / 20 | LED xanh lá (đóng) / **đỏ** (mở) / **xanh dương** (trạng thái) | màu đổi 18/12/2026, chức năng chân giữ nguyên; qua transistor 5 V |
| 10 | Buzzer MH-FMD | xem dưới |
| 21 / 22 / 23 | PIR khe 1 / 2 / 3 (ngõ ALARM) | xem dưới |
| 0 / 1 | Để dành GĐ2: áp pin 18650 (ADC, cầu chia) / mất điện lưới | không dùng lúc này |
| 11 | LED **trắng** (chuyển động PIR) | từ firmware 1.2.0, mức cao = sáng |
| 8 | LED RGB có sẵn trên board (WS2812) | từ firmware 1.2.0: cùng màu với đèn rời; chân strapping, chỉ ghi sau khi đã boot, không nối gì thêm |
| 3 / 6 / 7 | Để dành (cửa thứ 2, cảm biến khác) | không dùng lúc này |
| 4 5 9 15 · 12 13 · 16 17 | KHÔNG dùng | strapping / BOOT · USB · UART0 |

Server giữ cùng bảng (`sensor.BOARD_PINS`, `sensor.PIR_GPIO`). Đổi bảng = sửa cả hai.

Board thật: **MuseLab nanoESP32-C6** (ESP32-C6-WROOM-1; https://github.com/wuxx/nanoESP32-C6). Header trên
`5V 13 12 11 10 8 1 0 7 6 5 4 RST 3V3 GND`, header dưới `5V GND 9 18 19 20 21 22 23 15 RX TX 3 2 GND` ⇒ mọi chân của
bảng chuẩn đều ra header. Trên board: LED RGB WS2812 (thường GPIO8), BOOT = GPIO9, RX/TX = GPIO17/16 → CH343,
USB-C "ESP32C6" = USB gốc GPIO12/13. Chỉ 1 chân 3V3. Flash N4 (4 MB) hay N8 (8 MB): kiểm khớp partitions.

### Buzzer MH-FMD (active, 3 chân VCC / GND / I/O, kích mức THẤP, có sẵn transistor PNP trên module)
- I/O → GPIO10 trực tiếp. 🔴 VCC module lấy **3V3** của board, KHÔNG lấy 5 V (PNP cấp 5 V thì GPIO mức cao 3,3 V
  không tắt được ⇒ kêu liên tục).
- `#define BUZZER_ON_LEVEL LOW`; `digitalWrite(PIN_BUZZER, HIGH)` TRƯỚC `pinMode(OUTPUT)` để không kêu lúc khởi
  động / sau OTA. Lúc reset GPIO thả nổi có thể "bíp" rất ngắn: chấp nhận, hoặc 10 kΩ kéo I/O lên 3V3.

### PIR Hikvision DS-PDP18-EG2 (manual: network/door/UD13284B-E_…pdf)
- Nguồn 12 V riêng (user tự lắp), GND chung với board.
- Jumper EOL = không điện trở ⇒ ALARM là tiếp điểm khô; hầu hết thường đóng (NC), hở khi có chuyển động. Đo lại
  bằng đồng hồ khi lắp; nếu NO thì đảo mức trong firmware (`PIR_LEVEL_MOTION`). Bỏ qua TAMPER (user 17/12).
- Đấu: GPIO ↔ 1 kΩ nối tiếp ↔ tiếp điểm ALARM ↔ GND; pull-up ngoài 10 kΩ lên 3V3 + tụ 100 nF xuống GND sát board
  (dây dài, chống nhiễu). NC: yên = LOW, chuyển động = HIGH (đứt dây = "chuyển động", an toàn).
- Chỉ đọc khe server trả trong `pirs`; khe khác để INPUT, không đọc (khe trống có pull-up luôn đọc HIGH).
- Lọc trạng thái mỗi khe (user 17/12, chống báo on/off liên tục):
  - yên → chuyển động: chân giữ mức chuyển động ≥ 200 ms (chống dội) ⇒ chuyển động NGAY.
  - chuyển động → yên: chân giữ mức yên liên tục **≥ 10 s** (`PIR_OFF_DELAY_MS`) ⇒ mới tính là yên. Người đi lại
    làm PIR nháy liên tục thì vẫn là 1 lần "chuyển động" dài.
- Gửi khi trạng thái ĐÃ LỌC đổi: yên → chuyển động = event `motion`; chuyển động → yên = 1 heartbeat (có `pir`).
  Giữa 2 lần gửi do PIR cách nhau ≥ 5 s (`PIR_MIN_GAP_MS`); trong lúc chờ thì chỉ gửi trạng thái MỚI NHẤT khi hết
  5 s (không xếp hàng từng lần). Server tự giới hạn sự kiện ≤ 1 / khe / 50 s và Telegram 1 tin / đợt ⇒ board
  không cần giới hạn 1 lần / phút nữa (bỏ, để trang luôn đúng).

### Định danh bằng MAC (bỏ DOOR_ID khỏi firmware)
- Mọi report gửi `"mac": WiFi.macAddress()` ("AA:BB:CC:DD:EE:FF"). Không cần `door_id` nữa.
- Chuyển tiếp: bản MAC đầu tiên trên board Canteen nên gửi CẢ `door_id` cũ (nếu còn trong NVS / define) lẫn `mac`
  ⇒ server gắn MAC vào bản ghi `production_canteen` (giữ lịch sử). Board mới chỉ gửi `mac`: ERP tự thêm Door
  Sensor TẮT tên `c6-ddeeff`, admin nhập Location + bật. Wi-Fi + token chung cho mọi board (secrets.h).
- Response có `"door_id"` (tên Door Sensor hiện tại): in ra Serial cho dễ đối chiếu.

### Hợp đồng bổ sung (chỉ THÊM)
```
→ {"mac":"AA:BB:CC:DD:EE:FF","state":"closed","event":"motion","pir_slot":1,"age_ms":0,...}
← {"message":{"ok":true,"changed":false,"door_id":"production_canteen","alarm":true}}

→ {"mac":...,"state":"closed","event":"heartbeat","pir":{"1":false,"3":true},...}     ("pir" BẮT BUỘC)
← {"message":{"ok":true,"changed":false,"door_id":"production_canteen","alarm":true,
              "pirs":[1,3],"pir_buzzer":true[,"ota":{...}]}}
```
- 🔴 `pir` BẮT BUỘC trong MỌI heartbeat (user 17/12), gồm mọi khe đang bật (theo `pirs` gần nhất): trạng thái
  ĐÃ LỌC ở trên (true = chuyển động, false = yên) — KHÔNG kéo dài 30 s (30 s chỉ dùng cho buzzer).
  Chưa nhận `pirs` lần nào / `pirs` rỗng ⇒ gửi `"pir":{}`.
- 🔴 Khe chuyển chuyển động → yên (sau 10 s lọc): gửi 1 heartbeat ngay (không chờ chu kỳ 60 s). /door_control
  đổi sang Idle khi server nhận "false" (trang tự làm mới 15 s).
- `pirs` (boot + heartbeat): khe đang bật; `[]` = không đọc PIR nào. Đổi so với cấu hình đang chạy ⇒ cấu hình lại.
- `pir_buzzer`: có kêu khi có chuyển động hay không (Door Settings).
- Board kêu khi `alarm` = true VÀ (cửa mở HOẶC (`pir_buzzer` VÀ có chuyển động trong 30 s gần nhất)).
  Đang kêu ⇒ heartbeat 10 s như với cửa mở. Mute trên /door_control trả `alarm` false cho cả hai.
- Chuyển động trong giờ làm: server chỉ cập nhật "lần cuối", không báo; ngoài giờ: Telegram 1 tin / đợt.

## Bảo mật

- Không in token ra Serial (fw 1.0.0 từng in).
- Trước khi lắp: bấm **Generate Keys** lại cho `esp32_door@` rồi nạp secret mới.
- Không đưa `secrets.h` vào git hay vào chat.
- HTTPS phải kiểm cert, không dùng `setInsecure`: tin ISRG Root X1 + X2 (`include/root_ca.h`). Chuỗi chứng chỉ hiện
  tại là YE1 → Root YE → X2 → X1.

## Kiểm tra phía ERP khi test

- Trang `/door_control`: thẻ "Canteen" (hoặc TEST-C6 sau khi tick Enabled) hiện Door open/closed và giờ đổi trạng thái.
- Door Sensor (Desk): Last Seen, RSSI, Firmware. Door Sensor Event: mỗi lần đổi trạng thái là 1 dòng.
- Lỗi phía server: Error Log, tiêu đề "Door Sensor".
