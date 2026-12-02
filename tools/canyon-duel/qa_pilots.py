#!/usr/bin/env python3
"""Throwaway pilot accounts for Canyon duel WAN QA.

    qa_pilots.py create <file> [role ...]   make the pilots (default Shooter and Target); write their sign-ins to <file>
    qa_pilots.py cleanup           delete both pilots and that file

The accounts use reserved example.com addresses with Cognito's invitation email suppressed, are confirmed with a
random permanent password, and are checked with one real sign-in. Passwords exist only in <file>, which is readable by
the current user alone (an NTFS ACL for a Windows path), and in short-lived private request files that are removed at
once; nothing secret is printed. Set AWS to a CLI wrapper with Cognito admin rights for the pilot pool.
"""
import json
import os
import secrets
import subprocess
import sys
import tempfile
import urllib.request
from pathlib import Path

STATE = Path(os.environ.get("SWITCHYARD_QA_STATE", "/tmp/switchyard-duel-nov21/qa-pilots.state"))
ROLES = {"Shooter": "QA Shooter", "Target": "QA Target"}


def aws(*args, request=None):
    """Run the CLI, passing anything secret as a private JSON file rather than on the command line."""
    command = [os.environ.get("AWS", "aws"), *args]
    folder = tempfile.mkdtemp(prefix="qa-")
    try:
        if request is not None:
            path = os.path.join(folder, "request.json")
            with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as stream:
                json.dump(request, stream)
            command += ["--cli-input-json", f"file://{path}"]
        result = subprocess.run(command, text=True, capture_output=True)
    finally:
        for name in os.listdir(folder):
            os.unlink(os.path.join(folder, name))
        os.rmdir(folder)
    if result.returncode:
        # CLI errors name the operation and reason, never a request's password.
        reason = (result.stderr.strip().splitlines() or [f"exit {result.returncode}"])[-1]
        sys.exit(f"{args[0]} {args[1]} failed: {reason}")
    return result.stdout


def pilot_stack():
    outputs = json.loads(aws("cloudformation", "describe-stacks", "--stack-name", "switchyard-pilot-accounts",
                             "--query", "Stacks[0].Outputs", "--output", "json"))
    return {item["OutputKey"]: item["OutputValue"] for item in outputs}


def local_path(path):
    if len(path) > 2 and path[1] == ":":
        return Path(subprocess.run(["wslpath", "-u", path], check=True, text=True, capture_output=True).stdout.strip())
    return Path(path)


def write_private(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as stream:
        json.dump(value, stream, indent=2)
    if str(path).startswith("/mnt/"):
        # DrvFs ignores mode bits; restrict the NTFS ACL to the signed-in Windows user instead.
        windows = subprocess.run(["wslpath", "-w", str(path)], check=True, text=True, capture_output=True).stdout.strip()
        user = subprocess.run(["cmd.exe", "/c", "echo %USERDOMAIN%\\%USERNAME%"], text=True, capture_output=True,
                              cwd="/mnt/c").stdout.strip()
        subprocess.run(["icacls.exe", windows, "/inheritance:r", "/grant:r", f"{user}:F"], check=True,
                       capture_output=True, cwd="/mnt/c")


def sign_in(region, client, email, password):
    request = urllib.request.Request(
        f"https://cognito-idp.{region}.amazonaws.com/", method="POST",
        data=json.dumps({"ClientId": client, "AuthFlow": "USER_PASSWORD_AUTH",
                         "AuthParameters": {"USERNAME": email, "PASSWORD": password}}).encode(),
        headers={"Content-Type": "application/x-amz-json-1.1",
                 "X-Amz-Target": "AWSCognitoIdentityProviderService.InitiateAuth"})
    with urllib.request.urlopen(request, timeout=15) as response:
        return "AccessToken" in json.loads(response.read()).get("AuthenticationResult", {})


def create(target, roles=None):
    if STATE.exists():
        sys.exit(f"QA pilots already exist ({STATE}); run cleanup first")
    stack = pilot_stack()
    pool, client, region = stack["UserPoolId"], stack["UserPoolClientId"], stack["Region"]
    run = secrets.token_hex(4)
    path = local_path(target)
    pilots, made = {}, []
    chosen = {role: ROLES[role] for role in roles or ROLES}
    STATE.parent.mkdir(parents=True, exist_ok=True)
    try:
        for role, callsign in chosen.items():
            email = f"duel-qa-{role.lower()}-{run}@example.com"
            password = "Qa7" + secrets.token_urlsafe(24)
            aws("cognito-idp", "admin-create-user", request={
                "UserPoolId": pool, "Username": email, "MessageAction": "SUPPRESS",
                "TemporaryPassword": "Tmp7" + secrets.token_urlsafe(24),
                "UserAttributes": [{"Name": "email", "Value": email}, {"Name": "email_verified", "Value": "true"},
                                   {"Name": "preferred_username", "Value": callsign}]})
            made.append(email)
            with os.fdopen(os.open(STATE, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "w") as stream:
                json.dump({"pool": pool, "users": made, "file": str(path)}, stream)
            aws("cognito-idp", "admin-set-user-password", request={
                "UserPoolId": pool, "Username": email, "Password": password, "Permanent": True})
            if not sign_in(region, client, email, password):
                sys.exit(f"{role} was created but could not sign in")
            pilots[role] = {"email": email, "password": password}
        write_private(path, pilots)
    except BaseException:
        print(f"creation stopped; {len(made)} pilot(s) recorded in {STATE} for cleanup", file=sys.stderr)
        raise
    print(f"created {', '.join(chosen)} pilot(s) ({', '.join(chosen.values())}); each signed in once; "
          f"sign-ins written to {target}")


def cleanup():
    if not STATE.exists():
        print("no QA pilots recorded")
        return
    state = json.loads(STATE.read_text())
    for email in state["users"]:
        try:
            aws("cognito-idp", "admin-delete-user", request={"UserPoolId": state["pool"], "Username": email})
        except SystemExit as failure:
            if "UserNotFoundException" not in str(failure):
                raise
    path = Path(state["file"])
    if path.exists():
        path.unlink()
    if path.parent.name.startswith("sy-duel-qa-") and path.parent.exists() and not any(path.parent.iterdir()):
        path.parent.rmdir()
    STATE.unlink()
    print(f"deleted {len(state['users'])} QA pilot(s) and their sign-in file")


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "create" and set(sys.argv[3:]) <= set(ROLES):
        create(sys.argv[2], sys.argv[3:])
    elif len(sys.argv) == 2 and sys.argv[1] == "cleanup":
        cleanup()
    else:
        sys.exit(__doc__)
