"""Store one revisioned Unreal mech bay per authenticated Cognito subject."""

import base64
import binascii
from functools import lru_cache
import json
import os
import re

import boto3
from botocore.exceptions import BotoCoreError, ClientError


MAX_BAY_BYTES = 256 * 1024
# JSON may escape each input byte as a six-character Unicode sequence.
MAX_ENVELOPE_BYTES = MAX_BAY_BYTES * 6 + 1024
MAX_REVISION = (1 << 53) - 1
SCOPE = "aws.cognito.signin.user.admin"
SUBJECT = re.compile(r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}")
FIT_SECTION = re.compile(r"switchyard\.mechbay\.fit\.([1-9][0-9]{0,9})")
CONTROL_CHAR = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f\x85\u2028\u2029]")
INVENTORY_KEYS = {"version", "activeid", "owned"}
REGIONS = {"hull", "cockpit", "leftarm", "rightarm", "lefttorso", "righttorso", "leftleg", "rightleg"}
FIT_KEYS = (
    {"version", "enginerating", "enginetype", "weapongroups", "callname", "chassisupgrades"}
    | REGIONS
    | {"armor." + name for name in REGIONS}
    | {"ammo." + name for name in ("machinegun", "lrm", "ams", "gauss", "srm", "clangauss", "ac5", "ac10", "ac20", "machinegunhalf", "lb10x", "ultraac5", "ac2", "streaksrm", "clanstreaksrm",
                                    "ultraac2", "ultraac10", "ultraac20", "clanultraac2", "clanultraac5", "clanultraac10", "clanultraac20", "clanultraac10half", "clanultraac5half",
                                    'narc', 'narchalf', 'srmartemis', 'srmartemishalf', 'lrmartemis', 'lrmartemishalf',
                                    'lb2x', 'lb2xhalf', 'rotaryac2', 'rotaryac2half', 'rotaryac5', 'rotaryac5half',
                                    'heavymachinegun', 'heavymachinegunhalf', 'mrm', 'mrmhalf', 'clanlb2x', 'clanlb2xhalf',
                                    'clanlb5x', 'clanlb5xhalf', 'clanlb10x', 'clanlb10xhalf', 'clanlb20x', 'clanlb20xhalf',
                                    'clanlrmartemis', 'clanlrmartemishalf', 'clansrmartemis', 'clansrmartemishalf', 'clannarc', 'clannarchalf',
                                    'clanlightmachinegun', 'clanlightmachinegunhalf', 'clanheavymachinegun', 'clanheavymachinegunhalf', 'clanatm', 'clanatmhalf')}
)
MISSING = {"NoSuchKey", "NotFound", "404"}
DENIED = {"AccessDenied", "Forbidden", "403"}
CONFLICT = {"ConditionalRequestConflict", "OperationAborted", "PreconditionFailed", "409", "412"}


class BadRequest(ValueError):
    def __init__(self, status, message):
        super().__init__(message)
        self.status = status


@lru_cache(maxsize=1)
def s3_client():
    return boto3.client("s3")


def encode(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def reply(status, value):
    return {
        "statusCode": status,
        "headers": {"content-type": "application/json; charset=utf-8", "cache-control": "no-store"},
        "body": encode(value).decode("utf-8"),
    }


def section_keys(header):
    name = header.lower()
    if name == "switchyard.mechbay.inventory":
        return INVENTORY_KEYS
    if name == "switchyard.timberwolf.loadout":
        return FIT_KEYS
    match = FIT_SECTION.fullmatch(name)
    if match and int(match.group(1)) <= 2147483647:
        return FIT_KEYS
    raise BadRequest(400, "Unknown bay section.")


def validate_bay(value):
    if not isinstance(value, str):
        raise BadRequest(400, "Expected bay text.")
    try:
        size = len(value.encode("utf-8"))
    except UnicodeEncodeError:
        raise BadRequest(400, "Invalid bay text.") from None
    if size > MAX_BAY_BYTES:
        raise BadRequest(413, "Bay exceeds 256 KiB.")
    if CONTROL_CHAR.search(value):
        raise BadRequest(400, "Invalid bay text.")
    keys = None
    # Preserve the submitted text. Inspect each physical line, including CR-only files.
    lines = value.removeprefix("\ufeff").replace("\r\n", "\n").replace("\r", "\n").split("\n")
    for raw in lines:
        line = raw.strip(" \t")
        if not line or line.startswith((";", "#")):
            continue
        if line.startswith("[") and line.endswith("]"):
            keys = section_keys(line[1:-1])
            continue
        if keys is None or "=" not in line or line.endswith("\\"):
            raise BadRequest(400, "Invalid bay entry.")
        field, field_value = line.split("=", 1)
        key = field.strip(" \t").lower()
        # The native config writer can repeat Owned and emit UE array commands.
        if key.startswith(("+", "-", ".", "!")):
            if key[1:] != "owned" or keys is not INVENTORY_KEYS:
                raise BadRequest(400, "Invalid array command.")
            key = "owned"
        if key not in keys:
            raise BadRequest(400, "Unknown bay field.")
        if key == "callname":
            name = field_value.strip(" \t")
            if len(name) >= 2 and name.startswith('"') and name.endswith('"'):
                name = name[1:-1]
            if len(name.encode("utf-16-le")) > 48 or any(not (c.isalnum() or c in " -_.'#+!") for c in name):
                raise BadRequest(400, "Invalid bay name.")


def decode_update(event):
    body = event.get("body")
    if not isinstance(body, str):
        raise BadRequest(400, "Expected a JSON body.")
    try:
        if event.get("isBase64Encoded"):
            if len(body) > (MAX_ENVELOPE_BYTES + 2) // 3 * 4:
                raise BadRequest(413, "Request is too large.")
            raw = base64.b64decode(body, validate=True)
        else:
            if len(body) > MAX_ENVELOPE_BYTES:
                raise BadRequest(413, "Request is too large.")
            raw = body.encode("utf-8")
        if len(raw) > MAX_ENVELOPE_BYTES:
            raise BadRequest(413, "Request is too large.")
        data = json.loads(raw.decode("utf-8"))
    except BadRequest:
        raise
    except (binascii.Error, UnicodeError, ValueError, RecursionError):
        raise BadRequest(400, "Invalid JSON body.") from None
    if not isinstance(data, dict) or set(data) != {"revision", "bay"}:
        raise BadRequest(400, "Expected revision and bay.")
    if type(data["revision"]) is not int or not 0 <= data["revision"] < MAX_REVISION:
        raise BadRequest(400, "Invalid revision.")
    validate_bay(data["bay"])
    return data["revision"], data["bay"]


def aws_code(exc):
    return exc.response.get("Error", {}).get("Code", "")


def load_record(storage, bucket, key):
    try:
        obj = storage.get_object(Bucket=bucket, Key=key)
    except ClientError as err:
        code = aws_code(err)
        if code in MISSING:
            return None
        if code not in DENIED:
            raise
        # With prefix-constrained ListBucket, GetObject can give 403 for an absent key.
        # Listing the exact full key distinguishes absent from an unreadable existing bay.
        listed = storage.list_objects_v2(Bucket=bucket, Prefix=key, MaxKeys=1)
        if not any(entry["Key"] == key for entry in listed.get("Contents", [])):
            return None
        # It may also have been created between the first GET and the listing.
        obj = storage.get_object(Bucket=bucket, Key=key)
    body = obj["Body"]
    try:
        raw = body.read(MAX_ENVELOPE_BYTES + 1)
    finally:
        body.close()
    if len(raw) > MAX_ENVELOPE_BYTES:
        raise ValueError("Invalid stored bay.")
    data = json.loads(raw)
    if (not isinstance(data, dict) or set(data) != {"revision", "bay"}
            or type(data["revision"]) is not int or not 1 <= data["revision"] <= MAX_REVISION
            or not isinstance(data["bay"], str) or not obj.get("ETag")):
        raise ValueError("Invalid stored bay.")
    return data, obj["ETag"]


def serve(event, storage, bucket, key, method):
    if method == "GET":
        current = load_record(storage, bucket, key)
        result = dict(current[0]) if current else {"revision": 0, "bay": ""}
        if (event.get("queryStringParameters") or {}).get("capabilities") == "1":
            result["supportsBayNames"] = True
            result["supportsChassisUpgrades"] = True
        return reply(200, result)

    revision, bay = decode_update(event)
    condition = {"IfNoneMatch": "*"}
    if revision:
        current = load_record(storage, bucket, key)
        if not current or current[0]["revision"] != revision:
            return reply(409, {"error": "Bay revision changed."})
        condition = {"IfMatch": current[1]}
    try:
        storage.put_object(
            Bucket=bucket, Key=key, Body=encode({"revision": revision + 1, "bay": bay}),
            ContentType="application/json", ServerSideEncryption="AES256", **condition,
        )
    except ClientError as err:
        if aws_code(err) in CONFLICT:
            return reply(409, {"error": "Bay revision changed."})
        raise
    return reply(200, {"revision": revision + 1})


def handler(event, context):
    request = event.get("requestContext", {})
    jwt = request.get("authorizer", {}).get("jwt", {})
    claims = jwt.get("claims", {})
    sub = claims.get("sub")
    if (claims.get("token_use") != "access" or SCOPE not in (jwt.get("scopes") or ())
            or not isinstance(sub, str) or not SUBJECT.fullmatch(sub)):
        return reply(401, {"error": "Pilot sign-in required."})
    method = request.get("http", {}).get("method")
    if method not in {"GET", "PUT"}:
        return reply(405, {"error": "Unsupported method."})
    try:
        return serve(event, s3_client(), os.environ["BAY_BUCKET"], f"pilots/{sub}/bay.json", method)
    except BadRequest as err:
        return reply(err.status, {"error": str(err)})
    except (BotoCoreError, ClientError, ValueError, UnicodeError, OSError, KeyError, RecursionError):
        # Request data, JWTs, S3 bodies and exception messages stay out of logs and responses.
        return reply(503, {"error": "Pilot bay storage is unavailable."})
