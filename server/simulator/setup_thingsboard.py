"""Prepare a local ThingsBoard for the FireAlarm-Monitor demo.

Creates (or updates):
  * device profile "FAM-GW" with the fire-panel alarm rules
  * gateway device "FAM-Simulator" used by simulator.py
  * dashboard from dashboard.json (if the file exists)

  * with --device CODE: a device for a real board (e.g. TEH-001), and prints
    the access token to enter on the board's web page

Usage:  python setup_thingsboard.py [--url http://localhost:8080] [--device TEH-001]
Login defaults to the ThingsBoard demo tenant; override with TB_USER / TB_PASS env vars.
"""
import argparse, json, os, sys, time, uuid
from pathlib import Path
import requests

HERE = Path(__file__).resolve().parent
TOKEN_FILE = HERE / ".gateway_token"
PROFILE = "FAM-GW"
GATEWAY = "FAM-Simulator"


def numeric(key, value, op="EQUAL", ktype="TIME_SERIES"):
    return {"key": {"type": ktype, "key": key}, "valueType": "NUMERIC", "value": None,
            "predicate": {"type": "NUMERIC", "operation": op,
                          "value": {"defaultValue": value, "userValue": None, "dynamicValue": None}}}


def boolean(key, value, ktype="ATTRIBUTE"):
    return {"key": {"type": ktype, "key": key}, "valueType": "BOOLEAN", "value": None,
            "predicate": {"type": "BOOLEAN", "operation": "EQUAL",
                          "value": {"defaultValue": value, "userValue": None, "dynamicValue": None}}}


def string(key, value, op="EQUAL", ktype="TIME_SERIES"):
    return {"key": {"type": ktype, "key": key}, "valueType": "STRING", "value": None,
            "predicate": {"type": "STRING", "operation": op, "ignoreCase": False,
                          "value": {"defaultValue": value, "userValue": None, "dynamicValue": None}}}


def rule(*conds):
    return {"condition": {"condition": list(conds), "spec": {"type": "SIMPLE"}},
            "schedule": None, "alarmDetails": None, "dashboardId": None}


def alarm(alarm_type, severity, create, clear):
    return {"id": str(uuid.uuid5(uuid.NAMESPACE_URL, "fam/" + alarm_type)), "alarmType": alarm_type,
            "createRules": {severity: rule(create)}, "clearRule": rule(clear),
            "propagate": False, "propagateToOwner": False, "propagateToTenant": False,
            "propagateRelationTypes": None}


# Alarm rules: (type shown to operators, severity, create condition, clear condition)
ALARMS = [
    alarm("آتش‌سوزی", "CRITICAL", numeric("fire", 1), numeric("fire", 0)),
    alarm("قطع ارتباط", "MAJOR", boolean("active", False), boolean("active", True)),
    alarm("خرابی پنل", "MAJOR", numeric("fault", 1), numeric("fault", 0)),
    alarm("قطع برق AC", "MINOR", numeric("ac_fail", 1), numeric("ac_fail", 0)),
    alarm("ضعف باتری", "MINOR", numeric("battery_low", 1), numeric("battery_low", 0)),
    alarm("ولتاژ پایین تغذیه", "MINOR", numeric("v24", 22, "LESS"), numeric("v24", 23, "GREATER_OR_EQUAL")),
    alarm("باز شدن جعبه برد", "WARNING", numeric("tamper", 1), numeric("tamper", 0)),
    alarm("به‌روزرسانی فریمور ناموفق", "WARNING", string("fw_state", "FAILED"),
          string("fw_state", "FAILED", "NOT_EQUAL")),
]


class TB:
    def __init__(self, url):
        self.url = url.rstrip("/")
        self.s = requests.Session()

    def login(self, user, pw, wait=600):
        t0 = time.time()
        while True:
            try:
                r = self.s.post(f"{self.url}/api/auth/login", json={"username": user, "password": pw}, timeout=10)
                if r.status_code == 200:
                    self.s.headers["X-Authorization"] = "Bearer " + r.json()["token"]
                    return
                if r.status_code == 401:
                    sys.exit("Login failed: check TB_USER / TB_PASS")
            except requests.RequestException:
                pass
            if time.time() - t0 > wait:
                sys.exit(f"ThingsBoard not reachable at {self.url}")
            print("  waiting for ThingsBoard to start ...")
            time.sleep(10)

    def get(self, path, **params):
        r = self.s.get(self.url + path, params=params, timeout=30); r.raise_for_status(); return r.json()

    def post(self, path, body, **params):
        r = self.s.post(self.url + path, json=body, params=params, timeout=30)
        if r.status_code >= 400:
            sys.exit(f"POST {path} failed: {r.status_code} {r.text[:500]}")
        return r.json() if r.text else None

    def find(self, path, name):
        page = self.get(path, pageSize=100, page=0, textSearch=name)
        return next((x for x in page["data"] if (x.get("name") or x.get("title")) == name), None)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default=os.environ.get("TB_URL", "http://localhost:8080"))
    ap.add_argument("--device", action="append", default=[], metavar="CODE",
                    help="also create a device for a real board (e.g. TEH-001) and print its token")
    a = ap.parse_args()
    tb = TB(a.url)
    print("1/4 Logging in ...")
    tb.login(os.environ.get("TB_USER", "tenant@thingsboard.org"), os.environ.get("TB_PASS", "tenant"))

    print(f"2/4 Device profile {PROFILE} with {len(ALARMS)} alarm rules ...")
    prof = tb.find("/api/deviceProfiles", PROFILE) or {
        "name": PROFILE, "type": "DEFAULT", "transportType": "DEFAULT", "provisionType": "DISABLED",
        "description": "FireAlarm-Monitor building gateway (FAM-GW)"}
    if "id" in prof:
        prof = tb.get(f"/api/deviceProfile/{prof['id']['id']}")
    prof["profileData"] = {"configuration": {"type": "DEFAULT"},
                           "transportConfiguration": {"type": "DEFAULT"},
                           "provisionConfiguration": {"type": "DISABLED", "provisionDeviceSecret": None},
                           "alarms": ALARMS}
    prof = tb.post("/api/deviceProfile", prof)

    print(f"3/4 Gateway device {GATEWAY} ...")
    gw = tb.find("/api/tenant/devices", GATEWAY)
    if not gw:
        gw = tb.post("/api/device", {"name": GATEWAY, "type": "default", "label": "Simulator of 100 buildings",
                                     "additionalInfo": {"gateway": True, "description": "FAM demo simulator"}})
    cred = tb.get(f"/api/device/{gw['id']['id']}/credentials")
    TOKEN_FILE.write_text(cred["credentialsId"], encoding="utf-8")
    print(f"     access token saved to {TOKEN_FILE.name}")

    dash_file = HERE / "dashboard.json"
    if dash_file.exists():
        print("4/4 Dashboard ...")
        dash = json.loads(dash_file.read_text(encoding="utf-8"))
        old = tb.find("/api/tenant/dashboards", dash["title"])
        if old:
            dash["id"] = old["id"]
            dash["version"] = tb.get(f"/api/dashboard/{old['id']['id']}").get("version")
        d = tb.post("/api/dashboard", dash)
        print(f"     {a.url}/dashboards/{d['id']['id']}")
    else:
        print("4/4 dashboard.json not found - skipped")

    for code in a.device:
        dev = tb.find("/api/tenant/devices", code)
        if not dev:
            dev = tb.post("/api/device", {"name": code, "type": PROFILE, "deviceProfileId": prof["id"],
                                          "label": "Real FAM-GW board"})
            # placeholder building data so the board shows in the table and on the map
            tb.post(f"/api/plugins/telemetry/DEVICE/{dev['id']['id']}/attributes/SERVER_SCOPE",
                    {"name_fa": f"ساختمان آزمایشی {code}", "county": "تهران",
                     "latitude": 35.7000, "longitude": 51.4000, "panel_brand": "-", "zones": 0})
        cred = tb.get(f"/api/device/{dev['id']['id']}/credentials")
        print(f"Device {code}: access token = {cred['credentialsId']}")

    # control-room operators (control_room.py) see only devices given to their customer
    import control_room
    if control_room.customer(tb, create=False):
        control_room.sync(tb)
    print("Done.")


if __name__ == "__main__":
    main()
