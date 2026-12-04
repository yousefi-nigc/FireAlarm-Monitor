"""Company settings of one server (server/site.json, see server/site.example.json).

Each subsidiary has its own server; the company name and map centre come
from here instead of being written into the dashboard. FAM_SITE may point to
another file. Missing file or keys: the example values (Tehran gas company).
"""
import json
import os
import pathlib

HERE = pathlib.Path(__file__).resolve().parent
DASH_PREFIX = "پایش پنل‌های اعلام حریق"          # dashboards are found by this, whatever the company
CONTROL_ROOM = "اتاق کنترل"

DEFAULTS = {
    "company_fa": "شرکت گاز استان تهران",
    "code_prefix": "TEH",
    "map_center_lat": 35.70,
    "map_center_lon": 51.40,
    "map_zoom": 9,
}


def path():
    return pathlib.Path(os.environ.get("FAM_SITE") or HERE.parent / "site.json")


def load():
    cfg = dict(DEFAULTS)
    p = path()
    if p.exists():
        data = json.loads(p.read_text(encoding="utf-8-sig"))     # Notepad may add a BOM
        cfg.update({k: v for k, v in data.items() if not k.startswith("_")})
    return cfg


def dashboard_title(cfg):
    return f"{DASH_PREFIX} — {cfg['company_fa']}"


def find_dashboard(tb):
    """The FAM dashboard of this server, whatever company name is in its title."""
    page = tb.get("/api/tenant/dashboards", pageSize=100, page=0, textSearch=DASH_PREFIX)
    return next((d for d in page["data"] if (d.get("title") or "").startswith(DASH_PREFIX)), None)
