"""Simulate FAM-GW boards in 100 buildings and send their data to ThingsBoard.

The simulator connects as ONE ThingsBoard gateway and speaks for every building
(ThingsBoard Gateway MQTT API). A real board sends the same telemetry keys to its own
device topic v1/devices/me/telemetry (see docs/04-message-format.md).

Usage:
  python simulator.py              random events + scripted demo scenario
  python simulator.py --calm       heartbeats only, no random events
  python simulator.py --speed 5    random events 5x more often
"""
import argparse, csv, json, random, sys, time
from pathlib import Path
import paho.mqtt.client as mqtt

HERE = Path(__file__).resolve().parent
HEARTBEAT_S = 30        # same as the real board
TICK_S = 2
FW_VERSION = "0.1.0"          # what the simulated boards report as current firmware

# Random event probabilities per building per tick (at --speed 1)
P_START = {"fault": 1/40000, "ac_fail": 1/30000, "battery_low": 1/60000, "tamper": 1/90000,
           "fire": 1/400000, "offline": 1/50000}
P_CLEAR = {"fault": 1/600, "ac_fail": 1/480, "battery_low": 1/1200, "tamper": 1/240, "fire": 1/300}
OFFLINE_S = (240, 420)   # longer than the 120 s inactivity timeout, so the alarm shows

# Scripted demo so something visible happens in the first minutes:
# (seconds after start, building, key, value)
SCENARIO = [
    (40, "TEH-007", "fault", 1),
    (70, "TEH-052", "ac_fail", 1),
    (90, "TEH-018", "fire", 1),
    (100, "TEH-018", "in5", 1),
    (110, "TEH-081", "offline", 1),
    (150, "TEH-033", "battery_low", 1),
    (170, "TEH-033", "v24", 21.2),
    (200, "TEH-018", "fire", 0),
    (200, "TEH-018", "in5", 0),
    (240, "TEH-007", "fault", 0),
    (260, "TEH-052", "ac_fail", 0),
]


def log(msg):
    print(time.strftime("%H:%M:%S"), msg, flush=True)


class Building:
    def __init__(self, row):
        self.code = row["code"]
        self.attrs = {"name_fa": row["name_fa"], "county": row["county"],
                      "latitude": float(row["latitude"]), "longitude": float(row["longitude"]),
                      "panel_brand": row["panel_brand"], "zones": int(row["zones"]),
                      "fw_version": FW_VERSION}
        self.state = {"fire": 0, "fault": 0, "ac_fail": 0, "battery_low": 0, "tamper": 0,
                      "in5": 0, "in6": 0, "in7": 0, "in8": 0, "v24": 27.2}
        self.offline_until = 0
        self.disconnected = False
        self.v24_override = None

    @property
    def online(self):
        return time.time() >= self.offline_until

    def snapshot(self):
        s = dict(self.state)
        base = self.v24_override if self.v24_override is not None else (24.6 if s["ac_fail"] else 27.2)
        s["v24"] = round(base + random.uniform(-0.15, 0.15), 2)
        s["rssi"] = random.randint(-75, -55)  # placeholder for future 4G link quality
        return s


class Sim:
    def __init__(self, host, port, token, speed, calm):
        self.speed, self.calm = speed, calm
        with open(HERE / "buildings.csv", encoding="utf-8-sig") as f:
            self.b = {r["code"]: Building(r) for r in csv.DictReader(f)}
        self.c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="fam-simulator")
        self.c.username_pw_set(token)
        self.c.on_connect = lambda c, u, f, rc, p: log(f"MQTT connected (rc={rc})")
        self.c.on_disconnect = lambda c, u, f, rc, p: log(f"MQTT disconnected (rc={rc})")
        self.c.connect(host, port, keepalive=60)
        self.c.loop_start()

    def pub(self, topic, payload):
        self.c.publish(topic, json.dumps(payload, ensure_ascii=False), qos=1)

    def send(self, bs):
        ts = int(time.time() * 1000)
        data = {b.code: [{"ts": ts, "values": b.snapshot()}] for b in bs if b.online}
        if data:
            self.pub("v1/gateway/telemetry", data)

    def announce(self):
        for b in self.b.values():
            self.pub("v1/gateway/connect", {"device": b.code, "type": "FAM-GW"})
        time.sleep(1)
        self.pub("v1/gateway/attributes", {b.code: b.attrs for b in self.b.values()})
        ts = int(time.time() * 1000)
        self.pub("v1/gateway/telemetry", {b.code: [{"ts": ts, "values": {
            "current_fw_title": "FAM-GW", "current_fw_version": FW_VERSION}}] for b in self.b.values()})
        log(f"announced {len(self.b)} buildings")

    def set(self, b, key, value):
        if key == "offline":
            # Tell ThingsBoard the building's session is gone; it then turns "inactive"
            # after the inactivity timeout, exactly as a board that lost its network.
            b.offline_until = time.time() + random.randint(*OFFLINE_S)
            b.disconnected = True
            self.pub("v1/gateway/disconnect", {"device": b.code})
            log(f"{b.code} {b.attrs['name_fa']}: link lost (offline)")
            return
        if key == "v24":
            b.v24_override = value
        else:
            if b.state.get(key) == value:
                return
            b.state[key] = value
            if key == "fire" and value == 0:
                b.state["in5"] = 0
        log(f"{b.code} {b.attrs['name_fa']}: {key} = {value}")
        self.send([b])  # event-driven, like the real board

    def reconnect_returning(self):
        for b in self.b.values():
            if b.disconnected and b.online:
                b.disconnected = False
                self.pub("v1/gateway/connect", {"device": b.code, "type": "FAM-GW"})
                log(f"{b.code} {b.attrs['name_fa']}: link restored")
                self.send([b])

    def random_events(self):
        scripted = {code for _, code, _, _ in SCENARIO}
        for b in self.b.values():
            if not b.online or b.code in scripted:
                continue
            for k, p in P_START.items():
                cur = 0 if k == "offline" else b.state[k]
                if cur == 0 and random.random() < p * self.speed * TICK_S:
                    self.set(b, k, 1)
            for k, p in P_CLEAR.items():
                if b.state[k] == 1 and random.random() < p * TICK_S:
                    self.set(b, k, 0)

    def run(self):
        self.announce()
        self.send(self.b.values())
        t0, last_hb, script = time.time(), time.time(), list(SCENARIO)
        while True:
            time.sleep(TICK_S)
            now = time.time()
            while script and now - t0 >= script[0][0]:
                _, code, key, val = script.pop(0)
                self.set(self.b[code], key, val)
            self.reconnect_returning()
            if not self.calm:
                self.random_events()
            if now - last_hb >= HEARTBEAT_S:
                self.send(self.b.values())
                last_hb = now
                off = [b.code for b in self.b.values() if not b.online]
                log(f"heartbeat sent ({len(self.b) - len(off)} online{', offline: ' + ' '.join(off) if off else ''})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="localhost")
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--speed", type=float, default=1.0)
    ap.add_argument("--calm", action="store_true")
    a = ap.parse_args()
    tok = HERE / ".gateway_token"
    if not tok.exists():
        sys.exit("Run setup_thingsboard.py first (it creates .gateway_token)")
    sim = Sim(a.host, a.port, tok.read_text(encoding="utf-8").strip(), a.speed, a.calm)
    try:
        sim.run()
    except KeyboardInterrupt:
        log("stopped")


if __name__ == "__main__":
    main()
