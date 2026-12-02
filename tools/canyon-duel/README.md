# Canyon duel cloud

One stoppable Windows host runs the cooked game as a `?listen` server for a two-pilot Canyon duel. Only signed-in
pilots get in. A pilot presses **JOIN PLAYTEST** in the hangar. The game calls `POST /duel/ticket` on the existing
pilot API with the pilot's Cognito access token. If the host is stopped, the call wakes it, and the client keeps
polling until the match is up. Then the API returns the host's current address and a ticket that lives 90 seconds and
is valid once, for this host only. The game travels to `<ip>:7777?DuelTicket=<ticket>`, and the server's
`RangeDuelAdmission::Accept` checks the ticket before the pilot is let in. There is no open fallback. A server without
the private key refuses every pilot, and the host will not run a build without the admission code.

| Piece | Where |
| --- | --- |
| Stack: secret, host and roles, firewall, ticket Lambda, route, watchdog | `template.yaml`, `deploy.sh` |
| Ticket and wake API, watchdog | `lambda/duel.py`, tested offline by `test_duel.py` |
| Host launcher (fetched from the bucket at every boot) | `host/Start-DuelServer.ps1` |
| Build staging into the private bucket | `stage_build.py` |
| Operator status, wake, stop and maintenance | `ops.sh` |
| Throwaway QA pilots | `qa_pilots.py` |
| Game side | `Source/MechPrototype/RangeDuelAdmission.*`, `RangeDuelJoin.*`, `RangePilotProfile::RequestDuelTicket`, `RangeHangar.cpp` |

## Tickets

The ticket format is `v1.<sub>.<instance id>.<expires unix>.<nonce>.<callsign b64url>.<mac b64url>`. The MAC is
HMAC-SHA1 over everything before the last dot. UE 5.8 on Windows has no platform SHA-256. The key is a 64-character
Secrets Manager secret. Only the ticket Lambda and the host role can read it. The host passes it to the server through
its environment (`SWITCHYARD_DUEL_VERIFIER`, with `SWITCHYARD_DUEL_AUDIENCE` set to the instance id). It is never on a
command line, in config, on the host disk or in a binary. The server allows 30 seconds of clock skew. It remembers
used nonces until they expire.

## Cost bounds

The host stops itself (`shutdown = stop`) in these cases:
- after 20 minutes with no seated pilot, no live game traffic and no new ticket;
- after 4 hours up;
- when it has no admission-capable build;
- after repeated server exits;
- on any launcher error.

Every 10 minutes the Lambda watchdog also stops a host that has run past the cap or stopped reporting. Pilots can wake
it at most 8 times per rolling day. While it is stopped, only its EBS volume is billed.

## Use

The examples assume `AWS` is a CLI wrapper for an authorized profile and `SWITCHYARD_BUCKET` names the existing
private project bucket.

```bash
tools/canyon-duel/deploy.sh                                     # create or update the stack; keeps the host's image and subnet
python3 tools/canyon-duel/stage_build.py stock <tree>           # optional: upload shared content early
python3 tools/canyon-duel/stage_build.py release <tree> --arguments '<map>?listen -nullrhi -nosound -unattended -DuelHost'
tools/canyon-duel/ops.sh status | wake | stop | maintenance on|off
python3 tools/canyon-duel/qa_pilots.py create <private json path>   # later: qa_pilots.py cleanup
python3 -B -m unittest discover -s tools/canyon-duel -p 'test_*.py'
```

A release becomes current when its `server.json` is written, and that is the last step. A stopped host runs it on its
next wake. A running host reboots into it once nobody is connected.

To inspect the host, use SSM Session Manager. Logs are in `C:\SwitchyardDuel` (`host.log`, and `logs\server-*.log`).
`maintenance on` keeps the server off for one hour after the next boot.

## Collect a hosted bookmark

Use `-DuelBookmarkDir=C:\SwitchyardDuel\DuelBookmarks` in the private server arguments. After a pilot presses **U**, the host uploads its six-second recording to the existing private bucket on its next heartbeat. A failed upload stays on disk for retry. The bucket copy remains available while the instance is stopped. The filename contains the same full ID as the pilots' local files.

```bash
aws s3 ls "s3://$SWITCHYARD_BUCKET/deployments/canyon-duel/bookmarks/"
aws s3 cp "s3://$SWITCHYARD_BUCKET/deployments/canyon-duel/bookmarks/<guid>-server--1.duelclip" ./DuelBookmarks/
python Scripts/Replay-CanyonDuel.py ./DuelBookmarks --open
```

For a scheduled four-pilot match, append `-DuelTeams` to the existing server arguments when staging the release. The host advertises four seats to the ticket service. Omitting the flag restores the two-pilot duel. The stock chassis build uses Canyon network protocol 12. Install matching chassis packs on the host and each client. Release matching clients and host together. Both formats use the same [series and timeout rules](../../docs/canyon-duel.md#match-rules).
