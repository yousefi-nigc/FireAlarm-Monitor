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

import site_config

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


SOUND_FQN = "fam_alarm_sound"          # used in dashboard.json as "tenant.fam_alarm_sound"
SOUND_HTML = ('<div class="fam-snd off ok"><div class="fam-snd-icon"><svg viewBox="0 0 24 24" width="24" height="24" fill="currentColor"><path d="M3 9v6h4l5 5V4L7 9H3zm13.5 3A4.5 4.5 0 0 0 14 8v8a4.47 4.47 0 0 0 2.5-4zM14 3.23v2.06a7 7 0 0 1 0 13.42v2.06A9 9 0 0 0 14 3.23z"/></svg></div>'
              '<div class="fam-snd-state"></div><div class="fam-snd-count"></div></div>')
SOUND_CSS = """
.fam-snd { height: 100%; box-sizing: border-box; padding: 6px 10px; cursor: pointer; user-select: none;
           display: flex; flex-direction: column; justify-content: center; align-items: center;
           text-align: center; font-family: Tahoma, sans-serif; direction: rtl; border-radius: 4px; }
.fam-snd-icon { font-size: 22px; line-height: 1; }
.fam-snd-state { font-size: 13px; font-weight: bold; margin-top: 4px; }
.fam-snd-count { font-size: 12px; margin-top: 2px; }
.fam-snd.on.ok { background: #e8f5e9; color: #1b5e20; }
.fam-snd.off.ok { background: #fff3e0; color: #e65100; }
.fam-snd.major { background: #ffe0b2; color: #bf360c; }
.fam-snd.crit { background: #c62828; color: #fff; }
.fam-snd.off.crit, .fam-snd.off.major { animation: fam-blink 1s steps(2) infinite; }
@keyframes fam-blink { 50% { background: #fff; color: #c62828; } }
"""


ACTIONS_DIR = HERE / "dashboard_actions"
ADMIN_ONLY = "return widgetContext.currentUser && widgetContext.currentUser.authority === 'TENANT_ADMIN';"


def _action(aid, name, icon, js, html=None):
    a = {"id": aid, "name": name, "icon": icon, "type": "customPretty" if html else "custom",
         "customFunction": (ACTIONS_DIR / js).read_text(encoding="utf-8"),
         "useShowWidgetActionFunction": True, "showWidgetActionFunction": ADMIN_ONLY}
    if html:
        a.update({"customHtml": (ACTIONS_DIR / html).read_text(encoding="utf-8"),
                  "customCss": (ACTIONS_DIR / "building.css").read_text(encoding="utf-8"),
                  "customResources": []})
    return a


def apply_site(dash, site):
    """Company name and map centre from site.json; building add/edit/delete dialogs (admin only)."""
    company = site["company_fa"]
    dash["title"] = site_config.dashboard_title(site)
    for w in dash["configuration"]["widgets"].values():
        c = w["config"]
        if "maps" in w.get("typeFullFqn", ""):
            c["title"] = f"نقشه ساختمان‌های {company}"
            c["settings"]["defaultCenterPosition"] = [site["map_center_lat"], site["map_center_lon"]]
            c["settings"]["defaultZoomLevel"] = site["map_zoom"]
            c["actions"] = {}                                  # template leftovers pointed to missing states
        if w.get("typeFullFqn") == "system.cards.entities_table":
            add = _action("5c1f0a6e-1b7e-4c55-9a51-6a1f2e3b4c01", "افزودن ساختمان", "add",
                          "add_building.js", "add_building.html")
            add["customHtml"] = add["customHtml"].replace("__PREFIX__", site["code_prefix"])
            c["actions"] = {
                "headerButton": [add],
                "actionCellButton": [
                    _action("5c1f0a6e-1b7e-4c55-9a51-6a1f2e3b4c02", "ویرایش ساختمان", "edit",
                            "edit_building.js", "edit_building.html"),
                    _action("5c1f0a6e-1b7e-4c55-9a51-6a1f2e3b4c03", "حذف ساختمان", "delete", "delete_building.js"),
                ],
            }


def sound_widget(tb):
    """Widget type that sounds a siren while a fire alarm is not acknowledged (widget_alarm_sound.js)."""
    descriptor = {
        "type": "static", "sizeX": 4, "sizeY": 2, "resources": [],
        "templateHtml": SOUND_HTML, "templateCss": SOUND_CSS,
        "controllerScript": (HERE / "widget_alarm_sound.js").read_text(encoding="utf-8"),
        "settingsSchema": "", "dataKeySettingsSchema": "",
        "defaultConfig": json.dumps({"datasources": [], "showTitle": False, "title": "صدای آلارم",
                                     "backgroundColor": "#ffffff", "padding": "0px", "settings": {}}),
    }
    found = tb.get("/api/widgetTypes", pageSize=100, page=0, textSearch="FAM alarm sound", tenantOnly="true")
    old = next((x for x in found["data"] if x.get("fqn") == SOUND_FQN), None)
    body = {"fqn": SOUND_FQN, "name": "FAM alarm sound", "descriptor": descriptor,
            "description": "Siren while a fire alarm is not acknowledged; beep for faults."}
    if old:
        body["id"] = old["id"]
        body["version"] = tb.get(f"/api/widgetType/{old['id']['id']}").get("version")
    tb.post("/api/widgetType", body)
    print("     alarm sound widget ready")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default=os.environ.get("TB_URL", "http://localhost:8080"))
    ap.add_argument("--device", action="append", default=[], metavar="CODE",
                    help="also create a device for a real board (e.g. TEH-001) and print its token")
    ap.add_argument("--no-simulator", action="store_true",
                    help="do not create the FAM-Simulator gateway (company servers)")
    a = ap.parse_args()
    tb = TB(a.url)
    site = site_config.load()
    print(f"     company: {site['company_fa']}  (settings: {site_config.path()})")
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

    if a.no_simulator:
        print(f"3/4 Gateway device {GATEWAY}: skipped (--no-simulator)")
    else:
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
        sound_widget(tb)
        dash = json.loads(dash_file.read_text(encoding="utf-8"))
        apply_site(dash, site)
        old = site_config.find_dashboard(tb)        # found by its prefix, whatever the company name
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
                    {"name_fa": f"ساختمان {code}", "county": "-",
                     "latitude": site["map_center_lat"], "longitude": site["map_center_lon"],
                     "panel_brand": "-", "zones": 0})
        cred = tb.get(f"/api/device/{dev['id']['id']}/credentials")
        print(f"Device {code}: access token = {cred['credentialsId']}")

    # control-room operators (control_room.py) see only devices given to their customer
    import control_room
    if control_room.customer(tb, create=False):
        control_room.sync(tb)
    print("Done.")


if __name__ == "__main__":
    main()
