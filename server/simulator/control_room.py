"""Control-room operators: accounts that see the fire-alarm dashboard and can
acknowledge / clear alarms, but cannot change devices, rules or settings.

ThingsBoard way: one customer "اتاق کنترل" (control room) owns all FAM-GW
devices and the dashboard; each operator is a user of that customer.

  python control_room.py --sync                      assign all FAM-GW devices + dashboard
  python control_room.py --add op1@fam.local --name "Ali Ahmadi"
                                                     sync, then create the operator and
                                                     print a random password once
  python control_room.py --list                      operators of the control room
  python control_room.py --remove op1@fam.local

Login: TB_USER / TB_PASS (tenant administrator), as setup_thingsboard.py.
Run --sync after adding devices (setup_thingsboard.py does it by itself).
"""
import argparse
import os
import secrets
import string
import sys

import requests

from setup_thingsboard import PROFILE, TB

CUSTOMER = "اتاق کنترل"
DASHBOARD = "پایش پنل‌های اعلام حریق — گاز استان تهران"


def all_pages(tb, path, **params):
    page = 0
    while True:
        r = tb.get(path, pageSize=200, page=page, **params)
        yield from r["data"]
        if not r.get("hasNext"):
            return
        page += 1


def customer(tb, create=True):
    c = tb.find("/api/customers", CUSTOMER)
    if not c and create:
        c = tb.post("/api/customer", {"title": CUSTOMER,
                                      "additionalInfo": {"description": "FireAlarm-Monitor control-room operators"}})
    return c


def dashboard(tb):
    return tb.find("/api/tenant/dashboards", DASHBOARD)


def sync(tb, quiet=False):
    """Give the control room every FAM-GW device and the dashboard. Returns (customer, dashboard)."""
    c = customer(tb)
    cid = c["id"]["id"]
    n = 0
    for d in all_pages(tb, "/api/tenant/devices", type=PROFILE):
        owner = (d.get("customerId") or {}).get("id")
        if owner != cid:
            if owner and owner != "13814000-1dd2-11b2-8080-808080808080":   # assigned elsewhere: leave it
                continue
            tb.post(f"/api/customer/{cid}/device/{d['id']['id']}", None)
            n += 1
    dash = dashboard(tb)
    if dash:
        full = tb.get(f"/api/dashboard/info/{dash['id']['id']}")
        if not any(x["customerId"]["id"] == cid for x in (full.get("assignedCustomers") or [])):
            tb.post(f"/api/customer/{cid}/dashboard/{dash['id']['id']}", None)
    if not quiet:
        print(f"control room: {n} device(s) newly assigned, dashboard {'assigned' if dash else 'NOT FOUND'}")
    return c, dash


def operators(tb, cid):
    return list(all_pages(tb, f"/api/customer/{cid}/users"))


def new_password(n=14):
    abc = string.ascii_letters + string.digits
    abc = "".join(ch for ch in abc if ch not in "Il1O0o")
    return "".join(secrets.choice(abc) for _ in range(n))


def add(tb, email, name):
    c, dash = sync(tb)
    cid = c["id"]["id"]
    if any(u["email"].lower() == email.lower() for u in operators(tb, cid)):
        sys.exit(f"{email} already exists (use --remove first to make it again)")
    first, _, last = (name or "").partition(" ")
    info = {"description": "control-room operator"}
    if dash:
        info.update({"defaultDashboardId": dash["id"]["id"], "defaultDashboardFullscreen": False,
                     "homeDashboardId": dash["id"]["id"], "homeDashboardHideToolbar": False})
    user = tb.post("/api/user", {"email": email, "authority": "CUSTOMER_USER",
                                 "customerId": {"id": cid, "entityType": "CUSTOMER"},
                                 "firstName": first or None, "lastName": last or None,
                                 "additionalInfo": info}, sendActivationMail="false")
    r = tb.s.get(f"{tb.url}/api/user/{user['id']['id']}/activationLink", timeout=30)
    r.raise_for_status()
    link = r.text.strip().strip('"')
    token = link.split("activateToken=", 1)[1].split("&", 1)[0]
    pw = new_password()
    r = requests.post(f"{tb.url}/api/noauth/activate", params={"sendActivationMail": "false"},
                      json={"activateToken": token, "password": pw}, timeout=30)
    if r.status_code >= 400:
        sys.exit(f"activation failed: {r.status_code} {r.text[:300]}")
    print(f"operator created: {email}")
    print(f"password (shown once, give it to the operator): {pw}")


def remove(tb, email):
    c = customer(tb, create=False)
    u = next((u for u in operators(tb, c["id"]["id"]) if u["email"].lower() == email.lower()), None) if c else None
    if not u:
        sys.exit(f"{email} is not a control-room operator")
    r = tb.s.delete(f"{tb.url}/api/user/{u['id']['id']}", timeout=30)
    r.raise_for_status()
    print(f"removed: {email}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--url", default=os.environ.get("TB_URL", "http://localhost:8080"))
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--sync", action="store_true")
    g.add_argument("--add", metavar="EMAIL")
    g.add_argument("--list", action="store_true")
    g.add_argument("--remove", metavar="EMAIL")
    ap.add_argument("--name", default="", help="operator's name, for --add")
    a = ap.parse_args()

    tb = TB(a.url)
    tb.login(os.environ.get("TB_USER", "tenant@thingsboard.org"), os.environ.get("TB_PASS", "tenant"))
    if a.sync:
        sync(tb)
    elif a.add:
        add(tb, a.add, a.name)
    elif a.list:
        c = customer(tb, create=False)
        users = operators(tb, c["id"]["id"]) if c else []
        for u in users:
            print(f"{u['email']}  {(u.get('firstName') or '')} {(u.get('lastName') or '')}".rstrip())
        print(f"{len(users)} operator(s)")
    else:
        remove(tb, a.remove)


if __name__ == "__main__":
    main()
