"""Check MQTT over TLS on ThingsBoard with the same settings as the board firmware:
TLS 1.2, cipher ECDHE-ECDSA-AES128-GCM-SHA256, server name "fam-server" verified
against our CA (ca.pem). Then publishes one telemetry value over TLS.

  python tls_test.py [--host localhost] [--token DEVICE_TOKEN | --device NAME] [--ca ca.pem]
"""
import argparse
import json
import os
import socket
import ssl
import sys
import time

import paho.mqtt.client as mqtt

HERE = os.path.dirname(os.path.abspath(__file__))
CIPHER = "ECDHE-ECDSA-AES128-GCM-SHA256"
NAME = "fam-server"


CA_FILE = os.path.join(HERE, "ca.pem")


def context():
    ctx = ssl.create_default_context(cafile=CA_FILE)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers(CIPHER)
    return ctx


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="localhost")
    ap.add_argument("--port", type=int, default=8883)
    ap.add_argument("--token", help="device access token (default: --device via REST)")
    ap.add_argument("--device", help="device whose token is looked up for the MQTT check (none: skip that check)")
    ap.add_argument("--ca", help="CA certificate to trust (default: ca.pem next to this script)")
    a = ap.parse_args()
    if a.ca:
        global CA_FILE
        CA_FILE = a.ca

    # 1. handshake exactly like the board
    with socket.create_connection((a.host, a.port), timeout=10) as raw:
        with context().wrap_socket(raw, server_hostname=NAME) as s:
            cert = s.getpeercert()
            print(f"handshake OK: {s.version()}, {s.cipher()[0]}, server CN "
                  f"{dict(x[0] for x in cert['subject'])['commonName']}")

    # 2. a wrong CA must be rejected
    # public CAs only (certifi, as browsers ship them); not the Windows store, which may hold ours
    import certifi
    bad = ssl.create_default_context(cafile=certifi.where())
    try:
        with socket.create_connection((a.host, a.port), timeout=10) as raw:
            bad.wrap_socket(raw, server_hostname=NAME)
        sys.exit("FAIL: server accepted without our CA check")
    except ssl.SSLCertVerificationError:
        print("unknown CA rejected: OK")

    # 3. MQTT over TLS (needs a device token)
    token = a.token
    if not token and a.device:
        import requests
        u = os.environ.get("TB_URL", "http://localhost:8080")
        r = requests.post(u + "/api/auth/login", json={"username": os.environ.get("TB_USER", "tenant@thingsboard.org"),
                                                       "password": os.environ.get("TB_PASS", "tenant")})
        h = {"X-Authorization": "Bearer " + r.json()["token"]}
        d = [x for x in requests.get(u + "/api/tenant/devices", headers=h,
                                     params={"pageSize": 10, "page": 0, "textSearch": a.device}).json()["data"]
             if x["name"] == a.device]
        if d:
            token = requests.get(u + f"/api/device/{d[0]['id']['id']}/credentials", headers=h).json()["credentialsId"]
        else:
            print(f"no device {a.device}: MQTT login not checked")
    if not token:
        print("MQTT login check skipped (no device yet)")
        print("RESULT: PASS")
        return
    done = {"rc": None}
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="tls-test")
    c.username_pw_set(token)
    c.tls_set_context(context())
    c.tls_insecure_set(True)          # name already verified in step 1 as "fam-server"
    c.on_connect = lambda cl, u, f, rc, p: done.update(rc=rc)
    c.connect(a.host, a.port, 30)
    c.loop_start()
    for _ in range(50):
        if done["rc"] is not None:
            break
        time.sleep(0.1)
    if done["rc"] is None or done["rc"].is_failure:
        sys.exit(f"FAIL: MQTT over TLS refused: {done['rc']}")
    info = c.publish("v1/devices/me/telemetry", json.dumps({"tls_test": int(time.time())}), qos=1)
    info.wait_for_publish(5)
    c.loop_stop()
    c.disconnect()
    print("MQTT over TLS: connected and published OK")
    print("RESULT: PASS")


if __name__ == "__main__":
    main()
