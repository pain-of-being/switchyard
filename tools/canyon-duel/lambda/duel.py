"""Canyon duel admission API and watchdog.

POST /duel/ticket (behind the pilot API's Cognito JWT authorizer) wakes the duel host when it is stopped, reports
progress while it boots, and once the server is listening returns its current address with a short-lived, one-use
ticket that only this server accepts. A scheduled event stops the host when its heartbeat goes stale or it has run
too long, so an idle host never keeps billing. Tickets and tokens are never logged.
"""
import base64
import hashlib
import hmac
import json
import os
import re
import secrets
import time

import boto3
from botocore.exceptions import ClientError

INSTANCE = os.environ["DUEL_INSTANCE"]
PORT = int(os.environ.get("DUEL_PORT", "7777"))
BUCKET = os.environ["DUEL_BUCKET"]
HOST_STATUS = os.environ["DUEL_HOST_STATUS_KEY"]
ISSUED = os.environ["DUEL_ISSUED_KEY"]
WAKES = os.environ["DUEL_WAKES_KEY"]
BUILD = os.environ["DUEL_BUILD_KEY"]
SECRET = os.environ["DUEL_SECRET_ARN"]
POOL = os.environ["DUEL_USER_POOL"]

TICKET_LIFE = 90          # seconds; the server allows 30 s of clock skew
HEARTBEAT_FRESH = 90      # the host reports every 20 s
LONGEST_UPTIME = 4 * 3600
STALE_HEARTBEAT = 15 * 60
WAKES_PER_DAY = 8         # pilots can wake the host this often per rolling day; the operator's ops.sh is not limited
SUB = re.compile(r"^[0-9a-fA-F-]{8,64}$")
CALLSIGN_BYTES = 64       # keeps the ticket's callsign part well inside the server's 128-character limit

ec2 = boto3.client("ec2")
s3 = boto3.client("s3")
secrets_manager = boto3.client("secretsmanager")
pilots = boto3.client("cognito-idp")
_key = None
_callsigns = {}


def b64url(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def mint(key, sub, audience, callsign, now):
    """v1.<sub>.<audience>.<expires>.<nonce>.<callsign>.<mac>: HMAC-SHA1 over everything before the last dot."""
    name = callsign.encode("utf-8")[:CALLSIGN_BYTES].decode("utf-8", "ignore").encode("utf-8")
    payload = ".".join(["v1", sub, audience, str(int(now) + TICKET_LIFE), b64url(secrets.token_bytes(16)), b64url(name)])
    return payload + "." + b64url(hmac.new(key, payload.encode("ascii"), hashlib.sha1).digest())


def reply(code, **body):
    return {"statusCode": code, "headers": {"content-type": "application/json", "cache-control": "no-store"},
            "body": json.dumps(body)}


def verifier_key():
    global _key
    if _key is None:
        _key = secrets_manager.get_secret_value(SecretId=SECRET)["SecretString"].encode("utf-8")
    return _key


def host():
    return ec2.describe_instances(InstanceIds=[INSTANCE])["Reservations"][0]["Instances"][0]


def state(key):
    try:
        return json.loads(s3.get_object(Bucket=BUCKET, Key=key)["Body"].read())
    except (ClientError, ValueError):
        return {}


def heartbeat():
    return state(HOST_STATUS)


def wake(sub, now):
    """Start the stopped host, unless there is nothing playable to run or it has been woken too often today."""
    try:
        s3.head_object(Bucket=BUCKET, Key=BUILD)
    except ClientError:
        return reply(503, status="unavailable", message="The duel server has no playable build yet. Please tell the host.")
    recent = [t for t in state(WAKES).get("times", []) if now - t < 86400]
    if len(recent) >= WAKES_PER_DAY:
        return reply(503, status="unavailable",
                     message="The duel server has been woken too often today. Please ask the host to start it.")
    ec2.start_instances(InstanceIds=[INSTANCE])
    s3.put_object(Bucket=BUCKET, Key=WAKES, Body=json.dumps({"times": recent + [int(now)]}).encode(),
                  ContentType="application/json")
    print(json.dumps({"event": "wake", "by": sub}))
    return reply(202, status="waking", retryAfter=20,
                 message="Waking the Canyon duel server. It takes about four minutes; Join keeps trying.")


def callsign(username):
    if username not in _callsigns:
        try:
            attributes = pilots.admin_get_user(UserPoolId=POOL, Username=username)["UserAttributes"]
            _callsigns[username] = next((a["Value"] for a in attributes if a["Name"] == "preferred_username"), "Pilot")
        except ClientError:
            return "Pilot"
    return _callsigns[username]


def ticket(event, now):
    claims = event.get("requestContext", {}).get("authorizer", {}).get("jwt", {}).get("claims", {})
    sub, username = claims.get("sub", ""), claims.get("username", "")
    if not SUB.match(sub) or not username:
        return reply(401, status="signed-out", message="Sign in from Pilot Account to join a playtest.")
    instance = host()
    phase = instance["State"]["Name"]
    if phase == "stopped":
        return wake(sub, now)
    if phase in ("pending", "stopping"):
        return reply(202, status="waking", retryAfter=20,
                     message="The Canyon duel server is starting up. Join keeps trying." if phase == "pending" else
                     "The duel server is shutting down after a quiet spell. Join will wake it again shortly.")
    if phase != "running":
        return reply(503, status="unavailable", message="The duel server is unavailable. Please tell the host.")
    beat = heartbeat()
    address = instance.get("PublicIpAddress")
    if not address or now - beat.get("time", 0) > HEARTBEAT_FRESH or not beat.get("ready"):
        if beat.get("phase") == "no-build":
            return reply(503, status="unavailable", message="The duel server has no playable build yet. Please tell the host.")
        return reply(202, status="starting", retryAfter=15, message="The Canyon duel server is loading the match. Join keeps trying.")
    capacity = 4 if beat.get("capacity") == 4 else 2
    if beat.get("players", 0) >= capacity:
        return reply(409, status="full", message=f"All {capacity} Canyon seats are taken. Try again when a pilot leaves.")
    issued = mint(verifier_key(), sub, INSTANCE, callsign(username), now)
    s3.put_object(Bucket=BUCKET, Key=ISSUED, Body=json.dumps({"time": int(now)}).encode(), ContentType="application/json")
    print(json.dumps({"event": "ticket", "for": sub}))
    return reply(200, status="ready", address=f"{address}:{PORT}", ticket=issued, expiresIn=TICKET_LIFE)


def watchdog(now):
    """Backstop for the host's own idle shutdown: never let a stuck or forgotten host run on."""
    instance = host()
    if instance["State"]["Name"] != "running":
        return {"stopped": False, "state": instance["State"]["Name"]}
    uptime = now - instance["LaunchTime"].timestamp()
    beat_age = now - heartbeat().get("time", 0)
    reason = ("uptime cap" if uptime > LONGEST_UPTIME else
              "stale heartbeat" if uptime > STALE_HEARTBEAT and beat_age > STALE_HEARTBEAT else None)
    if reason:
        ec2.stop_instances(InstanceIds=[INSTANCE])
        print(json.dumps({"event": "watchdog-stop", "reason": reason, "uptime": int(uptime), "heartbeatAge": int(beat_age)}))
    return {"stopped": bool(reason), "reason": reason}


def handler(event, context):
    if event.get("source") == "aws.events":
        return watchdog(time.time())
    return ticket(event, time.time())
