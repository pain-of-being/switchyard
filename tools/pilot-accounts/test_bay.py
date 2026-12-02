"""Offline bay contract checks. Run with boto3 installed; no AWS account is used."""

import base64
from concurrent.futures import ThreadPoolExecutor
import hashlib
from io import BytesIO
import json
import os
from pathlib import Path
import sys
from threading import Barrier, Lock
import unittest
from unittest.mock import patch

import boto3
from botocore.exceptions import ClientError
from botocore.stub import Stubber

sys.path.insert(0, str(Path(__file__).resolve().parent / "lambda"))
import bay


BUCKET = "switchyard-backend-unit-test"
ALPHA = "08fd1aad-6b09-4226-bef4-67a3bd525328"
BRAVO = "ca5265af-3938-4c31-a0fc-75997d3b1975"
NATIVE_BAY = (
    ";METADATA=(Diff=true, UseCommands=true)\r\n"
    "[Switchyard.MechBay.Inventory]\r\nVersion=1\r\nActiveId=2\r\n"
    "Owned=2:DragonSlayer\r\n+Owned=3:TimberWolf\r\n.Owned=4:TimberWolf\r\n"
    "[Switchyard.TimberWolf.Loadout]\r\nVersion=1\r\nEngineRating=375\r\n"
    "EngineType=CXL\r\nArmor.RightTorso=36,8\r\nLeftArm=Prime,ERLarge,-\r\n"
    "[Switchyard.MechBay.Fit.2]\r\nVersion=1\r\nArmor.Hull=60,10\r\n"
    "Ammo.AC5=0,0,0,1,0,0,0,0\r\nWeaponGroups=0,-,AC5:1\r\n"
)


def aws_error(code, op):
    return ClientError({"Error": {"Code": code, "Message": "private SDK diagnostics"}}, op)


def request(method, subject=ALPHA, data=None):
    event = {
        "requestContext": {
            "http": {"method": method},
            "authorizer": {"jwt": {"claims": {"sub": subject, "token_use": "access"}, "scopes": [bay.SCOPE]}},
        },
        "isBase64Encoded": False,
    }
    if data is not None:
        event["body"] = json.dumps(data)
    return event


class MemoryObjects:
    """Only the S3 operations and atomic ETag preconditions used by the Lambda."""

    def __init__(self):
        self.objects = {}
        self.listed = []
        self.lock = Lock()
        self.before_write = None

    def get_object(self, *, Bucket, Key):
        assert Bucket == BUCKET
        with self.lock:
            if Key not in self.objects:
                raise aws_error("AccessDenied", "GetObject")
            raw, tag = self.objects[Key]
        return {"Body": BytesIO(raw), "ETag": tag}

    def list_objects_v2(self, *, Bucket, Prefix, MaxKeys):
        assert Bucket == BUCKET and MaxKeys == 1
        self.listed.append(Prefix)
        with self.lock:
            names = sorted(k for k in self.objects if k.startswith(Prefix))
        return {"Contents": [{"Key": k} for k in names[:MaxKeys]]}

    def put_object(self, *, Bucket, Key, Body, ContentType, ServerSideEncryption, IfNoneMatch=None, IfMatch=None):
        assert Bucket == BUCKET and ContentType == "application/json" and ServerSideEncryption == "AES256"
        assert (IfNoneMatch == "*") != (IfMatch is not None)
        if self.before_write is not None:
            self.before_write.wait(timeout=5)
        with self.lock:
            previous = self.objects.get(Key)
            if (IfNoneMatch and previous) or (IfMatch and (not previous or previous[1] != IfMatch)):
                raise aws_error("PreconditionFailed", "PutObject")
            tag = '"' + hashlib.md5(Body, usedforsecurity=False).hexdigest() + '"'
            self.objects[Key] = Body, tag
        return {"ETag": tag}


class BayTests(unittest.TestCase):
    def setUp(self):
        self.storage = MemoryObjects()
        self.enterContext(patch.object(bay, "s3_client", return_value=self.storage))
        self.enterContext(patch.dict(os.environ, {"BAY_BUCKET": BUCKET}))

    def invoke(self, event):
        response = bay.handler(event, None)
        self.assertEqual(response["headers"]["cache-control"], "no-store")
        return response["statusCode"], json.loads(response["body"])

    def save(self, revision, text, subject=ALPHA):
        return self.invoke(request("PUT", subject, {"revision": revision, "bay": text}))

    def test_fresh_then_save_reload_and_clear(self):
        self.assertEqual(self.invoke(request("GET")), (200, {"revision": 0, "bay": ""}))
        self.assertEqual(self.storage.listed, [f"pilots/{ALPHA}/bay.json"])
        self.assertEqual(self.save(0, NATIVE_BAY), (200, {"revision": 1}))
        self.assertEqual(self.invoke(request("GET")), (200, {"revision": 1, "bay": NATIVE_BAY}))
        self.assertEqual(self.save(0, ""), (409, {"error": "Bay revision changed."}))
        self.assertEqual(self.save(1, ""), (200, {"revision": 2}))
        self.assertEqual(self.invoke(request("GET")), (200, {"revision": 2, "bay": ""}))

    def test_gateway_claim_owns_key_even_when_query_names_another_pilot(self):
        self.assertEqual(self.save(0, NATIVE_BAY)[0], 200)
        event = request("GET", BRAVO)
        event["queryStringParameters"] = {"sub": ALPHA}
        event["headers"] = {"x-pilot-id": ALPHA}
        self.assertEqual(self.invoke(event), (200, {"revision": 0, "bay": ""}))
        self.assertEqual(self.save(0, ";bravo", BRAVO)[0], 200)
        extra_id = {"revision": 1, "bay": "", "sub": ALPHA}
        self.assertEqual(self.invoke(request("PUT", BRAVO, extra_id))[0], 400)
        self.assertEqual(self.invoke(request("GET", BRAVO))[1]["bay"], ";bravo")
        self.assertEqual(self.invoke(request("GET", ALPHA))[1]["bay"], NATIVE_BAY)
        self.assertEqual(set(self.storage.objects), {f"pilots/{sub}/bay.json" for sub in (ALPHA, BRAVO)})

    def test_only_verified_access_token_context_and_supported_methods(self):
        self.assertEqual(self.invoke({"headers": {"authorization": "Bearer local-token"}})[0], 401)
        for subject in ("", "../../someone", ALPHA + "/bay.json", None):
            self.assertEqual(self.invoke(request("GET", subject))[0], 401)
        for replace in ({"claims": {"sub": ALPHA, "token_use": "id"}}, {"scopes": []}):
            event = request("GET")
            event["requestContext"]["authorizer"]["jwt"].update(replace)
            self.assertEqual(self.invoke(event)[0], 401)
        self.assertEqual(self.invoke(request("DELETE"))[0], 405)
        self.assertFalse(self.storage.listed or self.storage.objects)

    def test_conflicting_concurrent_first_save_and_update_each_have_one_winner(self):
        for expected in (0, 1):
            self.storage.before_write = Barrier(2)
            texts = [f";client {client} revision {expected}" for client in (1, 2)]
            with ThreadPoolExecutor(max_workers=2) as pool:
                results = list(pool.map(lambda text: self.save(expected, text), texts))
            self.storage.before_write = None
            self.assertEqual(sorted(status for status, _ in results), [200, 409])
            winner = next(text for text, (status, _) in zip(texts, results) if status == 200)
            self.assertEqual(self.invoke(request("GET"))[1], {"revision": expected + 1, "bay": winner})
        self.assertEqual(self.save(99, NATIVE_BAY)[0], 409)

    def test_native_allowed_sections_fields_and_ue_commands(self):
        text = "\ufeff# loadout\n[Switchyard.MechBay.Inventory]\n!Owned=ClearArray\n-OWNED=2:TimberWolf\n"
        text += "[Switchyard.MechBay.Fit.2147483647]\n" + "\n".join(f"{name}=0" for name in sorted(bay.FIT_KEYS))
        event = request("PUT", data={"revision": 0, "bay": text})
        event["body"] = base64.b64encode(event["body"].encode()).decode()
        event["isBase64Encoded"] = True
        self.assertEqual(self.invoke(event), (200, {"revision": 1}))
        self.assertEqual(self.invoke(request("GET"))[1]["bay"], text)

    def test_call_names_round_trip_with_old_and_capability_aware_clients(self):
        query = request("GET")
        query["queryStringParameters"] = {"capabilities": "1"}
        self.assertTrue(self.invoke(query)[1]["supportsBayNames"])
        self.assertTrue(self.invoke(query)[1]["supportsChassisUpgrades"])
        saved = NATIVE_BAY + 'CallName="Ridge runner #2"\r\n'
        self.assertEqual(self.save(0, saved), (200, {"revision": 1}))
        self.assertEqual(self.invoke(request("GET")), (200, {"revision": 1, "bay": saved}))
        self.assertEqual(self.invoke(query)[1]["bay"], saved)
        for name in ("x" * 25, "Ridge=2", "name\twith tab"):
            with self.subTest(name=name):
                self.assertEqual(self.save(1, NATIVE_BAY + "CallName=" + name)[0], 400)

    def test_denies_currency_extra_sections_controls_and_foreign_fields(self):
        invalid = (
            "[Switchyard.MechBay.Inventory]\nBalance=200", "[Switchyard.MechBay.Inventory]\r+Balance=200",
            "[Switchyard.MechBay.Inventory]\nVersion=1\nCURRENCY=3", "[/Script/Engine.RendererSettings]\na=1",
            "[Switchyard.MechBay.Fit.2]\nAccountId=17", "[Switchyard.MechBay.Fit.0]",
            "[Switchyard.MechBay.Fit.2147483648]", "[Switchyard.TimberWolf.Loadout]\nAmmo.NotAType=1",
            "EngineType=STD", "; comment\x00\n", ";a\u2028[Switchyard.Bank]\n",
            "[Switchyard.MechBay.Inventory]\nVersion=1\\\nBalance=34",
        )
        for text in invalid:
            with self.subTest(text=text):
                self.assertEqual(self.save(0, text)[0], 400)
        self.assertFalse(self.storage.objects)

    def test_utf8_byte_limit_boundary_and_bad_bodies(self):
        limit = ";" + "é" * ((bay.MAX_BAY_BYTES - 2) // 2) + " "
        self.assertEqual(len(limit.encode()), 256 * 1024)
        self.assertEqual(self.save(0, limit), (200, {"revision": 1}))
        self.assertEqual(self.save(1, limit + "z")[0], 413)
        for rev in (True, -1, 1.1, "1", bay.MAX_REVISION):
            self.assertEqual(self.save(rev, "")[0], 400)
        self.assertEqual(self.save(1, "\ud800")[0], 400)
        for raw, b64 in (("{", False), ("Garbage!", True), ("[]", False)):
            event = request("PUT")
            event.update(body=raw, isBase64Encoded=b64)
            self.assertEqual(self.invoke(event)[0], 400)
        self.assertEqual(self.invoke(request("GET"))[1]["revision"], 1)

    def test_access_denied_on_existing_record_does_not_become_an_empty_bay(self):
        self.assertEqual(self.save(0, ";private text")[0], 200)
        with patch.object(self.storage, "get_object", side_effect=aws_error("AccessDenied", "GetObject")):
            status, response = self.invoke(request("GET"))
            self.assertEqual(status, 503)
            self.assertNotIn("private", response["error"])
            self.assertEqual(self.save(1, NATIVE_BAY)[0], 503)
        self.assertEqual(self.invoke(request("GET"))[1]["bay"], ";private text")

    def test_denied_listing_and_invalid_stored_body_do_not_reset_revision(self):
        with patch.object(self.storage, "list_objects_v2", side_effect=aws_error("AccessDenied", "ListObjectsV2")):
            self.assertEqual(self.invoke(request("GET"))[0], 503)
        key = f"pilots/{ALPHA}/bay.json"
        for raw in (b"not-json", b'{"revision":false,"bay":""}', b"{}"):
            self.storage.objects[key] = raw, '"tag"'
            self.assertEqual(self.invoke(request("GET"))[0], 503)
            self.assertEqual(self.save(1, NATIVE_BAY)[0], 503)
            self.assertEqual(self.storage.objects[key][0], raw)

    def test_real_sdk_accepts_conditional_headers_and_exact_listing(self):
        # Botocore validates shape and parameters while the stub intercepts every call.
        client = boto3.client("s3", region_name="us-east-1", aws_access_key_id="testing", aws_secret_access_key="testing")
        key = f"pilots/{ALPHA}/bay.json"
        ident = {"Bucket": BUCKET, "Key": key}
        create = {"revision": 1, "bay": NATIVE_BAY}
        put = {**ident, "ContentType": "application/json", "ServerSideEncryption": "AES256"}
        with Stubber(client) as stub, patch.object(bay, "s3_client", return_value=client):
            stub.add_client_error("get_object", "AccessDenied", http_status_code=403, expected_params=ident)
            stub.add_response("list_objects_v2", {}, {"Bucket": BUCKET, "Prefix": key, "MaxKeys": 1})
            stub.add_response("put_object", {}, {**put, "IfNoneMatch": "*", "Body": bay.encode(create)})
            stub.add_response("get_object", {"Body": BytesIO(bay.encode(create)), "ETag": '"one"'}, ident)
            refreshed = bay.encode({"revision": 2, "bay": ""})
            stub.add_client_error("put_object", "ConditionalRequestConflict", http_status_code=409,
                                  expected_params={**put, "IfMatch": '"one"', "Body": refreshed})
            self.assertEqual(self.invoke(request("GET"))[1]["revision"], 0)
            self.assertEqual(self.save(0, NATIVE_BAY)[0], 200)
            self.assertEqual(self.save(1, "")[0], 409)
            stub.assert_no_pending_responses()


if __name__ == "__main__":
    unittest.main()
