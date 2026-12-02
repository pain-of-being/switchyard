"""Offline checks for the Canyon duel ticket Lambda, with AWS stubbed out.

The Verifier class mirrors RangeDuelAdmission::Accept in Source/MechPrototype/RangeDuelAdmission.cpp, so a ticket the
Lambda mints is checked exactly the way the game server checks it.

    python3 -B -m unittest discover -s tools/canyon-duel -p 'test_*.py' -v
"""
import base64
import datetime
import hashlib
import hmac
import importlib
import io
import json
import os
import re
import sys
import types
import unittest

KEY = "k" * 64
INSTANCE = "i-0123456789abcdef0"
SUB = "0b7c1e2a-1111-2222-3333-444455556666"


class ClientError(Exception):
    pass


class Ec2:
    def __init__(self):
        self.state, self.ip, self.launched, self.started, self.stopped = "stopped", "203.0.113.7", 0., 0, 0

    def describe_instances(self, InstanceIds):
        instance = {"State": {"Name": self.state},
                    "LaunchTime": datetime.datetime.fromtimestamp(self.launched, datetime.timezone.utc)}
        if self.state == "running":
            instance["PublicIpAddress"] = self.ip
        return {"Reservations": [{"Instances": [instance]}]}

    def start_instances(self, InstanceIds):
        self.started += 1

    def stop_instances(self, InstanceIds):
        self.stopped += 1


class S3:
    def __init__(self):
        self.objects = {}

    def get_object(self, Bucket, Key):
        if Key not in self.objects:
            raise ClientError("NoSuchKey")
        return {"Body": io.BytesIO(self.objects[Key])}

    def put_object(self, Bucket, Key, Body, ContentType):
        self.objects[Key] = Body

    def head_object(self, Bucket, Key):
        if Key not in self.objects:
            raise ClientError("NotFound")
        return {}


def load():
    fakes = {"ec2": Ec2(), "s3": S3(), "secretsmanager": types.SimpleNamespace(
        get_secret_value=lambda SecretId: {"SecretString": KEY}), "cognito-idp": types.SimpleNamespace(
        admin_get_user=lambda UserPoolId, Username: {"UserAttributes": [{"Name": "preferred_username", "Value": "Hawk Ω"}]})}
    sys.modules["boto3"] = types.SimpleNamespace(client=lambda name: fakes[name])
    exceptions = types.ModuleType("botocore.exceptions")
    exceptions.ClientError = ClientError
    sys.modules["botocore"] = types.ModuleType("botocore")
    sys.modules["botocore.exceptions"] = exceptions
    os.environ.update(DUEL_INSTANCE=INSTANCE, DUEL_PORT="7777", DUEL_BUCKET="bucket", DUEL_HOST_STATUS_KEY="host.json",
                      DUEL_ISSUED_KEY="issued.json", DUEL_WAKES_KEY="wakes.json", DUEL_BUILD_KEY="server.json",
                      DUEL_SECRET_ARN="arn:secret", DUEL_USER_POOL="us-west-2_pool")
    sys.path.insert(0, os.path.join(os.path.dirname(__file__), "lambda"))
    duel = importlib.reload(importlib.import_module("duel"))
    return duel, fakes


class Verifier:
    """RangeDuelAdmission's checks: shape, HMAC-SHA1, audience, life window, one use."""
    SKEW, LONGEST = 30, 120

    def __init__(self, key, audience):
        self.key, self.audience, self.used = key.encode(), audience, set()

    def accept(self, ticket, now):
        parts = ticket.split(".")
        if len(ticket) > 512 or len(parts) != 7 or parts[0] != "v1":
            return "shape"
        text = re.compile(r"^[A-Za-z0-9-]{1,128}$"), re.compile(r"^[A-Za-z0-9_-]{1,128}$")
        if not (text[0].match(parts[1]) and text[0].match(parts[2]) and parts[3].isdigit()
                and all(text[1].match(p) for p in parts[4:])):
            return "shape"
        payload = ticket[:len(ticket) - len(parts[6]) - 1]
        mac = base64.urlsafe_b64encode(hmac.new(self.key, payload.encode(), hashlib.sha1).digest()).rstrip(b"=").decode()
        if not hmac.compare_digest(mac, parts[6]):
            return "mac"
        if parts[2] != self.audience:
            return "audience"
        expires = int(parts[3])
        if now > expires + self.SKEW or expires - now > self.LONGEST + self.SKEW:
            return "expired"
        if parts[4] in self.used:
            return "reused"
        self.used.add(parts[4])
        name = base64.urlsafe_b64decode(parts[5] + "=" * (-len(parts[5]) % 4)).decode()
        return ("ok", parts[1], name)


def request(sub=SUB, username="pilot-user"):
    return {"requestContext": {"authorizer": {"jwt": {"claims": {"sub": sub, "username": username}}}}}


class TicketTests(unittest.TestCase):
    def setUp(self):
        self.duel, self.fakes = load()
        self.ec2, self.s3 = self.fakes["ec2"], self.fakes["s3"]
        self.s3.objects["server.json"] = b"{}"

    def beat(self, now, **state):
        self.s3.objects["host.json"] = json.dumps({"time": now, **state}).encode()

    def call(self, now=1_000_000):
        response = self.duel.ticket(request(), now)
        return response["statusCode"], json.loads(response["body"])

    def test_stopped_host_is_woken(self):
        code, body = self.call()
        self.assertEqual((code, body["status"], self.ec2.started), (202, "waking", 1))

    def test_stopped_host_without_a_build_stays_stopped(self):
        del self.s3.objects["server.json"]
        code, body = self.call()
        self.assertEqual((code, body["status"], self.ec2.started), (503, "unavailable", 0))

    def test_wakes_are_capped_per_day(self):
        for hour in range(8):
            self.assertEqual(self.call(1_000_000 + hour * 3600)[0], 202)
        code, body = self.call(1_000_000 + 8 * 3600)
        self.assertEqual((code, self.ec2.started), (503, 8))
        self.assertEqual(self.call(1_000_000 + 25 * 3600)[0], 202)

    def test_pending_host_is_not_started_twice(self):
        self.ec2.state = "pending"
        code, body = self.call()
        self.assertEqual((code, body["status"], self.ec2.started), (202, "waking", 0))

    def test_running_host_without_fresh_heartbeat_keeps_the_pilot_waiting(self):
        self.ec2.state = "running"
        self.beat(1_000_000 - 200, ready=True, players=0)
        code, body = self.call()
        self.assertEqual((code, body["status"]), (202, "starting"))
        self.assertNotIn("ticket", body)

    def test_ready_host_issues_a_ticket_the_server_accepts_once(self):
        self.ec2.state = "running"
        now = 1_000_000
        self.beat(now - 5, ready=True, players=1, phase="running")
        code, body = self.call(now)
        self.assertEqual((code, body["status"], body["address"], body["expiresIn"]), (200, "ready", "203.0.113.7:7777", 90))
        server = Verifier(KEY, INSTANCE)
        self.assertEqual(server.accept(body["ticket"], now + 10), ("ok", SUB, "Hawk Ω"))
        self.assertEqual(server.accept(body["ticket"], now + 11), "reused")
        self.assertIn("issued.json", self.s3.objects)

    def test_server_refuses_forged_stale_and_foreign_tickets(self):
        self.ec2.state = "running"
        now = 1_000_000
        self.beat(now, ready=True, players=0)
        ticket = self.call(now)[1]["ticket"]
        self.assertEqual(Verifier("x" * 64, INSTANCE).accept(ticket, now), "mac")
        self.assertEqual(Verifier(KEY, "i-another").accept(ticket, now), "audience")
        self.assertEqual(Verifier(KEY, INSTANCE).accept(ticket, now + 121), "expired")
        self.assertEqual(Verifier(KEY, INSTANCE).accept(ticket[:-2] + "AA", now), "mac")
        parts = ticket.split(".")
        parts[3] = str(now + 3600)
        self.assertEqual(Verifier(KEY, INSTANCE).accept(".".join(parts), now), "mac")
        self.assertEqual(Verifier(KEY, INSTANCE).accept("", now), "shape")

    def test_full_and_buildless_hosts_say_why(self):
        self.ec2.state = "running"
        self.beat(1_000_000, ready=True, players=2)
        self.assertEqual(self.call()[0:1], (409,))
        self.beat(1_000_000, ready=False, phase="no-build")
        code, body = self.call()
        self.assertEqual((code, body["status"]), (503, "unavailable"))

    def test_long_callsigns_are_cut_on_a_character_boundary(self):
        ticket = self.duel.mint(KEY.encode(), SUB, INSTANCE, "Ω" * 40, 1_000_000)
        self.assertTrue(all(len(part) <= 128 for part in ticket.split(".")))
        self.assertEqual(Verifier(KEY, INSTANCE).accept(ticket, 1_000_000), ("ok", SUB, "Ω" * 32))

    def test_team_host_accepts_a_fourth_pilot_and_refuses_a_fifth(self):
        self.ec2.state = "running"
        self.beat(1_000_000, ready=True, players=3, capacity=4)
        self.assertEqual(self.call()[0], 200)
        self.beat(1_000_000, ready=True, players=4, capacity=4)
        self.assertEqual(self.call()[0], 409)
        self.beat(1_000_000, ready=True, players=2, capacity=20)
        self.assertEqual(self.call()[0], 409)

    def test_unsigned_requests_are_refused(self):
        response = self.duel.ticket(request(sub=""), 1_000_000)
        self.assertEqual(response["statusCode"], 401)


class WatchdogTests(unittest.TestCase):
    def setUp(self):
        self.duel, self.fakes = load()
        self.ec2, self.s3 = self.fakes["ec2"], self.fakes["s3"]
        self.ec2.state = "running"

    def test_long_running_host_is_stopped(self):
        now = 1_000_000
        self.ec2.launched = now - 5 * 3600
        self.s3.objects["host.json"] = json.dumps({"time": now}).encode()
        self.assertEqual(self.duel.watchdog(now)["reason"], "uptime cap")
        self.assertEqual(self.ec2.stopped, 1)

    def test_silent_host_is_stopped(self):
        now = 1_000_000
        self.ec2.launched = now - 3600
        self.s3.objects["host.json"] = json.dumps({"time": now - 1200}).encode()
        self.assertEqual(self.duel.watchdog(now)["reason"], "stale heartbeat")

    def test_healthy_host_is_left_alone(self):
        now = 1_000_000
        self.ec2.launched = now - 1800
        self.s3.objects["host.json"] = json.dumps({"time": now - 20}).encode()
        self.assertFalse(self.duel.watchdog(now)["stopped"])
        self.assertEqual(self.ec2.stopped, 0)


if __name__ == "__main__":
    unittest.main()
