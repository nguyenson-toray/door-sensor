"""API nhận trạng thái từ cảm biến cửa ESP32-C6 – app door_control (Frappe / ERPNext).

Đặt file này vào: apps/door_control/door_control/sensor_api.py
và thêm vào apps/door_control/door_control/api.py:

    from door_control.sensor_api import sensor_event  # noqa: F401

để board gọi được đường dẫn /api/method/door_control.api.sensor_event.

Yêu cầu (xem tài liệu hướng dẫn):
  - Doctype "Door" có thêm các trường: door_type, sensor_id, last_state, last_state_change,
    last_seen, sensor_ip, sensor_rssi, sensor_fw
  - Doctype mới "Door Sensor Log": door (Link Door), state, event_time, event_type
  - User riêng cho cảm biến, có Role "Door Sensor", đã tạo API key/secret
"""
import frappe
from frappe.utils import add_to_date, get_datetime, now_datetime

SENSOR_ROLE = "Door Sensor"
VALID_STATES = ("open", "closed", "fault")

# Giờ làm việc: mở cửa ngoài khung này sẽ gửi cảnh báo Telegram
WORK_START = "06:20"
WORK_END = "22:20"

# Không nhận được heartbeat quá số phút này → coi là mất kết nối
OFFLINE_AFTER_MIN = 3


@frappe.whitelist(methods=["POST"])
def sensor_event(door_id, state, event="change", age_ms=0, rssi=None, ip=None, fw=None):
    if SENSOR_ROLE not in frappe.get_roles():
        frappe.throw("Not permitted", frappe.PermissionError)
    if state not in VALID_STATES:
        frappe.throw(f"Invalid state: {state}")

    door = frappe.db.get_value(
        "Door",
        {"sensor_id": door_id, "door_type": "Monitor only"},
        ["name", "last_state"],
        as_dict=True,
    )
    if not door:
        frappe.throw(f"Unknown sensor: {door_id}", frappe.DoesNotExistError)

    now = now_datetime()
    # Thời điểm thật của sự kiện = lúc nhận trừ đi thời gian board đã chờ (khi gửi lại sau lỗi mạng)
    event_time = add_to_date(now, seconds=-(int(age_ms or 0) // 1000))

    values = {"last_seen": now, "sensor_ip": ip, "sensor_rssi": rssi, "sensor_fw": fw}
    changed = state != door.last_state
    if changed:
        values.update({"last_state": state, "last_state_change": event_time})
    frappe.db.set_value("Door", door.name, values, update_modified=False)

    if changed:
        frappe.get_doc(
            {
                "doctype": "Door Sensor Log",
                "door": door.name,
                "state": state,
                "event_time": event_time,
                "event_type": event,
            }
        ).insert(ignore_permissions=True)

        if state == "open" and _after_hours(event_time):
            _notify(f"Cửa {door.name} mở ngoài giờ làm việc lúc {event_time:%H:%M:%S %d/%m}")
        elif state == "fault":
            _notify(f"Cảm biến cửa {door.name} báo lỗi dây lúc {event_time:%H:%M:%S %d/%m}")

    return {"ok": True, "changed": changed}


def check_sensor_offline():
    """Chạy định kỳ (scheduler): cửa không gửi heartbeat quá OFFLINE_AFTER_MIN phút → unknown."""
    limit = add_to_date(now_datetime(), minutes=-OFFLINE_AFTER_MIN)
    doors = frappe.get_all(
        "Door",
        filters={
            "door_type": "Monitor only",
            "last_seen": ["<", limit],
            "last_state": ["!=", "unknown"],
        },
        pluck="name",
    )
    for name in doors:
        frappe.db.set_value("Door", name, "last_state", "unknown", update_modified=False)
        _notify(f"Mất kết nối cảm biến cửa {name} (không nhận tín hiệu quá {OFFLINE_AFTER_MIN} phút)")


def _after_hours(dt):
    t = get_datetime(dt).strftime("%H:%M")
    return not (WORK_START <= t <= WORK_END)


def _notify(message):
    """Gửi vào nhóm Telegram bằng hàm cảnh báo door_control đang dùng.
    Đổi dòng import dưới đây cho đúng tên hàm hiện có trong app."""
    try:
        from door_control.telegram import send_alert  # TODO: chỉnh theo hàm thực tế

        send_alert(message)
    except Exception:
        frappe.log_error(title="Door sensor alert failed", message=message)
