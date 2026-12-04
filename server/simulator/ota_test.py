"""End-to-end OTA test against a real ThingsBoard, without a board.

Plays the role of one FAM-GW board (device "TEH-OTA") and follows exactly the
steps of firmware/app/ota.c:
  1. upload a firmware package (title FAM-GW, CRC32) to ThingsBoard
  2. connect over MQTT as the device, subscribe, request fw_* shared attributes
  3. assign the package to the device -> ThingsBoard announces it
  4. download it in 1 KB chunks (v2/fw/request/<id>/chunk/<n>)
  5. verify size, CRC32 (both byte orders), title and vector table
  6. report fw_state DOWNLOADING ... UPDATED, like the real firmware

Usage:
  python ota_test.py                    # synthetic 50 KB image
  python ota_test.py --bin path\\to\\FAM-GW.bin --version 0.1.1
"""
import argparse
import json
import os
import struct
import sys
import threading
import time
import zlib

import paho.mqtt.client as mqtt
import requests

DEVICE = "TEH-OTA"
TITLE = "FAM-GW"
CHUNK = 1024
APP_BASE, APP_MAX = 0x08008000, 0x000F8000


def log(msg):
    print(time.strftime("%H:%M:%S"), msg, flush=True)


class TB:
    def __init__(self, url, user, pw):
        self.url = url.rstrip("/")
        self.s = requests.Session()
        r = self.s.post(self.url + "/api/auth/login", json={"username": user, "password": pw}, timeout=10)
        r.raise_for_status()
        self.s.headers["X-Authorization"] = "Bearer " + r.json()["token"]

    def get(self, path, **params):
        r = self.s.get(self.url + path, params=params, timeout=30)
        r.raise_for_status()
        return r.json()

    def post(self, path, body=None, **kw):
        r = self.s.post(self.url + path, json=body, timeout=60, **kw)
        if r.status_code >= 400:
            sys.exit(f"POST {path}: {r.status_code} {r.text[:400]}")
        return r.json() if r.text else None

    def find(self, path, name):
        page = self.get(path, pageSize=100, page=0, textSearch=name)
        return next((x for x in page["data"] if (x.get("name") or x.get("title")) == name), None)


def vectors_ok(img):
    sp, reset = struct.unpack_from("<II", img, 0)
    return (0x20000000 < sp <= 0x20020000 and sp % 4 == 0 and reset & 1
            and APP_BASE < reset < APP_BASE + APP_MAX)


def synthetic_image(size=50 * 1024):
    body = bytes((i * 7 + 3) & 0xFF for i in range(size - 8))
    return struct.pack("<II", 0x20005000, APP_BASE + 0x301) + body


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default=os.environ.get("TB_URL", "http://localhost:8080"))
    ap.add_argument("--mqtt", default="localhost")
    ap.add_argument("--bin", help="firmware image (default: synthetic)")
    ap.add_argument("--version", default=time.strftime("0.1.%H%M%S-test"))
    a = ap.parse_args()

    img = open(a.bin, "rb").read() if a.bin else synthetic_image()
    crc = zlib.crc32(img) & 0xFFFFFFFF
    log(f"image {len(img)} bytes, CRC32 0x{crc:08x}, version {a.version}, vectors ok: {vectors_ok(img)}")

    tb = TB(a.url, os.environ.get("TB_USER", "tenant@thingsboard.org"), os.environ.get("TB_PASS", "tenant"))
    prof = tb.find("/api/deviceProfiles", "FAM-GW")
    if not prof:
        sys.exit("device profile FAM-GW missing: run setup_thingsboard.py first")

    # --- test device -------------------------------------------------------
    dev = tb.find("/api/tenant/devices", DEVICE)
    if not dev:
        dev = tb.post("/api/device", {"name": DEVICE, "type": "FAM-GW", "label": "OTA test (simulated board)"})
    dev = tb.get(f"/api/device/{dev['id']['id']}")
    dev["firmwareId"] = None
    dev = tb.post("/api/device", dev)                      # start without assigned firmware
    token = tb.get(f"/api/device/{dev['id']['id']}/credentials")["credentialsId"]

    # --- firmware package ------------------------------------------------------
    pkg = tb.post("/api/otaPackage", {
        "title": TITLE, "version": a.version, "type": "FIRMWARE",
        "deviceProfileId": prof["id"], "additionalInfo": {"description": "FAM-GW OTA test"}})
    pkg = tb.post(f"/api/otaPackage/{pkg['id']['id']}", params={"checksumAlgorithm": "CRC32"},
                  files={"file": ("FAM-GW.bin", img, "application/octet-stream")})
    log(f"package uploaded: checksum from server = {pkg.get('checksum')} ({pkg.get('checksumAlgorithm')})")

    # --- the simulated board -------------------------------------------------------
    st = {"attrs": None, "chunks": {}, "states": [], "done": threading.Event()}
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=DEVICE)
    c.username_pw_set(token)

    def publish_state(state, error=None):
        v = {"fw_state": state}
        if error:
            v["fw_error"] = error
        c.publish("v1/devices/me/telemetry", json.dumps(v), qos=1)
        st["states"].append(state)
        log(f"fw_state = {state}" + (f" ({error})" if error else ""))

    def on_message(cl, ud, msg):
        if msg.topic.startswith("v2/fw/response/"):
            parts = msg.topic.split("/")
            st["chunks"][int(parts[5])] = msg.payload
            st["got"].set()
            return
        js = json.loads(msg.payload)
        attrs = js.get("shared", js)
        if "fw_title" in attrs and "fw_version" in attrs:
            st["attrs"] = attrs
            st["announced"].set()

    st["announced"] = threading.Event()
    st["got"] = threading.Event()
    c.on_message = on_message
    c.connect(a.mqtt, 1883, 60)
    c.loop_start()
    time.sleep(1)
    for t in ("v1/devices/me/attributes", "v1/devices/me/attributes/response/+", "v2/fw/response/+/chunk/+"):
        c.subscribe(t, qos=1)
    c.publish("v1/devices/me/telemetry", json.dumps({"current_fw_title": TITLE, "current_fw_version": "0.1.0"}), qos=1)
    time.sleep(1)

    # --- assign firmware: ThingsBoard pushes the fw_* attributes -------------------------
    dev["firmwareId"] = pkg["id"]
    tb.post("/api/device", dev)
    log("firmware assigned to device, waiting for the announcement ...")
    if not st["announced"].wait(30):
        c.publish("v1/devices/me/attributes/request/1",
                  json.dumps({"sharedKeys": "fw_title,fw_version,fw_size,fw_checksum,fw_checksum_algorithm"}), qos=1)
        if not st["announced"].wait(15):
            sys.exit("FAIL: no fw_* attributes received")
    at = st["attrs"]
    log(f"announced: {json.dumps(at)}")

    # --- same checks as ota.c consider_update() ---------------------------------------------
    if at["fw_title"] != TITLE:
        publish_state("FAILED", "wrong firmware title"); sys.exit(1)
    if at.get("fw_checksum_algorithm") != "CRC32":
        publish_state("FAILED", "use checksum algorithm CRC32"); sys.exit(1)
    size = int(at["fw_size"])
    announced = int(at["fw_checksum"], 16)
    publish_state("DOWNLOADING")

    # --- chunked download --------------------------------------------------------------------
    req_id, n_chunks, data, t0 = 1, (size + CHUNK - 1) // CHUNK, bytearray(), time.time()
    for n in range(n_chunks):
        for attempt in range(4):
            st["got"].clear()
            c.publish(f"v2/fw/request/{req_id}/chunk/{n}", str(CHUNK), qos=1)
            if st["got"].wait(10) and n in st["chunks"]:
                break
        else:
            publish_state("FAILED", "chunk timeout"); sys.exit(1)
        part = st["chunks"].pop(n)
        expect = min(CHUNK, size - n * CHUNK)
        if len(part) != expect:
            publish_state("FAILED", "bad chunk size"); sys.exit(1)
        data += part
    log(f"downloaded {len(data)} bytes in {n_chunks} chunks, {time.time() - t0:.1f} s")
    publish_state("DOWNLOADED")

    got = zlib.crc32(bytes(data)) & 0xFFFFFFFF
    swapped = int.from_bytes(announced.to_bytes(4, "big"), "little")
    order = "big-endian hex" if got == announced else "little-endian hex" if got == swapped else None
    log(f"CRC32 computed 0x{got:08x}, announced '{at['fw_checksum']}' -> match: {order or 'NO'}")
    if order is None:
        publish_state("FAILED", "checksum mismatch"); sys.exit(1)
    if not vectors_ok(bytes(data)):
        publish_state("FAILED", "image not linked for 0x08008000"); sys.exit(1)
    if bytes(data) != img:
        publish_state("FAILED", "content differs"); sys.exit(1)
    publish_state("VERIFIED")
    publish_state("UPDATING")
    time.sleep(1)                                       # here the real board reboots
    c.publish("v1/devices/me/telemetry",
              json.dumps({"current_fw_title": TITLE, "current_fw_version": at["fw_version"], "fw_state": "UPDATED"}), qos=1)
    st["states"].append("UPDATED")
    log("fw_state = UPDATED")
    time.sleep(2)
    c.loop_stop()

    print()
    print("RESULT: PASS")
    print(f"  states:   {' -> '.join(st['states'])}")
    print(f"  checksum: ThingsBoard sends CRC32 as {order} ('{at['fw_checksum']}' for 0x{got:08x})")


if __name__ == "__main__":
    main()
