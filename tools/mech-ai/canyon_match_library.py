"""Index complete Canyon arena JSONL traces and retrieve small, evidence-linked windows."""
import argparse
import hashlib
import json
import sqlite3
import sys
from pathlib import Path

SCHEMA = """
CREATE TABLE IF NOT EXISTS matches (
    id TEXT PRIMARY KEY, path TEXT NOT NULL, bytes INTEGER NOT NULL, size INTEGER NOT NULL,
    fixture INTEGER NOT NULL, seed TEXT NOT NULL, a_slot INTEGER NOT NULL, spec_a TEXT NOT NULL,
    spec_b TEXT NOT NULL, seconds REAL NOT NULL, winner TEXT NOT NULL, timeout INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS seats (
    match_id TEXT NOT NULL REFERENCES matches(id), seat INTEGER NOT NULL, team INTEGER NOT NULL,
    fit TEXT NOT NULL, pilot TEXT NOT NULL, alive INTEGER NOT NULL, damage REAL NOT NULL,
    friendly_damage REAL NOT NULL, spot_damage REAL NOT NULL, kills INTEGER NOT NULL,
    takeoffs INTEGER NOT NULL, air_shots INTEGER NOT NULL, covered_returns INTEGER NOT NULL,
    PRIMARY KEY (match_id, seat));
CREATE INDEX IF NOT EXISTS by_fit ON seats(fit, pilot);
CREATE TABLE IF NOT EXISTS events (
    match_id TEXT NOT NULL REFERENCES matches(id), line INTEGER NOT NULL, t REAL NOT NULL,
    kind TEXT NOT NULL, seat INTEGER, other INTEGER, pos INTEGER NOT NULL, bytes INTEGER NOT NULL,
    PRIMARY KEY (match_id, line)) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS by_seat_time ON events(match_id, seat, t);
CREATE INDEX IF NOT EXISTS by_time ON events(match_id, t);
"""

def encode(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":"))

def import_trace(db, source):
    source = source.resolve()
    # Spool offsets in SQLite so one long match never needs a second full copy in memory.
    with source.open("rb") as f, db:
        db.execute("CREATE TEMP TABLE IF NOT EXISTS pending(line,t,kind,seat,other,pos,bytes)")
        db.execute("DELETE FROM pending")
        fingerprint = hashlib.sha256()
        first = result = None
        spawns, totals, batch = {}, {}, []
        offset = 0
        for line, raw in enumerate(f, 1):
            e = json.loads(raw)
            typ, t = e["type"], e["t"]
            if line == 1:
                if typ != "match" or e.get("schema") != 1:
                    raise ValueError(f"{source}: unsupported trace header")
                first = e
            elif typ == "match" or result is not None:
                raise ValueError(f"{source}:{line}: unexpected match boundary")
            if typ == "spawn":
                if e["seat"] in spawns:
                    raise ValueError(f"{source}:{line}: duplicate spawn")
                spawns[e["seat"]] = e
            elif typ == "seat_result":
                if e["seat"] in totals:
                    raise ValueError(f"{source}:{line}: duplicate seat result")
                totals[e["seat"]] = e
            elif typ == "result":
                result = e
            # A seat window includes its own actions plus incoming hits and kills it caused.
            other = e.get("victim") if typ == "hit" else e.get("killer") if typ == "death" else None
            batch.append((line, t, typ, e.get("seat"), other, offset, len(raw)))
            fingerprint.update(raw)
            offset += len(raw)
            if len(batch) == 1024:
                db.executemany("INSERT INTO pending VALUES (?,?,?,?,?,?,?)", batch)
                batch.clear()
        if not first or not result or set(spawns) != set(range(2 * first["size"])) or spawns.keys() != totals.keys():
            raise ValueError(f"{source}: incomplete match or seat totals")
        db.executemany("INSERT INTO pending VALUES (?,?,?,?,?,?,?)", batch)
        key = fingerprint.hexdigest()
        if db.execute("SELECT 1 FROM matches WHERE id=?", (key,)).fetchone():
            db.execute("UPDATE matches SET path=? WHERE id=?", (str(source), key))
            return key
        db.execute("INSERT INTO matches VALUES (?,?,?,?,?,?,?,?,?,?,?,?)",
                   (key, str(source), offset, first["size"], first["fixture"], first["seed"], first["a_slot"],
                    first["spec_a"], first["spec_b"], result["t"], result["winner"], int(result["timeout"])))
        for seat, s in spawns.items():
            r = totals[seat]
            db.execute("INSERT INTO seats VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)",
                       (key, seat, s["team"], s["fit"], s["pilot"], r["alive"], r["damage"], r["friendly_damage"],
                        r["spot_damage"], r["kills"], r["takeoffs"], r["air_shots"], r["covered_returns"]))
        db.execute("INSERT INTO events SELECT ?,line,t,kind,seat,other,pos,bytes FROM pending", (key,))
        return key

def show_window(db, args):
    matches = db.execute("SELECT id,path,bytes,size,seconds FROM matches WHERE substr(id,1,?)=?",
                         (len(args.match), args.match)).fetchall()
    if len(matches) != 1:
        raise ValueError(f"Expected one matching trace, found {len(matches)}")
    key, name, byte_count, size, seconds = matches[0]
    if args.start < 0 or args.end < args.start or args.start > seconds or args.limit < 1:
        raise ValueError("Invalid time window or event limit")
    if args.seat is not None and not 0 <= args.seat < 2 * size:
        raise ValueError("Seat outside match")
    cond = ["match_id=?", "t>=?", "t<=?", "line>?"]
    values = [key, args.start, args.end, args.after]
    if args.seat is not None:
        cond.append("(seat=? OR other=?)")
        values.extend([args.seat, args.seat])
    if args.kind:
        cond.append("kind IN (" + ",".join("?" for _ in args.kind) + ")")
        values.extend(args.kind)
    rows = db.execute("SELECT line,pos,bytes FROM events WHERE " + " AND ".join(cond)
                      + " ORDER BY line LIMIT ?", [*values, args.limit + 1]).fetchall()
    p = Path(name)
    if p.stat().st_size != byte_count:
        raise ValueError("Indexed trace size changed; re-import its current file")
    with p.open("rb") as f:
        fingerprint = hashlib.sha256()
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            fingerprint.update(chunk)
        if fingerprint.hexdigest() != key:
            raise ValueError("Indexed trace changed; re-import the current file before using its offsets")

        def read(row):
            line, pos, count = row
            f.seek(pos)
            return {"line":line, "event":json.loads(f.read(count))}
        context = None
        if args.seat is not None:
            prev = db.execute("SELECT line,pos,bytes FROM events WHERE match_id=? AND seat=? AND kind='decision' AND t<? "
                              "ORDER BY t DESC,line DESC LIMIT 1", (key, args.seat, args.start)).fetchone()
            if prev:
                context = read(prev)
        result = {"trace":name, "id":key, "preceding_decision":context,
                  "events":[read(row) for row in rows[:args.limit]],
                  "next_after":rows[args.limit-1][0] if len(rows)>args.limit else None}
        print(encode(result))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path)
    commands = parser.add_subparsers(dest="action", required=True)
    index = commands.add_parser("index", help="import complete .jsonl files or directory trees")
    index.add_argument("sources", nargs="+", type=Path)
    listing = commands.add_parser("list", help="show matching matches, seat and fit IDs")
    listing.add_argument("--fit", default="", help="case-insensitive substring")
    listing.add_argument("--limit", type=int, default=20)
    window = commands.add_parser("window", help="read original events by match SHA-256 prefix")
    window.add_argument("match")
    window.add_argument("--from", dest="start", type=float, required=True)
    window.add_argument("--to", dest="end", type=float, required=True)
    window.add_argument("--seat", type=int)
    window.add_argument("--kind", action="append")
    window.add_argument("--limit", type=int, default=40)
    window.add_argument("--after", type=int, default=0, help="resume after source line")
    args = parser.parse_args()
    if args.action != "index" and not args.database.is_file():
        parser.error("Database does not exist")
    with sqlite3.connect(args.database) as db:
        db.execute("PRAGMA foreign_keys=ON")
        if args.action == "index":
            db.executescript(SCHEMA)
            for s in args.sources:
                sources = sorted(s.rglob("*.jsonl")) if s.is_dir() else [s]
                for source in sources:
                    print(import_trace(db, source), source)
        elif args.action == "window":
            show_window(db,args)
        else:
            if args.limit < 1:
                parser.error("limit must be positive")
            db.row_factory = sqlite3.Row
            for row in db.execute("SELECT m.id,size,fixture,a_slot,seconds,winner,s.seat,s.team,fit,pilot,damage,covered_returns "
                                  "FROM matches m JOIN seats s ON s.match_id=m.id WHERE instr(lower(fit),lower(?))>0 "
                                  "ORDER BY m.id,s.seat LIMIT ?", (args.fit, args.limit)):
                print(encode(dict(row)))

if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, OSError, sqlite3.Error) as error:
        sys.exit(str(error))
