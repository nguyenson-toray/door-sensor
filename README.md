# Door sensor ESP32-C6 (fw 2.0.0)

Board ESP32-C6-DevKitC-1-N8 + magnetic contact + 3 LEDs. It posts the door state (open/closed) to ERP.
It shows up on /door_control as a monitor-only door card, and the Telegram alerts use it.
Server side and the contract: `customize_erpnext/network/door/sensor.py`, `network/door/README.md` section 13.

First door: **Canteen**, `door_id = production_canteen` (16/12/2026).

## Wiring

| Part | Board pin | Notes |
|---|---|---|
| Magnetic contact (2-wire, NC, ~1 m) | **GPIO2** and **GND** | internal pull-up; a 100 nF cap from GPIO2 to GND is recommended against noise |
| Green LED (door closed, Vf 3.6 V) | **GPIO18** → transistor Q1 | LED from **5 V**, see "LEDs from 5 V" below |
| Blue LED (door open, Vf 3.6 V) | **GPIO19** → transistor Q2 | |
| Red LED (ERP link, Vf 3.9 V) | **GPIO20** → transistor Q3 | |
| UPS mini 5V output | **5V** + **GND** pins (or the USB port) | the adapter feeds the board directly, the 18650 is backup only |

### LEDs from 5 V (16/12/2026: the LEDs need 3.6 / 3.6 / 3.9 V)

A GPIO only gives 3.3 V, which is below the LEDs' forward voltage, so they would stay dark or barely glow.
Each LED is therefore powered from the board's **5V** pin and switched by a small NPN transistor (S8050 / 2N2222 / BC337)
or a logic-level N-MOSFET (AO3400, 2N7002). This keeps the GPIO logic the same (HIGH = on), so the firmware does not change.

```
5V ── R_led ──►|── LED ── C (Q)            GPIO ── 1 kΩ ── B (Q)        E (Q) ── GND
```

| LED | R_led (≈5 mA from 5 V) | Brighter (≈10 mA) |
|---|---|---|
| Green 3.6 V | 270 Ω | 150 Ω |
| Blue 3.6 V | 270 Ω | 150 Ω |
| Red 3.9 V | 220 Ω | 110 Ω |

R_led = (5 − Vf − ~0.1 V transistor) / I. The 40 % PWM in `config.h` (`LED_DUTY`) still dims the LEDs.
At 5 mA, set it to 255 if they are too dim. With a MOSFET, use 100 Ω instead of 1 kΩ on the gate and add 100 kΩ from gate to GND.
Check the forward voltage with the multimeter's diode test first: if it is really ~3.0–3.2 V (3.6 V may be the
datasheet maximum), the LEDs could run straight from the GPIO with 33–47 Ω, but they would be dim and vary from one LED to the next.
The transistor is the reliable choice.

Do not use GPIO 4/5/8/9/15 (strapping pins; GPIO8 = on-board RGB LED), 12/13 (USB) or 16/17 (UART).
The magnet sits on the door leaf and the contact on the frame. NC contact: the circuit is closed while the
door is closed, so GPIO2 reads LOW = closed. A cut wire reads "open", which fails to the safe side.

## LEDs

| LED | Pattern | Meaning |
|---|---|---|
| Green | steady | door closed |
| Blue | steady | door open |
| Red | off | ERP received the last report: all good |
| Red | fast blink (5/s) | no Wi-Fi |
| Red | slow blink (1/s) | Wi-Fi OK but ERP does not answer (network / HTTPS / server): retrying every 5 s |
| Red | double blink, 2 s pause | ERP refuses: wrong token (401/403), or the sensor is not enabled in ERP |
| Red | steady | starting up |
| All three | one after another, once | power-on lamp test |

The door LEDs follow the local contact, also when the network is down. All LEDs off means no power, or the board hangs.

## Build and flash (VS Code + PlatformIO)

1. Install VS Code and the **PlatformIO IDE** extension. Open this folder (`door_sensor_esp32c6`).
2. Copy `include/secrets.example.h` to `include/secrets.h` and fill in the Wi-Fi SSID and password, `API_TOKEN` and `DOOR_ID`.
   `secrets.h` is git-ignored: never commit it or send it anywhere.
   - `API_TOKEN`: ERP > User `esp32_door@tiqn.com.vn` > Settings > API Access > **Generate Keys** (this makes the
     old secret stop working, which is intended: fw 1.0.0 printed it on Serial). Enter it as `api_key:api_secret`.
   - `DOOR_ID`: use `TEST-C6` on the bench and `production_canteen` at the door.
3. The first build downloads the pioarduino platform (~1 GB, a few minutes).
4. Plug the board into the port marked **UART**, then click PlatformIO **Upload** and **Monitor** (115200).
   If the board only shows up on the **USB** port, add `-DARDUINO_USB_CDC_ON_BOOT=1` to `build_flags` to see Serial there.

Serial shows `[door] OPEN/CLOSED`, `[wifi] connected <ip> rssi=..`, `[http] change open age=..ms -> 200`.
The token is never printed.

## Bench test (before mounting)

1. `DOOR_ID "TEST-C6"`, flash, power on: you should see the lamp test, then red steady, then red off.
   ERP adds `TEST-C6` as a **disabled** Door Sensor, so the red LED double-blinks. That is expected.
   Tick Enabled on it (and type a Location): within 60 s the red LED goes off.
2. Move the magnet: green and blue swap at once. On /door_control the TEST-C6 card follows within ~15 s.
   If closed and open are swapped, change `SENSOR_LEVEL_OPEN` in `include/config.h`.
3. Turn off the Wi-Fi or unplug the network: red blinks fast, the door LEDs keep working. Open and close the door
   a few times, then restore the network. Every change appears in the log with its real time (queued, up to 32).
4. Pull the adapter plug: the UPS keeps the board on (red stays off).
5. Set `DOOR_ID "production_canteen"`, flash, mount. Delete (or disable) the `TEST-C6` Door Sensor in ERP.

## Wokwi (simulation)

`diagram.json` + `wokwi.toml` = the same wiring for the **Wokwi for VS Code** extension (build first, then
"Wokwi: Start Simulator"). On wokwi.com you can paste `diagram.json` into the project. In the simulator Wi-Fi
is `Wokwi-GUEST` and ERP on the factory LAN cannot be reached, so the red LED blinks slowly. Use the
simulator to check the door LEDs only, and test sending on the real board inside the factory Wi-Fi.

## Behaviour

- Debounce 50 ms. Each change is queued with its time. After boot, the queued changes go out oldest first,
  each with its own `age_ms`, so ERP dates them correctly after an outage. A change leaves the queue only after
  ERP answers. When the queue is full (32), the oldest change is dropped.
- `boot` is sent once with the state read at power-on. `heartbeat` is sent every 60 s, skipped if anything was sent in the last 60 s.
  ERP shows the door offline after 5 min of silence.
- HTTPS to `erp.tiqn.com.vn:8888`, checked against ISRG Root X1 + X2 (`include/root_ca.h`), with keep-alive.
  This needs the factory DNS (`erp.tiqn.com.vn` → `10.0.1.20`).
- Wi-Fi: 2.4 GHz only (C6), no modem sleep (mains powered). If it stays down for 60 s, the board restarts Wi-Fi.
- Watchdog 60 s. If nothing is delivered for 30 min, the board reboots. A refusal from ERP (red double blink)
  does not trigger a reboot.

## Phase 2 (later): mains lost / low battery

Reserved pins: GPIO0 = adapter present (10k/20k divider from the adapter 5 V, **before** the UPS) and
GPIO1 = cell voltage (100k/100k divider). The board would send `power` / `battery_mv`. ERP ignores unknown
fields today, so this does not break anything.
