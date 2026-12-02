#!/usr/bin/env python3
"""Write a short Markdown account of one recorded Canyon match.

    python3 tools/mech-ai/canyon_match_account.py MATCH.jsonl [-o ACCOUNT.md] [--json]
    python3 tools/mech-ai/canyon_match_account.py RECORD_DIR/*.jsonl --out-dir ACCOUNT_DIR [--json]

Input is the arena recorder's JSON Lines (docs/canyon-match-records.md, schema 1), plain or gzipped: one file per match,
flown by scripted or neural pilots. The detailed recorder's optional fields are used when present and their absence is
stated. The account indexes what the trace shows by time, seat and evidence (source line numbers), and puts the
supported and the unremarkable next to the flagged:

    crossing   an advance on a fresh track, with or without a covering ally or a teammate within 150 m
    exposure   a brief direct sight of the focus, with or without a weapon release
    release    a ready gun with a clear lane that stayed unreleased
    reply      a directed burst from a seat in view, with or without return fire inside two seconds
    idle       a nonlight with no release and no spot credit for more than 15 s once the fight has started
    tracking   time without a track, rapid focus changes, releases without own sight, a focus kept until destroyed
    upper      time on surveyed ground at least 50 m high
    ramp       teammates bunched on sloped ground, stopped or moving
    jump       powered flights: no release, airborne release, height shot, covered shot, covered return

Each row carries one of four readings. "negative" matches a flagged pattern with its evidence present, "positive" is the
supported or completed form of the same pattern, "ordinary" is unremarkable, and "ambiguous" means the trace cannot
separate the pattern from a benign explanation; the row then names what is missing.

Every statement is an observation of recorded state. Nothing here says why a pilot acted: a neural seat has no recorded
reason, and none is supplied. A scripted seat's own `reason` label is quoted as a label, for scripted seats only.

Thresholds follow tools/mech-ai/CanyonArenaBehavior.h and CanyonJumpTelemetry.h where those define the measure, so an
account and a --behavior CSV describe the same things. Counts differ: the recorder samples a seat when its focus, sight,
gun readiness or request changes and at least once a second, and the arena samples movement once a second.
"""
from __future__ import annotations

import argparse
import bisect
import json
import math
import statistics
import sys
import zlib
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path

# --- Measures -------------------------------------------------------------------------------------------------------
HOLD_S = 1.5              # a decision sample stands for at most this long; the recorder writes one at least every second
DECISION_S = 1.0 / 6.0    # resolution of focus, sight and readiness changes
ADVANCE_MPS = 3.0         # arena: closing on the tracked focus faster than 3 m/s
FRESH_TRACK_S = 2.0       # arena: the focus was seen within the last two seconds
CROSSING_MIN_M = 40.0     # shorter advances are counted, not indexed
CROSSING_MIN_S = 3.0
UNSUPPORTED_MIN_M = 30.0  # the unsupported part of a crossing that makes it one
UNSUPPORTED_MIN_S = 2.0
BRIEF_MIN_S, BRIEF_MAX_S = 0.3, 12.0  # arena: a completed brief direct-visibility interval
PROMPT_RELEASE_S = 0.5
DRY_CLEAR_S = 2.0         # a dry exposure counts against the seat once a ready gun had a clear lane this long
SLOW_RELEASE_S = 4.0      # recorded matches wait about a second at the median and under 4 s nine times in ten
REPLY_S = 2.0             # arena: return fire within two seconds of a directed burst after two quiet seconds
REACTION_S = 0.25         # a little over the Elite profile's 0.19 s; a quicker answer cannot be a response
IDLE_S = 15.0             # arena: nonlight combat time beyond 15 s without firing or earning spot credit
HOT = 0.85                # heat fraction above which a withheld release is unsurprising
KNOWN_TRACK_S = 8.0       # the gym treats a contact as known for eight seconds after it was last seen
BLIND_MIN_S = 20.0
CHURN_CHANGES, CHURN_WINDOW_S = 4, 5.0
HELD_MIN_S = 5.0
HIGH_FLOOR_M = 50.0       # arena: surveyed ground at least 50 m high
UPPER_MIN_S = 10.0
HEIGHT_EDGE_M = 10.0      # a release from this far above the focus's ground used the height
SLOPE = 0.12              # arena: terrain gradient of at least 0.12
CLUSTER_RADIUS_M = 18.0   # arena: two or more teammates within 18 m and 9 m of height
CLUSTER_DZ_M = 9.0
SLOW_MPS = 2.0            # arena: moved less than 2 m/s
RAMP_MIN_S = 3.0
TRAVERSE_M, TRAVERSE_DZ_M = 20.0, 3.0  # a flight that moved this far or changed floor this much went somewhere
HOP_SERIES, HOP_GAP_S = 3, 3.0         # this many flights without a release, each within 3 s of the last landing
STRETCH_MIN_S = 15.0

MAX_SEATS = 64
TOPICS = ("crossing", "exposure", "release", "reply", "idle", "tracking", "upper", "ramp", "jump")
TITLES = {
    "crossing": "Crossings", "exposure": "Brief exposures", "release": "Release timing", "reply": "Return fire",
    "idle": "Idle guns", "tracking": "Tracking", "upper": "Upper terrain", "ramp": "Ramp clusters", "jump": "Jump shots and landings",
}
READINGS = ("negative", "positive", "ordinary", "ambiguous")
SHOWN = {"negative": 4, "positive": 3, "ordinary": 2, "ambiguous": 2}  # index rows per topic unless --all
JUMP_KINDS = ("takeoff", "land", "air_shot", "height_shot", "covered_shot", "covered_return")
SEATED = {"spawn", "decision", "fire", "hit", "world_impact", "death", "seat_result", *JUMP_KINDS}
KNOWN = SEATED | {"match", "result"}


# --- Reading records ------------------------------------------------------------------------------------------------
def _num(value):
    """A finite number, or None for anything else (absent, null, text, NaN)."""
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        return None
    return float(value)


def _int(value):
    if isinstance(value, bool):
        return None
    if isinstance(value, int):
        return value
    if isinstance(value, float) and math.isfinite(value) and value.is_integer():
        return int(value)
    return None


def _flag(value):
    return value if isinstance(value, bool) else None


def _xyz(value):
    if isinstance(value, dict):
        value = [value.get(axis) for axis in "xyz"]
    if not isinstance(value, (list, tuple)) or len(value) < 2:
        return None
    x, y = _num(value[0]), _num(value[1])
    z = _num(value[2]) if len(value) > 2 else 0.0
    return None if x is None or y is None else (x, y, 0.0 if z is None else z)


def _ids(value):
    """Seat or mount IDs. None means the field was not recorded, which is different from an empty list."""
    if not isinstance(value, list):
        return None
    ids = [_int(item) for item in value]
    return None if None in ids else tuple(ids)


def _pressed(motor):
    held, tapped = _int(motor.get("trigger")), _int(motor.get("tapped"))
    return None if held is None and tapped is None else bool(held or tapped)


def _dist(p, q):
    return math.hypot(p[0] - q[0], p[1] - q[1])


@dataclass(slots=True)
class Sample:
    """One decision record. None always means "not recorded"."""
    line: int
    t: float
    seat: int
    target: int | None = None
    pos: tuple | None = None
    track_pos: tuple | None = None
    range_m: float | None = None
    direct: bool | None = None
    spotted: bool | None = None
    radio_only: bool | None = None
    track_age: float | None = None
    direct_seats: tuple | None = None
    ready: tuple | None = None
    clear: tuple | None = None
    covering: int | None = None
    nearby: int | None = None
    nearest_ally: float | None = None
    heat: float | None = None
    grounded: bool | None = None
    floor: float | None = None
    fuel: float | None = None
    speed: float | None = None
    team_alive: int | None = None
    reason: str | None = None
    motor_mode: str | None = None
    fire_choice: int | None = None
    twisting: bool | None = None
    trigger: bool | None = None  # the motor command held or tapped a weapon group, or called a charged release
    gate: str | None = None      # fire_control: which translator gate the command reached
    aim_rejected: tuple | None = None
    ally_blocked: tuple | None = None
    torso_error: float | None = None  # degrees between that optical axis and the led sightline
    arm_error: float | None = None
    aim_tolerance: float | None = None
    lane_cut: bool = False       # the teammate etiquette check removed every weapon group
    heat_cut: bool = False       # the volley-heat budget removed every weapon group
    torso_yaw: float | None = None
    wanted_yaw: float | None = None
    spot_damage: float | None = None
    lane_hold: float | None = None
    traffic_yield: float | None = None
    high_legs: int | None = None
    hold: float = 0.0  # seconds this sample stands for

    @property
    def sight(self):
        """Own direct sight of the focus. This changes a sample, so it is known to a sixth of a second."""
        if self.direct is not None:
            return self.direct
        return None if self.direct_seats is None else bool(self.direct_seats)

    @property
    def sees_any(self):
        """Own direct sight of any opposing seat. Sight of seats other than the focus is refreshed once a second."""
        if self.direct_seats is not None:
            return bool(self.direct_seats)
        return self.direct

    @property
    def tracked(self):
        return self.target is not None and self.target >= 0


@dataclass(slots=True)
class Event:
    line: int
    t: float
    kind: str
    seat: int
    other: int | None = None  # fire and jump events: target; hit: victim; death: killer
    amount: float = 0.0       # hit: armor and structure removed
    friendly: bool | None = None
    start: bool = True        # fire: a new release, as opposed to a later tick of a burning beam
    airborne: bool | None = None
    mount: int | None = None
    shot_at: tuple | None = None   # land: contacts its unguided airborne releases were aimed at (referee)
    screened: tuple | None = None  # land: those still alive whose eyes have no line to the lander's hull at touchdown


class Series:
    """Samples or events of one seat in time order."""

    def __init__(self):
        self.items, self.times = [], []

    def add(self, item):
        self.items.append(item)
        self.times.append(item.t)

    def between(self, t0, t1):
        return self.items[bisect.bisect_left(self.times, t0):bisect.bisect_right(self.times, t1)]

    def last_before(self, t):
        index = bisect.bisect_right(self.times, t) - 1
        return self.items[index] if index >= 0 else None

    def __len__(self):
        return len(self.items)

    def __iter__(self):
        return iter(self.items)


class Trace:
    """A match as recorded, with whatever was unreadable set aside and listed."""

    def __init__(self, path):
        self.path = Path(path)
        self.problems: list[str] = []   # every unusable line, with its number
        self.notes: list[str] = []      # consistency remarks about usable records
        self.counts: Counter = Counter()
        self.unknown: Counter = Counter()
        self.match: dict = {}
        self.result: dict | None = None
        self.spawn: dict[int, dict] = {}
        self.seat_result: dict[int, dict] = {}
        self.samples: dict[int, Series] = defaultdict(Series)
        self.guided_heads: dict[int, set[str]] = defaultdict(set)
        self.precision_ridge_seats: set[int] = set()
        self.terrain_impacts: Counter = Counter()
        self.fires: dict[int, Series] = defaultdict(Series)
        self.hits_by: dict[int, Series] = defaultdict(Series)
        self.hits_on: dict[int, Series] = defaultdict(Series)
        self.jumps: dict[int, Series] = defaultdict(Series)
        self.all_fires: list[Event] = []
        self.all_hits: list[Event] = []
        self.deaths: list[Event] = []
        self.death: dict[int, Event] = {}
        self.end_t = 0.0
        self.has_header = False
        self._teams: dict[int, int | None] = {}
        self.inferred_teams: set[int] = set()
        self._load()
        self._index()

    # ---- loading
    def _bad(self, line, why):
        self.problems.append(f"L{line}: {why}")

    def _read(self):
        """The file's text. A gzip stream that is cut short or damaged still yields what came before the break."""
        raw = self.path.read_bytes()
        if self.path.suffix != ".gz":
            return raw.decode("utf-8", errors="replace")
        chunks, unpack = [], zlib.decompressobj(wbits=31)
        try:
            for start in range(0, len(raw), 1 << 16):
                piece = raw[start:start + (1 << 16)]
                while piece:
                    chunks.append(unpack.decompress(piece))
                    piece = unpack.unused_data if unpack.eof else b""
                    if unpack.eof and piece:
                        unpack = zlib.decompressobj(wbits=31)  # another gzip member follows
        except zlib.error as error:
            self.notes.append(f"The gzip stream is damaged ({error}); only what came before the break is described.")
        else:
            if not unpack.eof:
                self.notes.append("The gzip stream is cut short; only what came before the break is described.")
        return b"".join(chunks).decode("utf-8", errors="replace")

    @property
    def name(self):
        name = self.path.name
        for suffix in (".gz", ".partial", ".jsonl"):
            name = name.removesuffix(suffix)
        return name

    def _load(self):
        text = self._read()
        lines = text.split("\n")
        final = max((i for i, line in enumerate(lines) if line.strip()), default=-1)
        rows = []
        for i, line in enumerate(lines):
            if not line.strip():
                continue
            n = i + 1
            try:
                rec = json.loads(line, parse_constant=lambda _name: None)
            except (ValueError, RecursionError):
                cut = i == final and not text.endswith("\n")
                self._bad(n, "cut off mid-record; the recorder was interrupted" if cut else "not valid JSON")
                continue
            if not isinstance(rec, dict):
                self._bad(n, "not a JSON object")
                continue
            kind = rec.get("type")
            if not isinstance(kind, str):
                self._bad(n, "no record type")
                continue
            t = _num(rec.get("t"))
            if t is None and kind == "match":
                t = 0.0
            if t is None or t < 0.0:
                self._bad(n, f"{kind} record without a usable time")
                continue
            if kind not in KNOWN:
                self.unknown[kind] += 1
                continue
            if kind in SEATED:
                seat = _int(rec.get("seat"))
                if seat is None or not 0 <= seat < MAX_SEATS:
                    self._bad(n, f"{kind} record without a usable seat")
                    continue
            if kind == "match" and self.has_header:
                self.notes.append(f"L{n} starts a second match; only the first is described.")
                break
            self.has_header |= kind == "match"
            rows.append((t, n, kind, rec))

        late = sum(1 for (t0, *_), (t1, *_) in zip(rows, rows[1:]) if t1 < t0 - 0.5)
        if late:
            self.notes.append(f"{late} records are more than 0.5 s out of time order; they were sorted before analysis.")
        rows.sort(key=lambda row: (row[0], row[1]))
        for t, n, kind, rec in rows:
            self._take(t, n, kind, rec)

    def _take(self, t, n, kind, rec):
        seat = _int(rec.get("seat"))
        if kind == "match":
            self.match = rec
        elif kind == "result":
            self.result = rec
        elif kind == "spawn":
            if seat in self.spawn:
                self.notes.append(f"L{n} repeats the spawn of seat {seat}; the first one is used.")
                return
            self.spawn[seat] = rec
        elif kind == "seat_result":
            self.seat_result[seat] = rec
        elif kind == "decision":
            if rec.get("precision_ridge_control") is True:
                self.precision_ridge_seats.add(seat)
            heads = rec.get("scripted_heads")
            if isinstance(heads, list):
                self.guided_heads[seat].update(h for h in heads if isinstance(h, str))
            self.samples[seat].add(self._sample(t, n, seat, rec))
        elif kind == "fire":
            starts = _num(rec.get("starts"))
            event = Event(n, t, kind, seat, _int(rec.get("target")), start=True if starts is None else starts > 0,
                          airborne=_flag(rec.get("airborne")), mount=_int(rec.get("mount")))
            self.fires[seat].add(event)
            self.all_fires.append(event)
        elif kind == "hit":
            victim, damage = _int(rec.get("victim")), _num(rec.get("damage"))
            if victim is None or damage is None or not 0 <= victim < MAX_SEATS:
                self._bad(n, "hit record without a usable victim or damage")
                return
            event = Event(n, t, kind, seat, victim, damage, _flag(rec.get("friendly")))
            self.hits_by[seat].add(event)
            self.hits_on[victim].add(event)
            self.all_hits.append(event)
        elif kind == "death":
            event = Event(n, t, kind, seat, _int(rec.get("killer")), friendly=_flag(rec.get("friendly")))
            if seat in self.death:
                self.notes.append(f"L{n} repeats the destruction of seat {seat}; the first one is used.")
                return
            self.death[seat] = event
            self.deaths.append(event)
        elif kind == "world_impact":
            self.terrain_impacts[seat] += 1
        elif kind in JUMP_KINDS:
            self.jumps[seat].add(Event(n, t, kind, seat, _int(rec.get("target")), shot_at=_ids(rec.get("air_shot_targets")),
                                       screened=_ids(rec.get("screened_from_shot_targets"))))
        self.counts[kind] += 1
        self.end_t = max(self.end_t, t)

    @staticmethod
    def _sample(t, n, seat, rec):
        request = rec.get("request") if isinstance(rec.get("request"), dict) else {}
        motor = rec.get("motor") if isinstance(rec.get("motor"), dict) else {}
        control = rec.get("fire_control") if isinstance(rec.get("fire_control"), dict) else {}
        reason, mode, gate = rec.get("reason"), rec.get("motor_mode"), control.get("gate")
        groups = [_int(control.get(name)) for name in ("pre_lane_groups", "post_lane_groups", "post_heat_budget_groups")]
        pressed = _pressed(motor)
        if _ids(control.get("charged_release_mounts")):
            pressed = True
        return Sample(
            n, t, seat, target=_int(rec.get("target")), pos=_xyz(rec.get("pos")), track_pos=_xyz(rec.get("track_pos")),
            range_m=_num(rec.get("range_m")), direct=_flag(rec.get("direct")), spotted=_flag(rec.get("spotted")),
            radio_only=_flag(rec.get("radio_only")), track_age=_num(rec.get("track_age_s")),
            direct_seats=_ids(rec.get("direct_seats")), ready=_ids(rec.get("ready_guns")), clear=_ids(rec.get("clear_guns")),
            covering=_int(rec.get("covering_allies")), nearby=_int(rec.get("nearby_allies_150m")),
            nearest_ally=_num(rec.get("nearest_ally_m")), heat=_num(rec.get("heat_frac")), grounded=_flag(rec.get("grounded")),
            floor=_num(rec.get("floor_m")), fuel=_num(rec.get("fuel")), speed=_num(rec.get("speed_mps")),
            team_alive=_int(rec.get("team_alive")), trigger=pressed, gate=gate if isinstance(gate, str) else None,
            aim_rejected=_ids(control.get("aim_rejected_mounts")), ally_blocked=_ids(control.get("ally_blocked_mounts")),
            torso_error=_num(control.get("torso_error_deg")), arm_error=_num(control.get("arm_error_deg")),
            aim_tolerance=_num(control.get("aim_tolerance_deg")),
            lane_cut=bool(groups[0]) and groups[1] == 0, heat_cut=bool(groups[1]) and groups[2] == 0,
            torso_yaw=_num(rec.get("torso_yaw_deg")), wanted_yaw=_num(motor.get("yaw_deg")),
            reason=reason if isinstance(reason, str) else None, motor_mode=mode if isinstance(mode, str) else None,
            fire_choice=_int(request.get("fire_choice")), twisting=_flag(motor.get("twisting")),
            spot_damage=_num(rec.get("spot_damage")), lane_hold=_num(rec.get("lane_hold_s")),
            traffic_yield=_num(rec.get("traffic_yield_s")), high_legs=_int(rec.get("high_route_legs")))

    def _index(self):
        size = _int(self.match.get("size"))
        self.size = size if size and size > 0 else (len(self.spawn) // 2 or None)
        seats = set(self.spawn) | set(self.seat_result)
        for group in (self.samples, self.fires, self.hits_by, self.hits_on, self.jumps):
            seats |= {seat for seat, series in group.items() if len(series)}
        self.seats = sorted(seats)
        for seat in self.seats:
            team = None
            for source in (self.spawn.get(seat), self.seat_result.get(seat)):
                if source and _int(source.get("team")) in (0, 1):
                    team = _int(source.get("team"))
                    break
            if team is None and self.size and seat < 2 * self.size:
                team = 0 if seat < self.size else 1
                self.inferred_teams.add(seat)
            self._teams[seat] = team
        for seat in self.seats:
            series = self.samples[seat]
            stop = self.death[seat].t if seat in self.death else self.end_t
            for sample, following in zip(series.items, series.items[1:] + [None]):
                sample.hold = max(0.0, min((following.t if following else stop) - sample.t, HOLD_S))
        hostile = [hit.t for hit in self.all_hits if hit.friendly is not True and hit.amount > 0.0]
        self.combat_t = min(hostile) if hostile else None
        a_slot = _int(self.match.get("a_slot"))
        self.a_slot = a_slot if a_slot in (0, 1) else None
        self.gauss = {}  # seat -> mounts carrying a Gauss rifle, which has charge and release thresholds of its own
        for seat, spawn in self.spawn.items():
            weapons = spawn.get("weapons") if isinstance(spawn.get("weapons"), list) else []
            self.gauss[seat] = {_int(w.get("mount")) for w in weapons
                                if isinstance(w, dict) and "gauss" in str(w.get("weapon", "")).lower()}

    # ---- who is who
    def team(self, seat):
        return self._teams.get(seat)

    def side(self, team):
        """The controller flying a team: A or B when the header says so."""
        if team is None:
            return "?"
        if self.a_slot is None:
            return f"team {team}"
        return "A" if team == self.a_slot else "B"

    def pilot(self, seat):
        pilot = self.spawn.get(seat, {}).get("pilot")
        return pilot if isinstance(pilot, str) else "unrecorded"

    def scripted(self, seat):
        return self.pilot(seat).startswith("scripted")

    def weight(self, seat):
        weight = self.spawn.get(seat, {}).get("class")
        return weight if isinstance(weight, str) else None

    def who(self, seat):
        return f"{seat} · {self.side(self.team(seat))} · {self.pilot(seat).replace('scripted_', 'scripted ')}"

    def mates(self, seat):
        team = self.team(seat)
        return [] if team is None else [other for other in self.seats if other != seat and self.team(other) == team]

    def foes(self, seat):
        team = self.team(seat)
        return [] if team is None else [other for other in self.seats if self.team(other) == 1 - team]

    def alive(self, seat, t):
        return seat not in self.death or self.death[seat].t > t

    def last_t(self, seat):
        return self.death[seat].t if seat in self.death else self.end_t

    # ---- state at a time
    def state(self, seat, t):
        """The seat's latest sample at t, while it still stands for that moment."""
        sample = self.samples[seat].last_before(t) if seat in self.samples else None
        return sample if sample and t - sample.t <= HOLD_S and self.alive(seat, t) else None

    def pos_at(self, seat, t):
        if seat not in self.samples or not self.alive(seat, t):
            return None
        series = self.samples[seat]
        index = bisect.bisect_right(series.times, t) - 1
        before = series.items[index] if index >= 0 else None
        after = series.items[index + 1] if index + 1 < len(series) else None
        if before and after and before.pos and after.pos and 0.0 < after.t - before.t <= HOLD_S:
            f = (t - before.t) / (after.t - before.t)
            return tuple(a + f * (b - a) for a, b in zip(before.pos, after.pos))
        if before and before.pos and t - before.t <= HOLD_S:
            return before.pos
        if after and after.pos and after.t - t <= HOLD_S:
            return after.pos
        return None

    def seen_by(self, seat, t):
        """Opposing seats whose current sample lists this seat as directly seen. None when no opposing sample covers t."""
        known, seers = False, []
        for foe in self.foes(seat):
            sample = self.state(foe, t)
            if sample is None or sample.direct_seats is None:
                continue
            known = True
            if seat in sample.direct_seats:
                seers.append(foe)
        return seers if known else None

    def most_seen(self, seat, times):
        """The largest number of opposing seats with direct sight of this seat at any of these times, or None if unknown."""
        counts = [len(seers) for seers in (self.seen_by(seat, t) for t in times) if seers is not None]
        return max(counts) if counts else None

    def team_alive(self, sample):
        if sample.team_alive is not None:
            return sample.team_alive
        team = self.team(sample.seat)
        if team is None or not self.spawn:
            return None
        return sum(1 for seat in self.spawn if self.team(seat) == team and self.alive(seat, sample.t))

    def damage_on(self, seat, t0, t1):
        return sum(hit.amount for hit in self.hits_on[seat].between(t0, t1) if hit.friendly is not True) if seat in self.hits_on else 0.0

    def releases(self, seat, t0, t1):
        """New releases by a seat: starts of a volley, stream or beam, not the later ticks of a burning beam."""
        return [fire for fire in self.fires[seat].between(t0, t1) if fire.start] if seat in self.fires else []

    def labels(self, seat, samples):
        """Recorded labels over these samples, by time: the scripted pilot's reason, for scripted seats, and the motor layer's mode."""
        parts = []
        fields = (("reason", "scripted reason"),) if self.scripted(seat) else ()
        for name, title in fields + (("motor_mode", "motor layer"),):
            share = Counter()
            for sample in samples:
                if getattr(sample, name) is not None:
                    share[getattr(sample, name)] += max(sample.hold, 1.e-3)
            total = sum(share.values())
            if total:
                parts.append(f"{title} " + ", ".join(f"`{label}` {100 * part / total:.0f}%" for label, part in share.most_common(2)
                                                     if part >= 0.005 * total))
        return "; ".join(parts)


# --- Incidents ------------------------------------------------------------------------------------------------------
@dataclass
class Incident:
    topic: str
    reading: str
    t: float
    t_end: float
    seat: int
    text: str
    evidence: str
    weight: float = 0.0
    number: int = 0  # position in the printed index, 0 when left out of it


@dataclass
class Finding:
    topic: str
    incidents: list = field(default_factory=list)
    stats: list = field(default_factory=list)  # what the whole match shows on this topic
    gaps: list = field(default_factory=list)   # what the trace cannot show on this topic

    def add(self, reading, t, t_end, seat, text, evidence, weight=0.0):
        self.incidents.append(Incident(self.topic, reading, t, max(t, t_end), seat, text, evidence, weight))


def _lines(*items):
    numbers = sorted({item if isinstance(item, int) else item.line for item in items if item is not None})
    if not numbers:
        return "no lines"
    return f"L{numbers[0]}" if len(numbers) == 1 else f"L{numbers[0]}–L{numbers[-1]}"


def _pct(part, whole):
    return f"{100.0 * part / whole:.0f}%" if whole else "n/a"


def _mounts(samples, name):
    return ",".join(str(mount) for mount in sorted({mount for sample in samples for mount in (getattr(sample, name) or ())}))


# ---- crossings
@dataclass
class _Step:
    a: Sample
    b: Sample
    dt: float
    closed: float
    basis: str


def topic_crossing(tr):
    found = Finding("crossing")
    steps_n, bare_n, bases = Counter(), Counter(), Counter()
    placed = tracked = lights = 0
    teams = set()
    for seat in tr.seats:
        samples = tr.samples[seat].items
        placed += any(sample.pos for sample in samples)
        tracked += any(sample.track_age is not None for sample in samples)
        if tr.weight(seat) == "light":
            lights += 1
            continue
        if samples and tr.team(seat) is not None:
            teams.add(tr.team(seat))
        steps = []
        for a, b in zip(samples, samples[1:]):
            dt = b.t - a.t
            if not 0.0 < dt <= HOLD_S or not b.tracked or a.target != b.target or not a.pos or not b.pos:
                continue
            if b.track_age is None or b.track_age > FRESH_TRACK_S:
                continue
            goal, basis = b.track_pos, "track_pos"
            if goal is None:
                goal, basis = tr.pos_at(b.target, b.t), "the focus's own position"
            if goal is not None:
                closed = _dist(goal, a.pos) - _dist(goal, b.pos)
            elif a.range_m is not None and b.range_m is not None:
                closed, basis = a.range_m - b.range_m, "range_m alone, which also shrinks when the focus approaches"
            else:
                continue
            if closed <= ADVANCE_MPS * dt:
                continue
            steps.append(_Step(a, b, dt, closed, basis))
            steps_n[tr.team(seat)] += 1
            bare_n[tr.team(seat)] += b.covering == 0 and b.nearby == 0 and tr.team_alive(b) != 1
        run = []
        for step in steps + [None]:
            if run and (step is None or step.a.t - run[-1].b.t > 2.0):
                _crossing(tr, found, seat, run, bases)
                run = []
            if step:
                run.append(step)

    if not placed:
        found.gaps.append("No decision sample carries a position, so advances cannot be measured.")
    elif not tracked:
        found.stats.append("No seat ever held a track on a focus, so there was no advance on one to measure.")
    else:
        for team in sorted(teams):
            steps, bare = steps_n[team], bare_n[team]
            found.stats.append(f"{tr.side(team)}: {steps} sampled advance steps by nonlights on a fresh track; {bare} "
                               f"({_pct(bare, steps)}) with a teammate alive, no covering ally and none within 150 m.")
    if lights:
        found.stats.append(f"{_plural(lights, 'light seat')} left out, as in the arena measure.")
    if bases and set(bases) != {"track_pos"}:
        found.gaps.append("Closure was measured against " + " / ".join(sorted(bases)) + " because `track_pos` is absent; "
                          "the pilot's own delayed track can differ from that by its age times the focus's speed.")
    return found


def _crossing(tr, found, seat, steps, bases):
    t0, t1 = steps[0].a.t, steps[-1].b.t
    closed, moving = sum(step.closed for step in steps), sum(step.dt for step in steps)
    if closed < CROSSING_MIN_M or t1 - t0 < CROSSING_MIN_S:
        return
    bases.update(step.basis for step in steps)
    foci = list(dict.fromkeys(step.b.target for step in steps))
    focus = str(foci[0]) if len(foci) == 1 else ", ".join(map(str, foci)) + " in turn"
    unknown = [step for step in steps if step.b.covering is None or step.b.nearby is None]
    bare = [step for step in steps if step.b.covering == 0 and step.b.nearby == 0]
    alone = [step for step in bare if tr.team_alive(step.b) == 1]
    bare = [step for step in bare if tr.team_alive(step.b) != 1]
    covered = sum(step.dt for step in steps if step.b.covering)
    taken = tr.damage_on(seat, t0, t1 + 3.0)
    lost = seat in tr.death and t0 <= tr.death[seat].t <= t1 + 5.0
    head = f"Closed {closed:.0f} m on seat{'s' if len(foci) > 1 else ''} {focus} in {t1 - t0:.1f} s"
    tail = f" Took {taken:.0f} damage during it and the 3 s after." if taken >= 1.0 else " No hit taken during it or the 3 s after."
    if lost:
        tail += f" Destroyed at {tr.death[seat].t:.1f}."
    span = _lines(steps[0].a, steps[-1].b)
    bare_m, bare_s = sum(step.closed for step in bare), sum(step.dt for step in bare)
    if bare_m >= UNSUPPORTED_MIN_M and bare_s >= UNSUPPORTED_MIN_S:
        seen = tr.most_seen(seat, [step.b.t for step in bare])
        alive = sorted({tr.team_alive(step.b) for step in bare if tr.team_alive(step.b) is not None})
        alive = f", {alive[0]}–{alive[-1]} of its team alive" if len(alive) > 1 else f", {alive[0]} of its team alive" if alive else ""
        text = f"{head}. For {bare_s:.1f} s and {bare_m:.0f} m of it: no covering ally, no teammate within 150 m{alive}."
        evidence = f"{span}; covering_allies=0 and nearby_allies_150m=0 on {_lines(bare[0].b, bare[-1].b)}"
        if seen or taken >= 1.0:
            sight = f" Up to {seen} opposing seats had direct sight of it." if seen else ""
            found.add("negative", t0, t1, seat, text + sight + tail, evidence + "; opposing `direct_seats`", bare_m + taken)
        else:
            why = ("No opposing seat had direct sight of it in any sample" if seen is not None
                   else "Opposing sight of it is not recorded for that span")
            found.add("ambiguous", t0, t1, seat, f"{text} {why} and it took no hit: unsupported by the arena measure, unexposed as far as "
                      "the trace shows.", evidence + "; opposing `direct_seats`", bare_m)
    elif sum(step.dt for step in alone) >= 0.5 * moving:
        found.add("ordinary", t0, t1, seat, f"{head} as the last living seat of its team, so no teammate could cover it.{tail}",
                  f"{span}; team_alive=1", closed)
    elif sum(step.dt for step in unknown) >= 0.5 * moving:
        found.add("ambiguous", t0, t1, seat, f"{head}. `covering_allies` or `nearby_allies_150m` is missing for most of it, so support "
                  f"cannot be read.{tail}", span, closed)
    elif covered >= 0.8 * moving:
        most = max(step.b.covering for step in steps if step.b.covering)
        found.add("positive", t0, t1, seat, f"{head} with a covering ally recorded for {_pct(covered, moving)} of the advance "
                  f"(up to {most}).{tail}", f"{span}; covering_allies≥1", closed)
    else:
        found.add("ordinary", t0, t1, seat, f"{head} with a teammate within 150 m; a covering ally recorded for "
                  f"{_pct(covered, moving)} of the advance.{tail}", f"{span}; nearby_allies_150m, covering_allies", closed)


# ---- brief exposures and release timing
def _runs(samples, test):
    """Maximal runs of consecutive samples passing a test, as (first index, last index, closed).

    A run is closed when the next sample follows without a gap and fails the test; its end time is then known. An open
    run ran into a gap, a destruction or the end of the trace.
    """
    index, count = 0, len(samples)
    while index < count:
        if not test(samples[index]):
            index += 1
            continue
        last = index
        while last + 1 < count and test(samples[last + 1]) and samples[last + 1].t - samples[last].t <= HOLD_S:
            last += 1
        closed = last + 1 < count and samples[last + 1].t - samples[last].t <= HOLD_S
        yield index, last, closed
        index = last + 1


def topic_exposure(tr):
    exposure, release = Finding("exposure"), Finding("release")
    kinds = defaultdict(Counter)
    delays = defaultdict(list)
    stuck = Counter()
    recorded = gunless = 0
    armed = set()
    for seat in tr.seats:
        samples = tr.samples[seat].items
        if not samples:
            continue
        recorded += any(sample.sight is not None for sample in samples)
        if not any(sample.ready for sample in samples):
            gunless += any(sample.ready is not None for sample in samples)
            continue
        team, described = tr.team(seat), []
        if team is not None:
            armed.add(team)
        for first, last, closed in _runs(samples, lambda sample: sample.sight is True):
            starts_known = first > 0 and samples[first - 1].sight is False and samples[first].t - samples[first - 1].t <= HOLD_S
            if not closed or samples[last + 1].sight is not False or not starts_known:
                kinds[team]["open"] += 1
                continue
            window, t0, t1 = samples[first:last + 1], samples[first].t, samples[last + 1].t
            if not BRIEF_MIN_S <= t1 - t0 <= BRIEF_MAX_S:
                kinds[team]["long" if t1 - t0 > BRIEF_MAX_S else "flicker"] += 1
                continue
            kinds[team]["brief"] += 1
            fired = tr.fires[seat].between(t0, t1 + 0.05) if seat in tr.fires else []
            focus = Counter(sample.target for sample in window).most_common(1)[0][0]
            head = f"Direct sight of its focus, seat {focus}, for {t1 - t0:.1f} s"
            span = _lines(window[0], samples[last + 1])
            clear = [sample for sample in window if sample.clear]
            clear_s = sum(min(sample.hold, t1 - sample.t) for sample in clear)
            heat = max((sample.heat for sample in window if sample.heat is not None), default=None)
            held = _delta(window + [samples[last + 1]], "lane_hold")
            extra = "; ".join(part for part in (
                f"heat_frac up to {heat:.2f}" if heat is not None else "",
                f"lane_hold_s rose {held:.1f}" if held else "", tr.labels(seat, window)) if part)
            if fired:
                kinds[team]["released"] += 1
                new = [fire for fire in fired if fire.start] or fired
                if clear and new[0].t >= clear[0].t - 1.e-6 and new[0].t - clear[0].t <= PROMPT_RELEASE_S:
                    exposure.add("positive", t0, t1, seat, f"{head}; first release {new[0].t - clear[0].t:.2f} s after a ready gun first "
                                 "had a clear lane.", f"{span}; fire {_lines(new[0])}; clear_guns [{_mounts(clear, 'clear')}]", 1.0 / (t1 - t0))
                else:
                    exposure.add("ordinary", t0, t1, seat, f"{head} with a release during it.", f"{span}; fire {_lines(new[0])}", t1 - t0)
                continue
            described.append((t0, t1))
            if all(sample.ready is None for sample in window):
                kinds[team]["dry, readiness unrecorded"] += 1
                exposure.add("ambiguous", t0, t1, seat, f"{head}; no release. Gun readiness is not recorded for it.", span, t1 - t0)
            elif clear_s >= DRY_CLEAR_S:
                kinds[team][f"dry with a clear ready gun for {DRY_CLEAR_S:.0f} s or more"] += 1
                reading, why, control = _withheld(tr, window, heat, held)
                exposure.add(reading, t0, t1, seat,
                             f"{head}; a ready gun had a clear lane for {clear_s:.1f} s of it and no release was recorded.{why}",
                             f"{span}; clear_guns [{_mounts(clear, 'clear')}]; no fire record" + "".join(
                                 f"; {part}" for part in (control, extra) if part), clear_s)
            elif clear:
                kinds[team][f"dry, clear lane under {DRY_CLEAR_S:.0f} s"] += 1
                exposure.add("ambiguous", t0, t1, seat, f"{head}; a ready gun had a clear lane for {clear_s:.1f} s of it and no release "
                             f"was recorded. Releases in recorded matches often come that long after a lane clears, so the line may "
                             "simply have closed first.", f"{span}; clear_guns [{_mounts(clear, 'clear')}]", clear_s)
            elif any(sample.ready for sample in window):
                kinds[team]["dry, muzzles screened"] += 1
                exposure.add("negative" if t1 - t0 >= 1.0 else "ambiguous", t0, t1, seat,
                             f"{head}; ready guns had no terrain-clear muzzle lane in any sample and no release was recorded.",
                             f"{span}; ready_guns [{_mounts(window, 'ready')}], clear_guns []{'; ' + extra if extra else ''}", t1 - t0)
            else:
                kinds[team]["dry, no ready gun"] += 1
                exposure.add("ambiguous", t0, t1, seat, f"{head}; no unguided gun was ready and in range in any sample, so nothing "
                             "could be released. The arena counts this as a dry exposure.",
                             f"{span}; ready_guns []{'; ' + extra if extra else ''}", t1 - t0)

        # Every spell inside a continuous clear-lane run with no new release: up to the first one, between two, after the last.
        for first, last, closed in _runs(samples, lambda sample: bool(sample.clear)):
            run, start = samples[first:last + 1], samples[first].t
            stop = samples[last + 1].t if closed else samples[last].t + min(samples[last].hold, DECISION_S)
            new = tr.releases(seat, start, stop + 0.2)
            if new:
                delays[team].append(new[0].t - start)
            marks = [start] + [fire.t for fire in new if fire.t < stop] + [stop]
            for index, (t0, t1) in enumerate(zip(marks, marks[1:])):
                waited = t1 - t0
                if waited < SLOW_RELEASE_S:
                    continue
                stuck[team] += 1
                if any(t0 < b and a < t1 for a, b in described):
                    continue  # already indexed as a dry brief exposure
                window = [sample for sample in run if sample.t + sample.hold > t0 and sample.t < t1]
                heat = max((sample.heat for sample in window if sample.heat is not None), default=None)
                held = _delta(window, "lane_hold")
                whole = max(1.e-9, sum(sample.hold for sample in window))
                twisting = sum(sample.hold for sample in window if sample.twisting) / whole
                pressed = sum(sample.hold for sample in window if sample.trigger) / whole
                choices = Counter(sample.fire_choice for sample in window if sample.fire_choice is not None).most_common(1)
                extra = "; ".join(part for part in (
                    f"heat_frac up to {heat:.2f}" if heat is not None else "", f"motor trigger set {100 * pressed:.0f}% of it",
                    f"twisting {100 * twisting:.0f}%", f"fire_choice mostly {choices[0][0]}" if choices else "",
                    f"lane_hold_s rose {held:.1f}" if held else "", tr.labels(seat, window)) if part)
                reading, why, control = _withheld(tr, window, heat, held, twisting)
                ended = index + 1 < len(marks) - 1
                if index == 0:
                    what = (f"first new release {waited:.1f} s after a ready gun first had a clear lane" if ended
                            else f"a ready gun kept a clear lane for {waited:.1f} s with no new release in that span")
                else:
                    what = (f"a ready gun kept a clear lane for {waited:.1f} s after a release at {t0:.1f}, "
                            + ("until the next one" if ended else "with no further release in that span"))
                foci = sorted({sample.target for sample in window})
                where = f"seat {foci[0]}" if len(foci) == 1 else "seats " + ", ".join(map(str, foci)) + " in turn"
                release.add(reading, t0, t1, seat, f"With direct sight of {where}: {what}.{why}",
                            f"{_lines(window[0], window[-1])}; clear_guns [{_mounts(window, 'clear')}]" + "".join(
                                f"; {part}" for part in (control, extra) if part), waited)

    if not recorded:
        exposure.gaps.append("No decision sample records sight, so exposures cannot be found.")
        release.gaps.append("No decision sample records sight or gun readiness.")
    for team in sorted(armed):
        k = kinds[team]
        dry = ", ".join(f"{count} {name}" for name, count in sorted(k.items()) if name.startswith("dry"))
        exposure.stats.append(f"{tr.side(team)}: {_plural(k['brief'], 'brief exposure')} (0.3–12 s of sight on the focus)" + (
            f"; {k['released']} with a release ({_pct(k['released'], k['brief'])})" if k["brief"] else "") + (f"; {dry}." if dry else "."))
        d = delays[team]
        release.stats.append(f"{tr.side(team)}: {_plural(len(d), 'clear-lane span')} with a new release" + (
            f"; median wait {statistics.median(d):.2f} s, {_pct(sum(1 for x in d if x <= PROMPT_RELEASE_S), len(d))} within "
            f"{PROMPT_RELEASE_S} s" if d else "") + f"; {_plural(stuck[team], 'spell')} of {SLOW_RELEASE_S:.0f} s or more on a clear "
            "lane without a new release.")
    if gunless:
        exposure.stats.append(f"{_plural(gunless, 'seat')} never listed a ready unguided gun and {'is' if gunless == 1 else 'are'} left out.")
    exposure.gaps.append("Either seat can open or close a line of sight; the trace does not say which one moved.")
    if any(sample.gate is not None for series in tr.samples.values() for sample in series):
        release.gaps.append("`fire_control` is the command translator's own record of the gate a command reached. It is quoted "
                            "as the mechanism that stopped a release, for scripted and neural seats alike. A Gauss rifle is never "
                            "listed in `aim_rejected_mounts`: its charge and release thresholds are not in the trace, so a Gauss "
                            "mount that passed every recorded check and still sent no trigger is reported as waiting on them.")
    else:
        release.gaps.append("This trace has no `fire_control`, so aim alignment is unknown. A gun can be ready with a clear muzzle "
                            "lane while the aim is still settling on a moving focus, and a Gauss rifle needs its charge time; both "
                            "read as waiting here. `motor trigger set` tells a command that was given without an emission from one "
                            "that was not given.")
    return exposure, release


def _held(tr, seat, t0, t1, test):
    """Seconds within [t0, t1] during which the seat's standing sample passes a test."""
    total = 0.0
    for sample in tr.samples[seat].between(t0 - HOLD_S, t1) if seat in tr.samples else []:
        if test(sample):
            total += max(0.0, min(sample.t + sample.hold, t1) - max(sample.t, t0))
    return total


def _plural(count, noun):
    return f"{count} {noun}" + ("" if count == 1 else "s")


AIM, ALLY, BUDGET = "aim outside tolerance on every clear mount", "a teammate across every clear mount", "the volley-heat budget"
GAUSS = "a Gauss rifle short of its own charge and release thresholds, with any other clear mount outside aim tolerance"
BENIGN = {ALLY, BUDGET, "the teammate etiquette check", "gate `heat_ceiling`", "gate `reactor_offline`"}
REQUESTED = {"gate `hold`", "gate `escape`", "gate `twisting`"}


def _stopped_by(tr, sample):
    """Why the command translator sent no trigger while a ready gun had a clear lane, as it recorded it. None when unrecorded."""
    if sample.gate is None or sample.trigger or not sample.clear:
        return None
    if sample.gate != "checked_mounts":
        return f"gate `{sample.gate}`"
    clear, aim, ally = set(sample.clear), set(sample.aim_rejected or ()), set(sample.ally_blocked or ())
    if clear <= aim:
        return AIM
    if clear <= ally:
        return ALLY
    if clear <= aim | ally:
        return "aim or a teammate on every clear mount"
    if sample.lane_cut:
        return "the teammate etiquette check"
    if sample.heat_cut:
        return BUDGET
    if clear - aim - ally <= tr.gauss.get(sample.seat, set()):
        return GAUSS  # the ordinary aim check does not list a Gauss mount; it waits on thresholds the trace does not carry
    return "another mount condition"


def _fire_control(tr, window):
    """(evidence text, leading cause, its share) for the untriggered clear-lane samples of a window; ("", None, 0) if unrecorded."""
    causes, torso, arm, tolerances, offsets = Counter(), [], [], [], []
    for sample in window:
        cause = _stopped_by(tr, sample)
        if cause is None:
            continue
        causes[cause] += max(sample.hold, 1.e-3)
        if cause in (AIM, GAUSS) and sample.torso_error is not None and sample.arm_error is not None:
            torso.append(sample.torso_error)
            arm.append(sample.arm_error)
            if sample.aim_tolerance is not None:
                tolerances.append(sample.aim_tolerance)
            if sample.torso_yaw is not None and sample.wanted_yaw is not None:
                offsets.append(abs(sample.wanted_yaw - sample.torso_yaw))
    total = sum(causes.values())
    if not total:
        return "", None, 0.0
    text = "fire_control: " + ", ".join(f"{cause} {100 * part / total:.0f}%" for cause, part in causes.most_common(3))
    if torso:
        text += f"; median error torso {statistics.median(torso):.1f}°, arm {statistics.median(arm):.1f}°"
        if tolerances:
            text += f", tolerance {statistics.median(tolerances):.2f}°"
        if offsets and statistics.median(offsets) >= 5.0:
            text += f"; torso yaw {statistics.median(offsets):.0f}° short of the commanded yaw at the median"
    cause, part = causes.most_common(1)[0]
    return text, cause, part / total


def _withheld(tr, window, heat, lane_hold, twisting=0.0):
    """(reading, sentence, evidence) for a clear ready gun that stayed unreleased over these samples.

    With the translator's gate recorded, the leading gate decides: aim off the sightline is the flagged pattern itself, a
    safety interlock is ordinary, and a request that suppresses fire is left open. Without it, only heat, a lane hold or
    a torso twist can be seen, and each makes the row ambiguous.
    """
    control, cause, share = _fire_control(tr, window)
    if cause is None:
        hot = heat is not None and heat >= HOT
        if hot or lane_hold >= 0.2 or twisting >= 0.5:
            parts = [name for name, on in (("heat near the ceiling", hot), ("a friendly-lane hold", lane_hold >= 0.2),
                                           ("a torso twist", twisting >= 0.5)) if on]
            return "ambiguous", f" Recorded during it: {', '.join(parts)}.", control
        return "negative", "", control
    of_it = f"{100 * share:.0f}% of the untriggered samples"
    if cause in BENIGN:
        return "ordinary", f" The command translator recorded {cause.replace('gate ', 'its ')} for {of_it}.", control
    if cause in REQUESTED:
        return "ambiguous", (f" The command translator recorded {cause.replace('gate ', 'its ')} gate for {of_it}: the request itself "
                             "suppressed fire, and the trace cannot say whether that cost anything."), control
    return "negative", f" The command translator recorded {cause} for {of_it}.", control


def _delta(samples, name):
    values = [getattr(sample, name) for sample in samples if getattr(sample, name) is not None]
    return max(0.0, values[-1] - values[0]) if len(values) > 1 else 0.0


# ---- return fire
def _interval(t):
    """The 6 Hz decision interval an emission belongs to. The arena needs return fire to come in a later one."""
    return math.ceil(t / DECISION_S - 1.e-6)


def topic_reply(tr):
    found = Finding("reply")
    last_in, pending, beams = {}, {}, {}
    windows, answered, by_beam, gun_ready = Counter(), Counter(), Counter(), Counter()
    delays = defaultdict(list)

    def close(key, opened, by=None):
        seat, foe = key
        team = tr.team(seat)
        beam = beams.pop(key, None)
        if by is not None:
            answered[team] += 1
            delays[team].append(by.t - opened.t)
            text = f"Seat {foe} released on it while in its direct sight; a new release on seat {foe} followed {by.t - opened.t:.2f} s later"
            evidence = f"incoming {_lines(opened)}, outgoing {_lines(by)}"
            if by.t - opened.t < REACTION_S:
                found.add("ordinary", opened.t, by.t, seat, f"{text}, sooner than a pilot's reaction time, so the two releases may be "
                          "unrelated. The arena counts it as return fire.", evidence, by.t - opened.t)
            else:
                found.add("positive", opened.t, by.t, seat, f"{text}.", evidence, 1.0 / (by.t - opened.t))
        elif beam is not None:
            answered[team] += 1
            by_beam[team] += 1
        elif not tr.alive(seat, opened.t + REPLY_S):
            windows[team] -= 1  # destroyed inside the window: not an opportunity
        else:
            on_shooter = lambda s: s.target == foe and bool(s.clear)
            clear_s = _held(tr, seat, opened.t, opened.t + REPLY_S, on_shooter)
            if clear_s >= 0.5 * REPLY_S:
                mine = [s for s in tr.samples[seat].between(opened.t - HOLD_S, opened.t + REPLY_S) if on_shooter(s)]
                gun_ready[team] += 1
                found.add("negative", opened.t, opened.t + REPLY_S, seat, f"Seat {foe} released on it while in its direct sight; no "
                          f"release on seat {foe} followed within {REPLY_S:.0f} s although a ready gun had a clear lane on it for "
                          f"{clear_s:.1f} s of them.",
                          f"incoming {_lines(opened)}; clear_guns [{_mounts(mine, 'clear')}] on {_lines(mine[0], mine[-1])}", clear_s)

    for fire in tr.all_fires:
        for key in [key for key, opened in pending.items() if fire.t - opened.t > REPLY_S + 1.e-7]:
            close(key, pending.pop(key))
        shooter, target = fire.seat, fire.other
        if target is None or target < 0 or tr.team(shooter) is None or tr.team(target) != 1 - tr.team(shooter):
            continue
        mine = tr.state(shooter, fire.t)
        key = (shooter, target)
        if (key in pending and _interval(fire.t) > _interval(pending[key].t) and mine and mine.direct_seats
                and target in mine.direct_seats):
            if fire.start:
                close(key, pending.pop(key), fire)
            else:
                beams.setdefault(key, fire)  # a beam lit before the burst is still burning; keep waiting for a new release
        theirs = tr.state(target, fire.t)
        if theirs and theirs.direct_seats and shooter in theirs.direct_seats:
            key = (target, shooter)
            if fire.t - last_in.get(key, -100.0) > REPLY_S + 1.e-7:
                windows[tr.team(target)] += 1
                pending[key] = fire
            last_in[key] = fire.t
    for key, opened in pending.items():
        if tr.end_t - opened.t > REPLY_S:
            close(key, opened)
        else:
            windows[tr.team(key[0])] -= 1

    for team in (0, 1):
        if windows[team] > 0:
            median = f", median {statistics.median(delays[team]):.2f} s" if delays[team] else ""
            found.stats.append(f"{tr.side(team)}: {windows[team]} directed bursts from a seat in view after 2 s of quiet. Return fire "
                               f"within 2 s on {answered[team]} ({_pct(answered[team], windows[team])}): {answered[team] - by_beam[team]} "
                               f"by a new release{median}, {by_beam[team]} only by a beam that was already burning. Of the "
                               f"{windows[team] - answered[team]} without, {gun_ready[team]} had a ready gun with a clear lane on the "
                               "shooter for at least half the window.")
    if not tr.all_fires:
        found.gaps.append("No fire records.")
    elif not any(windows[team] > 0 for team in (0, 1)):
        found.stats.append("No seat was released on by a seat it had in direct sight after two quiet seconds.")
    found.gaps.append("Most guns recycle in more than two seconds, so a burst without return fire is indexed only when a ready gun "
                      "had a clear lane on the shooter for at least half the window. The arena's rate counts an already burning beam "
                      "as return fire; the index does not.")
    return found


# ---- idle guns
def topic_idle(tr):
    found = Finding("idle")
    if tr.combat_t is None:
        found.gaps.append("No hostile hit is recorded, so the fight never started by the arena's definition and idle time is not counted.")
        return found
    combat, dry = Counter(), Counter()
    spot_timed = True
    for seat in tr.seats:
        if tr.weight(seat) == "light" or not len(tr.samples[seat]):
            continue
        samples, stop, team = tr.samples[seat].items, tr.last_t(seat), tr.team(seat)
        if stop <= tr.combat_t:
            continue
        combat[team] += stop - tr.combat_t
        active = [fire.t for fire in tr.fires[seat].items] if seat in tr.fires else []
        timed = all(sample.spot_damage is not None for sample in samples)
        if timed:
            active += [b.t for a, b in zip(samples, samples[1:]) if b.spot_damage > a.spot_damage + 1.e-9]
        total_spot = _num(tr.seat_result.get(seat, {}).get("spot_damage"))
        verified = timed or total_spot == 0.0
        spot_timed &= timed
        marks = [tr.combat_t] + sorted(t for t in active if t > tr.combat_t) + [stop]
        for t0, t1 in zip(marks, marks[1:]):
            if t1 - t0 <= IDLE_S:
                continue
            dry[team] += t1 - t0 - IDLE_S
            window = [sample for sample in tr.samples[seat].between(t0, t1)]
            held = sum(sample.hold for sample in window) or 1.e-9
            share = lambda test: 100.0 * sum(sample.hold for sample in window if test(sample)) / held
            moved = sum(_dist(a.pos, b.pos) for a, b in zip(window, window[1:]) if a.pos and b.pos)
            state = (f"no track {share(lambda s: not s.tracked or s.track_age is None):.0f}%, direct sight of focus "
                     f"{share(lambda s: s.sight is True):.0f}%, ready gun {share(lambda s: bool(s.ready)):.0f}%, clear ready gun "
                     f"{share(lambda s: bool(s.clear)):.0f}%; moved {moved:.0f} m")
            ends = "its destruction" if t1 == stop and seat in tr.death else "the end of the match" if t1 == stop else "its next release or spot credit"
            text = (f"No release{' or spot credit' if timed else ''} for {t1 - t0:.1f} s, from {t0:.1f} to {ends}; "
                    f"{t1 - t0 - IDLE_S:.1f} s beyond the 15 s allowance. Sampled state: {state}.")
            evidence = f"{_lines(window[0], window[-1]) if window else 'no samples'}; no fire record in the span"
            labels = tr.labels(seat, window)
            if labels:
                evidence += "; " + labels
            if verified:
                found.add("negative", t0, t1, seat, text, evidence + ("; spot_damage flat" if timed else "; seat_result spot_damage 0"), t1 - t0)
            else:
                credit = (f"it earned {total_spot:.0f} spot credit in the match, at times this trace does not give" if total_spot
                          else "this trace records neither its total nor its timing")
                found.add("ambiguous", t0, t1, seat, f"{text} The arena also counts spot credit as activity; {credit}.", evidence, t1 - t0)
    for team in (0, 1):
        if combat[team]:
            found.stats.append(f"{tr.side(team)}: {dry[team]:.0f} of {combat[team]:.0f} nonlight seat-seconds after first damage "
                               f"({_pct(dry[team], combat[team])}) lay more than 15 s after that seat's last release"
                               f"{' or spot credit' if spot_timed else ''}.")
    if not spot_timed:
        found.gaps.append("Decision samples carry no running `spot_damage`, so when a seat earned spot credit is unknown; a stretch "
                          "is called idle outright only for a seat whose match total is zero.")
    found.gaps.append("Weapon loss is not recorded: a seat with every gun destroyed reads the same as one that kept them.")
    return found


# ---- tracking
def topic_tracking(tr):
    found = Finding("tracking")
    shares = defaultdict(Counter)
    on_focus = defaultdict(Counter)
    first_sight, flips = {}, []
    for seat in tr.seats:
        samples, team = tr.samples[seat].items, tr.team(seat)
        if not samples:
            continue
        first_sight[seat] = next((sample.t for sample in samples if sample.sees_any), None)
        for sample in samples:
            if sample.sight is None:
                continue
            state = ("direct sight" if sample.sight else "no track" if not sample.tracked or sample.track_age is None
                     else "ally spot" if sample.spotted else "fresh track" if sample.track_age <= FRESH_TRACK_S else "stale track")
            shares[team][state] += sample.hold

        # no sight of anyone and no known track, after having had sight
        def blind(sample):
            return sample.sees_any is False and (not sample.tracked or sample.track_age is None or sample.track_age > KNOWN_TRACK_S)
        for first, last, _closed in _runs(samples, blind):
            t0, t1 = samples[first].t, samples[last].t + samples[last].hold
            if t1 - t0 < BLIND_MIN_S or first_sight[seat] is None or t0 < first_sight[seat]:
                continue
            window = samples[first:last + 1]
            with_sight = sum(sample.hold for sample in window
                             if any((other := tr.state(mate, sample.t)) and other.sees_any for mate in tr.mates(seat)))
            share = with_sight / max(1.e-9, sum(sample.hold for sample in window))
            moved = sum(_dist(a.pos, b.pos) for a, b in zip(window, window[1:]) if a.pos and b.pos)
            text = (f"No direct sight of any opposing seat and no track newer than {KNOWN_TRACK_S:.0f} s for {t1 - t0:.1f} s; "
                    f"moved {moved:.0f} m. A teammate had direct sight of an opposing seat for {100 * share:.0f}% of it.")
            labels = tr.labels(seat, window)
            found.add("negative" if share >= 0.5 else "ordinary", t0, t1, seat, text,
                      f"{_lines(window[0], window[-1])}; direct_seats [], track_age_s{'; ' + labels if labels else ''}", (t1 - t0) * share)

        # rapid focus changes; teammates often flip together, so these are gathered per team below
        changes = [(b.t, a.target, b.target, b.line) for a, b in zip(samples, samples[1:])
                   if a.tracked and b.tracked and a.target != b.target and b.t - a.t <= HOLD_S]
        index = 0
        while index < len(changes):
            last = index
            while last + 1 < len(changes) and changes[last + 1][0] - changes[index][0] <= CHURN_WINDOW_S:
                last += 1
            if last - index + 1 >= CHURN_CHANGES:
                burst = changes[index:last + 1]
                chain = "→".join(str(seat_id) for seat_id in [burst[0][1]] + [change[2] for change in burst])
                flips.append([team, burst[0][0], burst[-1][0], chain, [seat], burst[0][3], burst[-1][3]])
                index = last + 1
            else:
                index += 1

        # where its damage landed relative to its focus
        for hit in tr.hits_by[seat].items if seat in tr.hits_by else []:
            state = tr.state(seat, hit.t)
            kind = "friendly" if hit.friendly else "unknown" if state is None else "focus" if state.target == hit.other else "other"
            on_focus[team][kind] += hit.amount

        # bursts begun without own sight of the focus, by the state at the start of each burst
        previous, spotted, neither = None, [], []
        for fire in tr.releases(seat, 0.0, tr.end_t + 1.0):
            fresh, previous = previous is None or fire.t - previous > 1.0, fire.t
            state = tr.state(seat, fire.t)
            if fresh and state is not None and state.sight is False:
                (spotted if state.spotted else neither).append((fire, state))
        shares[team]["release on ally spot"] += len(spotted)
        shares[team]["release without sight or spot"] += len(neither)
        for group, reading, what in ((spotted, "positive", "on a teammate's spot, without own sight of the focus"),
                                     (neither, "ambiguous", "with no own sight of the focus and no teammate's spot on it")):
            if not group:
                continue
            foci = ", ".join(str(seat_id) for seat_id in sorted({state.target for _fire, state in group if state.tracked}))
            on = f"on seat{'s' if ',' in foci else ''} {foci}" if foci else "no focus recorded"
            text = f"{_plural(len(group), 'burst')} begun {what} ({on})."
            if reading == "ambiguous":
                oldest = max((state.track_age for _fire, state in group if state.track_age is not None), default=None)
                text += (f" Track up to {oldest:.1f} s old." if oldest is not None else " No track age recorded.") + \
                    " Sight can change inside the sixth of a second between a sample and a release."
            found.add(reading, group[0][0].t, group[-1][0].t, seat, text,
                      f"first: fire {_lines(group[0][0])}, decision {_lines(group[0][1])}; last: fire {_lines(group[-1][0])}", len(group))

    # teammates whose focus flipped together are one event
    flips.sort(key=lambda flip: (flip[0] is None, flip[0], flip[3], flip[1]))
    merged = []
    for flip in flips:
        if merged and merged[-1][0] == flip[0] and merged[-1][3] == flip[3] and abs(merged[-1][1] - flip[1]) <= 0.5:
            merged[-1][4] += flip[4]
            merged[-1][5], merged[-1][6] = min(merged[-1][5], flip[5]), max(merged[-1][6], flip[6])
        else:
            merged.append(flip)
    for _team, t0, t1, chain, seats, first_line, last_line in merged:
        new = sum(len(tr.releases(seat, t0, t1 + 0.2)) for seat in seats)
        clear = max(_held(tr, seat, t0, t1, lambda sample: bool(sample.clear)) for seat in seats)
        who = f"Focus changed {chain.count('→')} times in {t1 - t0:.1f} s ({chain})" + (
            f", together with seat{'s' if len(seats) > 2 else ''} {', '.join(map(str, seats[1:]))}" if len(seats) > 1 else "")
        evidence = f"L{first_line}–L{last_line}; target"
        if new:
            found.add("ordinary", t0, t1, seats[0], f"{who}; {_plural(new, 'new release')} came during it.", evidence, len(seats))
        elif clear >= 1.0:
            found.add("negative", t0, t1, seats[0], f"{who}; no new release during it although a ready gun had a clear lane for "
                      f"{clear:.1f} s of it.", evidence + ", clear_guns", len(seats) + clear)
        else:
            found.add("ambiguous", t0, t1, seats[0], f"{who}; no release, and a ready gun had a clear lane for under a second of "
                      "it. The trace does not show whether the contacts or the selection moved.", evidence, len(seats))

    # a focus kept until it was destroyed
    for death in tr.deaths:
        killer = death.other
        if death.friendly or killer is None or killer not in tr.samples:
            continue
        window = []
        for sample in reversed(tr.samples[killer].between(0.0, death.t)):
            if sample.target != death.seat or (window and window[-1].t - sample.t > HOLD_S):
                break
            window.append(sample)
        if not window or death.t - window[-1].t < HELD_MIN_S:
            continue
        window.reverse()
        sight = sum(sample.hold for sample in window if sample.sight) / max(1.e-9, sum(sample.hold for sample in window))
        landed = sum(hit.amount for hit in tr.hits_by[killer].between(window[0].t, death.t) if hit.other == death.seat)
        found.add("positive", window[0].t, death.t, killer, f"Kept seat {death.seat} as its focus for {death.t - window[0].t:.1f} s up "
                  f"to that seat's destruction, with own direct sight for {100 * sight:.0f}% of it, and landed {landed:.0f} damage on it.",
                  f"{_lines(window[0], window[-1])}; death {_lines(death)}", landed)

    stopped, errors = defaultdict(Counter), defaultdict(list)
    for seat in tr.seats:
        for sample in tr.samples[seat]:
            cause = _stopped_by(tr, sample)
            if cause:
                stopped[tr.team(seat)][cause] += sample.hold
                if cause in (AIM, GAUSS) and sample.torso_error is not None and sample.arm_error is not None:
                    errors[tr.team(seat)].append(min(sample.torso_error, sample.arm_error))
    for team in (0, 1):
        total = sum(stopped[team].values())
        if total:
            text = (f"{tr.side(team)}, sampled time with a ready gun on a clear lane and no trigger ({total:.0f} seat-seconds), by what "
                    "the command translator recorded: " + ", ".join(
                        f"{cause} {_pct(part, total)}" for cause, part in stopped[team].most_common(4) if part >= 0.005 * total) + ".")
            if errors[team]:
                ranked = sorted(errors[team])
                text += (f" The nearer of the torso and arm axes in the aim and Gauss samples: median "
                         f"{statistics.median(ranked):.1f}° off, {_pct(sum(1 for e in ranked if e >= 5.0), len(ranked))} of them 5° "
                         "or more.")
            found.stats.append(text)

    order = ("direct sight", "ally spot", "fresh track", "stale track", "no track")
    for team in (0, 1):
        total = sum(shares[team][state] for state in order)
        if total:
            found.stats.append(f"{tr.side(team)} focus state by sampled time: " + ", ".join(
                f"{state} {_pct(shares[team][state], total)}" for state in order) + ".")
        landed = sum(on_focus[team].values())
        if landed:
            found.stats.append(f"{tr.side(team)} damage landed: {_pct(on_focus[team]['focus'], landed)} on the shooter's focus at the "
                               f"time, {_pct(on_focus[team]['other'], landed)} on another opposing seat, "
                               f"{_pct(on_focus[team]['friendly'], landed)} on a teammate.")
        if shares[team]["release on ally spot"] or shares[team]["release without sight or spot"]:
            found.stats.append(f"{tr.side(team)} bursts begun without own sight of the focus: {shares[team]['release on ally spot']} on a "
                               f"teammate's spot, {shares[team]['release without sight or spot']} with neither.")
    if not shares:
        found.gaps.append("No decision sample records sight of the focus.")
    if stopped:
        found.gaps.append("Aim error is the command translator's, recorded only when a command reached its mount checks. Samples "
                          "are denser while state changes, so shares are by time held, not by sample count.")
    else:
        found.gaps.append("Aim error is not recorded in this trace. Damage on the focus is the nearest measure of gun tracking, and "
                          "it also falls when a shot passes the focus and lands on a seat behind it.")
    return found


# ---- upper terrain
def _from_above(tr, seat, t0, t1):
    """(new releases, those made from HEIGHT_EDGE_M or more above the ground under the seat being shot at)."""
    new = tr.releases(seat, t0, t1)
    above = 0
    for fire in new:
        mine = tr.state(seat, fire.t)
        target = fire.other if fire.other is not None and fire.other >= 0 else (mine.target if mine else None)
        theirs = tr.state(target, fire.t) if target is not None and target >= 0 else None
        above += bool(mine and theirs and mine.floor is not None and theirs.floor is not None
                      and mine.floor - theirs.floor >= HEIGHT_EDGE_M)
    return len(new), above


def topic_upper(tr):
    found = Finding("upper")
    high, total, legs = Counter(), Counter(), Counter()
    recorded = routed = False
    for seat in tr.seats:
        samples, team = tr.samples[seat].items, tr.team(seat)
        for sample in samples:
            if sample.floor is not None:
                recorded = True
                total[team] += sample.hold
                high[team] += sample.hold if sample.floor >= HIGH_FLOOR_M else 0.0
        for first, last, _closed in _runs(samples, lambda sample: sample.floor is not None and sample.floor >= HIGH_FLOOR_M):
            if first == 0:
                continue  # started the match up there
            window, t0, t1 = samples[first:last + 1], samples[first].t, samples[last].t + samples[last].hold
            if t1 - t0 < UPPER_MIN_S:
                continue
            landed = sum(hit.amount for hit in tr.hits_by[seat].between(t0, t1) if hit.friendly is not True) if seat in tr.hits_by else 0.0
            taken = tr.damage_on(seat, t0, t1)
            sight = _held(tr, seat, t0, t1, lambda sample: sample.sight is True) / (t1 - t0)
            new, above = _from_above(tr, seat, t0, t1)
            text = (f"On surveyed ground of {HIGH_FLOOR_M:.0f} m or more for {t1 - t0:.1f} s (floor up to "
                    f"{max(sample.floor for sample in window):.0f} m): direct sight of its focus {100 * sight:.0f}% of it, "
                    f"{_plural(new, 'new release')}, {above} of them from {HEIGHT_EDGE_M:.0f} m or more above the ground under the "
                    f"seat shot at; {landed:.0f} damage landed, {taken:.0f} taken.")
            found.add("positive" if above and landed >= taken else "ordinary", t0, t1, seat, text,
                      f"{_lines(window[0], window[-1])}; floor_m of both seats at each release", landed + above + (t1 - t0) / 10.0)
        # the route layer's own count of upper-route legs, where the detailed recorder wrote it
        for before, sample in zip(samples, samples[1:]):
            if before.high_legs is None or sample.high_legs is None:
                continue
            routed = True
            if sample.high_legs <= before.high_legs:
                continue
            legs[team] += sample.high_legs - before.high_legs
            window = tr.samples[seat].between(sample.t, sample.t + 30.0)
            floors = [later.floor for later in window if later.floor is not None]
            t1 = window[-1].t
            new, above = _from_above(tr, seat, sample.t, t1)
            rise = max(floors) - floors[0] if floors else 0.0
            text = (f"An upper-route leg was recorded (`high_route_legs` {before.high_legs}→{sample.high_legs}). Over the next "
                    f"{t1 - sample.t:.0f} s its floor went from {floors[0]:.0f} m to as high as {max(floors):.0f} m, with "
                    f"{_plural(new, 'new release')}, {above} of them from {HEIGHT_EDGE_M:.0f} m or more above the ground under the seat "
                    f"shot at; {tr.damage_on(seat, sample.t, t1):.0f} damage taken.") if floors else (
                    f"An upper-route leg was recorded (`high_route_legs` {before.high_legs}→{sample.high_legs}); no floor height follows.")
            found.add("positive" if above and rise >= 5.0 else "ordinary", sample.t, t1, seat, text,
                      f"{_lines(sample, window[-1])}; high_route_legs, floor_m", rise + above)
    for team in (0, 1):
        if total[team]:
            extra = f"; {_plural(legs[team], 'upper-route leg')} recorded" if routed else ""
            found.stats.append(f"{tr.side(team)}: {_pct(high[team], total[team])} of sampled seat time on surveyed ground of "
                               f"{HIGH_FLOOR_M:.0f} m or more{extra}.")
    if not recorded:
        found.gaps.append("No decision sample records `floor_m`.")
    elif not routed:
        found.gaps.append("This trace has no `high_route_legs`, so which climbs were route legs is unknown.")
    found.gaps.append("Height is the map survey's, as in the arena measure. It does not name a ridge or say whether a lower route "
                      "was open, and damage landed from up there is not shown to be owed to the height.")
    return found


# ---- ramp clusters
class Survey:
    """Every surveyed floor height the trace happens to contain, to estimate the slope where a group stood."""
    CELL = 2.0

    def __init__(self, tr):
        self.cells = {}
        for series in tr.samples.values():
            for sample in series:
                if sample.pos and sample.floor is not None:
                    self.cells.setdefault(self._key(sample.pos), (sample.pos[0], sample.pos[1], sample.floor))

    def _key(self, pos):
        return math.floor(pos[0] / self.CELL), math.floor(pos[1] / self.CELL)

    def slope(self, pos, floor, radius=8.0):
        """(gradient, "plane" or "path") or None. A path estimate is a lower bound taken along a single line of samples."""
        cx, cy = self._key(pos)
        reach = int(radius / self.CELL) + 1
        points = [point for i in range(cx - reach, cx + reach + 1) for j in range(cy - reach, cy + reach + 1)
                  if (point := self.cells.get((i, j))) and _dist(point, pos) <= radius and abs(point[2] - floor) <= CLUSTER_DZ_M]
        if len(points) < 5:
            return None
        n = len(points)
        mx, my, mf = (sum(point[axis] for point in points) / n for axis in range(3))
        sxx = sum((p[0] - mx) ** 2 for p in points)
        syy = sum((p[1] - my) ** 2 for p in points)
        sxy = sum((p[0] - mx) * (p[1] - my) for p in points)
        sxf = sum((p[0] - mx) * (p[2] - mf) for p in points)
        syf = sum((p[1] - my) * (p[2] - mf) for p in points)
        det = sxx * syy - sxy * sxy
        if det / max(sxx + syy, 1.e-9) / n >= 1.0:  # at least a metre of spread across the narrow direction
            return math.hypot((sxf * syy - syf * sxy) / det, (syf * sxx - sxf * sxy) / det), "plane"
        angle = 0.5 * math.atan2(2.0 * sxy, sxx - syy)
        ux, uy = math.cos(angle), math.sin(angle)
        along = [((p[0] - mx) * ux + (p[1] - my) * uy, p[2] - mf) for p in points]
        spread = sum(s * s for s, _ in along)
        if spread / n < 4.0:
            return None
        return abs(sum(s * f for s, f in along) / spread), "path"


def topic_ramp(tr):
    found = Finding("ramp")
    survey = Survey(tr)
    marks = defaultdict(list)  # team -> (t, seat, pos, slow, slope, sample, teammates within reach)
    slope_n, slow_n, near_n = Counter(), Counter(), Counter()
    recorded = set()
    for seat in tr.seats:
        samples, team = tr.samples[seat].items, tr.team(seat)
        mates = tr.mates(seat)
        for before, sample in zip([None] + samples, samples):
            if not sample.pos or sample.floor is None or sample.grounded is False:
                continue
            if team is not None:
                recorded.add(team)
            if len(mates) < 2 or (sample.nearest_ally is not None and sample.nearest_ally > CLUSTER_RADIUS_M):
                continue
            near = [mate for mate in mates if (pos := tr.pos_at(mate, sample.t)) and _dist(pos, sample.pos) <= CLUSTER_RADIUS_M
                    and abs(pos[2] - sample.pos[2]) < CLUSTER_DZ_M]
            if len(near) < 2:
                continue
            speed = sample.speed
            if before and before.pos and 0.0 < sample.t - before.t <= HOLD_S:
                speed = _dist(sample.pos, before.pos) / (sample.t - before.t)
            if speed is None:
                continue
            near_n[team] += 1
            slope = survey.slope(sample.pos, sample.floor)
            if slope and slope[0] >= SLOPE:
                slope_n[team] += 1
                slow_n[team] += speed < SLOW_MPS
            if slope is None or slope[0] >= SLOPE:
                marks[team].append((sample.t, seat, sample.pos, speed < SLOW_MPS, slope, sample, near))

    for team, items in marks.items():
        items.sort(key=lambda item: item[0])
        groups = []
        for item in items:
            for group in reversed(groups):
                if item[0] - group[-1][0] <= 2.0 and _dist(item[2], group[-1][2]) <= 30.0:
                    group.append(item)
                    break
            else:
                groups.append([item])
        for group in groups:
            t0, t1 = group[0][0], group[-1][0] + group[-1][5].hold
            seats = sorted({item[1] for item in group} | {mate for item in group for mate in item[6]})
            slow = [item for item in group if item[3]]
            stopped = ", ".join(str(seat) for seat in sorted({item[1] for item in slow}))
            slow_s = sum(item[5].hold for item in slow)
            known = [item[4] for item in group if item[4]]
            sloped = len(known) >= 0.5 * len(group)
            lines = _lines(*(item[5] for item in group))
            names = ", ".join(str(seat) for seat in seats)
            where = (f"gradient about {statistics.median(slope[0] for slope in known):.2f} from the floor heights sampled there"
                     + (", measured along one line of samples (a lower bound)" if all(slope[1] == "path" for slope in known) else "")
                     ) if known else "slope not established: too few floor heights were sampled there"
            new = sum(len(tr.releases(seat, t0, t1)) for seat in seats)
            yielded = sum(_delta([item[5] for item in group if item[1] == seat], "traffic_yield") for seat in seats)
            lead = min(slow, key=lambda item: item[0])[1] if slow else group[0][1]
            labels = tr.labels(lead, [item[5] for item in group if item[1] == lead])
            evidence = (f"{lines}; pos, floor_m, grounded" + (f"; traffic_yield_s rose {yielded:.1f}" if yielded else "")
                        + (f"; seat {lead}: {labels}" if labels else ""))
            if slow_s >= RAMP_MIN_S and sloped:
                text = (f"Seats {names} within {CLUSTER_RADIUS_M:.0f} m of each other on sloped ground ({where}); seat"
                        f"{'s' if ',' in stopped else ''} {stopped} under {SLOW_MPS:.0f} m/s for {slow_s:.1f} seat-seconds.")
                if new:
                    found.add("ambiguous", t0, t1, lead, f"{text} They made {_plural(new, 'new release')} meanwhile, so this may be a "
                              "firing line on a slope and not a queue.", evidence, slow_s)
                else:
                    found.add("negative", t0, t1, lead, f"{text} No release from any of them meanwhile.", evidence, slow_s)
            elif slow_s >= 2.0 * RAMP_MIN_S and not known:
                found.add("ambiguous", t0, t1, lead, f"Seats {names} within {CLUSTER_RADIUS_M:.0f} m of each other, seat"
                          f"{'s' if ',' in stopped else ''} {stopped} under {SLOW_MPS:.0f} m/s for {slow_s:.1f} seat-seconds; {where}.",
                          evidence, slow_s)
            elif not slow and sloped and len(seats) >= 3 and t1 - t0 >= RAMP_MIN_S:
                slowest = min(item[5].speed if item[5].speed is not None else SLOW_MPS for item in group)
                found.add("positive", t0, t1, lead, f"Seats {names} crossed sloped ground together ({where}) for {t1 - t0:.1f} s with no "
                          f"sample under {SLOW_MPS:.0f} m/s" + (f" (slowest {slowest:.1f} m/s)." if slowest > SLOW_MPS else "."),
                          evidence, t1 - t0)
    for team in sorted(recorded):
        found.stats.append(f"{tr.side(team)}: {_plural(near_n[team], 'grounded sample')} with two or more teammates within "
                           f"{CLUSTER_RADIUS_M:.0f} m; {slope_n[team]} on ground sloping {SLOPE} or more, {slow_n[team]} of those under "
                           f"{SLOW_MPS:.0f} m/s.")
    if not recorded:
        found.gaps.append("No decision sample records a position with `floor_m`.")
    found.gaps.append("Terrain gradient is not recorded. It is estimated from floor heights sampled within 8 m by any seat during "
                      "the match, so ground nobody else crossed has no estimate.")
    return found


# ---- jumps
@dataclass
class _Flight:
    takeoff: Event
    land: Event | None = None
    events: list = field(default_factory=list)
    # what the trace shows about it, filled in by _measure
    stop: float = 0.0
    kinds: set = field(default_factory=set)
    shot: Event | None = None
    target: int | None = None
    usable: list = field(default_factory=list)  # airborne samples with a ready gun on a clear lane
    seen: int | None = None                     # most opposing seats with direct sight of it, None when unrecorded
    moved: float | None = None
    rise: float | None = None
    fuel: float | None = None
    landed: float = 0.0
    taken: float = 0.0

    @property
    def went(self):
        return self.moved is not None and (self.moved >= TRAVERSE_M or (self.rise is not None and abs(self.rise) >= TRAVERSE_DZ_M))

    @property
    def lines(self):
        return _lines(self.takeoff, self.land, *self.events)


def _measure(tr, seat, flight):
    t0 = flight.takeoff.t
    flight.stop = stop = flight.land.t if flight.land else min(tr.last_t(seat), tr.end_t)
    flight.kinds = {event.kind for event in flight.events}
    flight.shot = next((event for event in flight.events if event.kind in ("covered_shot", "height_shot", "air_shot")), None)
    flight.target = flight.shot.other if flight.shot else flight.takeoff.other
    aloft = tr.samples[seat].between(t0, stop) if seat in tr.samples else []
    in_air = lambda sample: bool(sample.clear) and sample.grounded is not True
    flight.usable = [sample for sample in aloft if in_air(sample)] if _held(tr, seat, t0, stop, in_air) >= 1.0 else []
    flight.seen = tr.most_seen(seat, [t0, 0.5 * (t0 + stop), stop] + [sample.t for sample in aloft])
    before, after = tr.state(seat, t0), tr.state(seat, stop + DECISION_S)
    start, finish = tr.pos_at(seat, t0), tr.pos_at(seat, stop)
    flight.moved = _dist(start, finish) if start and finish else None
    if before and after and before.floor is not None and after.floor is not None:
        flight.rise = after.floor - before.floor
    flight.fuel = min((sample.fuel for sample in aloft if sample.fuel is not None), default=None)
    flight.landed = sum(hit.amount for hit in tr.hits_by[seat].between(t0, stop + 1.0) if hit.friendly is not True) if seat in tr.hits_by else 0.0
    flight.taken = tr.damage_on(seat, t0, stop + 1.5)


def topic_jump(tr):
    found = Finding("jump")
    capable = [seat for seat in tr.seats if tr.spawn.get(seat, {}).get("jets") is True]
    kinds = defaultdict(Counter)
    for seat in sorted(tr.jumps):
        flights, strays, current = [], [], None
        for event in tr.jumps[seat]:
            if event.kind == "takeoff":
                current = _Flight(event)
                flights.append(current)
            elif current is None:
                strays.append(event)
            elif event.kind == "land":
                if current.land is None:
                    current.land = event
                else:
                    strays.append(event)
            elif event.kind == "covered_return":
                if current.land is None or event.t - current.land.t <= 2.0:
                    current.events.append(event)
                else:
                    strays.append(event)
            elif current.land is None or event.t <= current.land.t + 1.e-6:
                current.events.append(event)
            else:
                strays.append(event)
        if strays:
            found.add("ambiguous", strays[0].t, strays[-1].t, seat, f"{_plural(len(strays), 'jump record')} "
                      f"({', '.join(sorted({e.kind for e in strays}))}) with no recorded takeoff before, so the flight cannot be described.",
                      _lines(*strays), len(strays))
        if tr.spawn.get(seat, {}).get("jets") is False:
            found.gaps.append(f"Seat {seat} has jump records although its spawn says it has no jets.")
        tally = kinds[tr.team(seat)]
        series = []
        for flight in flights + [None]:
            if flight:
                _measure(tr, seat, flight)
                tally["flights"] += 1
                for name, kind in (("air", "air_shot"), ("height", "height_shot"), ("covered", "covered_shot"), ("returned", "covered_return")):
                    tally[name] += kind in flight.kinds
            if flight and flight.land and flight.land.shot_at:
                living = [target for target in flight.land.shot_at if tr.alive(target, flight.stop)]
                tally["shot_landings"] += 1
                tally["screened_landings"] += bool(living) and set(living) <= set(flight.land.screened or ())
            bare = flight is not None and "air_shot" not in flight.kinds
            if bare:
                tally["bare"] += 1
                tally["bare_seen"] += bool(flight.seen)
            if series and (not bare or flight.takeoff.t - series[-1].stop > HOP_GAP_S):
                if len(series) >= HOP_SERIES:
                    _hop_series(tr, found, seat, series)
                else:
                    for hop in series:
                        _bare_flight(tr, found, seat, hop)
                series = []
            if bare:
                series.append(flight)
            elif flight:
                _shot_flight(tr, found, seat, flight)

    for team in (0, 1):
        k = kinds.get(team)
        if k:
            found.stats.append(f"{tr.side(team)}: {_plural(k['flights'], 'powered flight')}; {k['air']} with an airborne release, "
                               f"{k['height']} with a height shot, {k['covered']} with a covered shot, {k['returned']} with a covered "
                               f"return; {k['bare']} with no airborne release, {k['bare_seen']} of those in direct sight of an opposing seat."
                               + (f" Of {_plural(k['shot_landings'], 'landing')} after an unguided airborne release, "
                                  f"{k['screened_landings']} touched down screened from every surviving contact it had shot at "
                                  "(referee check)." if k["shot_landings"] else ""))
    if not tr.spawn:
        found.gaps.append("No spawn records, so which seats carry jets is unknown.")
    elif not capable:
        found.stats.append("No seat in this match carries jump jets.")
    elif not tr.jumps:
        found.stats.append(f"{_plural(len(capable), 'seat')} with jump jets; no powered takeoff recorded.")
    for seat, final in sorted(tr.seat_result.items()):
        for name, kind in (("takeoffs", "takeoff"), ("air_shots", "air_shot"), ("height_shots", "height_shot"),
                           ("covered_shots", "covered_shot"), ("covered_returns", "covered_return")):
            total = _int(final.get(name))
            seen = sum(1 for event in tr.jumps[seat] if event.kind == kind) if seat in tr.jumps else 0
            if total is not None and total != seen:
                found.gaps.append(f"Seat {seat}: seat_result {name}={total}, {seen} `{kind}` records.")
    found.gaps.append("A covered return is the strict collector's: the target had no sight of the jumper at launch and lost sight of "
                      "it again for nine physics ticks on the way down. Where it is absent, the landing is read from the referee's "
                      "line check at touchdown when the `land` record carries one, and otherwise from the target's `direct_seats`, "
                      "which refresh once a second.")
    return found


def _ending(tr, seat, flight):
    if flight.land:
        aloft = flight.stop - flight.takeoff.t
        return f"landed {aloft:.1f} s later" if aloft >= 0.1 else "landed within 0.1 s"
    if seat in tr.death and tr.death[seat].t <= flight.stop + 1.e-6:
        return "destroyed before a landing was recorded"
    return "no landing recorded before the trace ends"


def _tally(flight):
    return f" Landed {flight.landed:.0f} damage in the flight and the second after; took {flight.taken:.0f}."


def _shot_flight(tr, found, seat, flight):
    t0, stop, target, shot = flight.takeoff.t, flight.stop, flight.target, flight.shot
    ending = _ending(tr, seat, flight)
    # sight once the jumper is down: the referee's line check at touchdown when recorded, else the target's own samples
    state, sentence = None, ""
    if flight.land and target is not None and target >= 0:
        theirs = tr.state(target, stop + 1.0)
        if not tr.alive(target, stop):
            state, sentence = "gone", f" Seat {target} was destroyed before the landing."
        elif flight.land.screened is not None and target in (flight.land.shot_at or ()):
            if target in flight.land.screened:
                state, sentence = "screened", f" At touchdown seat {target}'s eyes had no line to its hull (referee check)."
            else:
                state, sentence = "seen", f" At touchdown seat {target}'s eyes still had a line to its hull (referee check)."
        elif not tr.alive(target, stop + 1.0):
            state, sentence = "gone", f" Seat {target} was destroyed by then."
        elif theirs is None or theirs.direct_seats is None:
            sentence = f" Seat {target}'s sight is not sampled after the landing."
        elif seat in theirs.direct_seats:
            state, sentence = "seen", f" Seat {target} still listed it in direct sight a second after the landing."
        else:
            state, sentence = "hidden", f" Seat {target} did not list it in direct sight a second after the landing."
    if not flight.land and seat in tr.death and tr.death[seat].t <= stop + 1.e-6:
        state, sentence = "lost", f" It was destroyed in the air {stop - shot.t:.1f} s after that release."
    if "covered_return" in flight.kinds:
        back = next(event for event in flight.events if event.kind == "covered_return")
        found.add("positive", t0, stop, seat, f"Powered flight, {ending}: released on seat {target}, which was hidden at takeoff, through a "
                  f"lane blocked at ground height at +{shot.t - t0:.1f} s, and was back out of that seat's sight at +{back.t - t0:.1f} s."
                  f"{_tally(flight)}", f"{flight.lines}; covered_shot, covered_return", 10.0 + flight.landed)
    elif "covered_shot" in flight.kinds:
        head = (f"Powered flight, {ending}: released on seat {target}, which was hidden at takeoff, through a lane blocked at ground "
                f"height at +{shot.t - t0:.1f} s. No covered return is recorded.")
        if state in ("hidden", "screened"):
            sentence += " The strict check also fails when that seat could see the jumper at launch."
        found.add({"seen": "negative", "lost": "negative", "gone": "ordinary", "screened": "positive"}.get(state, "ambiguous"), t0, stop, seat,
                  f"{head}{sentence}{_tally(flight)}", f"{flight.lines}; covered_shot without covered_return"
                  + ("; land screened_from_shot_targets" if state == "screened" else ""), 5.0 + flight.landed + flight.taken)
    elif "height_shot" in flight.kinds:
        found.add("negative" if state == "lost" else "positive", t0, stop, seat,
                  f"Powered flight, {ending}: released on seat {target} through a lane blocked at ground height "
                  f"at +{shot.t - t0:.1f} s. The target was not hidden at takeoff, or the release came more than 5 s after it."
                  f"{sentence}{_tally(flight)}", f"{flight.lines}; height_shot", 3.0 + flight.landed)
    else:
        found.add("ordinary", t0, stop, seat, f"Powered flight, {ending}: airborne release on seat {target} at +{shot.t - t0:.1f} s that was "
                  f"not a height shot: under 1 m up, or the lane was also clear at ground height.{_tally(flight)}",
                  f"{flight.lines}; air_shot only", flight.landed)


def _sight(seen):
    if seen is None:
        return ""
    return " No opposing seat listed it in direct sight." if not seen else f" Up to {_plural(seen, 'opposing seat')} listed it in direct sight."


def _bare_flight(tr, found, seat, flight):
    t0, stop = flight.takeoff.t, flight.stop
    trip = "" if flight.moved is None else f" Moved {flight.moved:.0f} m" + (
        "." if flight.rise is None else f", floor {round(flight.rise) or 0:+d} m.")
    head = f"Powered flight, {_ending(tr, seat, flight)}, with no airborne release."
    none = " No ready gun had a clear lane for as long as a second while it was up."
    took = f" Took {flight.taken:.0f} damage in the flight and the 1.5 s after."
    if flight.usable:
        found.add("negative", t0, stop, seat, f"{head} A ready gun had a clear lane on its focus for a second or more while it was up."
                  f"{_sight(flight.seen)}{trip}{took}", f"{flight.lines}; clear_guns [{_mounts(flight.usable, 'clear')}] on "
                  f"{_lines(flight.usable[0], flight.usable[-1])}; no air_shot", 5.0 + flight.taken)
    elif flight.went:
        found.add("ordinary", t0, stop, seat, f"{head}{none}{trip}{_sight(flight.seen)}", f"{flight.lines}; no air_shot", flight.moved or 0.0)
    elif stop - t0 < BRIEF_MIN_S:
        found.add("ordinary", t0, stop, seat, f"{head} It left the ground for under {BRIEF_MIN_S} s.{trip}", f"{flight.lines}; no air_shot", 0.0)
    elif flight.seen:
        found.add("negative", t0, stop, seat, f"{head}{none}{_sight(flight.seen)}{trip}{took}",
                  f"{flight.lines}; no air_shot; opposing `direct_seats`", 1.0 + flight.taken)
    else:
        found.add("ambiguous", t0, stop, seat, f"{head}{none}{_sight(flight.seen)}{trip} Nothing recorded separates a hop that gained "
                  "nothing from a move.", f"{flight.lines}; no air_shot", stop - t0)


def _hop_series(tr, found, seat, hops):
    """Several flights without a release, one soon after another, read as one event."""
    t0, stop = hops[0].takeoff.t, hops[-1].stop
    aloft = [hop.stop - hop.takeoff.t for hop in hops]
    usable, seen, went = sum(bool(hop.usable) for hop in hops), sum(bool(hop.seen) for hop in hops), sum(hop.went for hop in hops)
    start, finish = tr.pos_at(seat, t0), tr.pos_at(seat, stop)
    fuel = min((hop.fuel for hop in hops if hop.fuel is not None), default=None)
    taken = tr.damage_on(seat, t0, stop + 1.5)
    text = (f"{len(hops)} powered flights in {stop - t0:.1f} s with no airborne release: {statistics.median(aloft):.1f} s up at the "
            f"median, {max(aloft):.1f} s at most. A ready gun had a clear lane on its focus for a second or more in {usable} of them; an opposing "
            f"seat listed it in direct sight in {seen}; {went} moved {TRAVERSE_M:.0f} m or changed floor by {TRAVERSE_DZ_M:.0f} m.")
    if start and finish:
        text += f" Net movement {_dist(start, finish):.0f} m."
    if fuel is not None:
        text += f" Fuel as low as {fuel:.2f}."
    text += f" Took {taken:.0f} damage over the series."
    evidence = f"{_lines(hops[0].takeoff, hops[-1].land or hops[-1].takeoff)}; {len(hops)} takeoff records, no air_shot"
    if went >= 0.5 * len(hops) and not usable:
        found.add("ordinary", t0, stop, seat, text + " Most of them covered ground.", evidence, len(hops))
    else:
        found.add("negative", t0, stop, seat, text, evidence, 5.0 + len(hops) + taken)


# --- The account ----------------------------------------------------------------------------------------------------
@dataclass
class Account:
    trace: Trace
    findings: list
    incidents: list  # every incident, in time order

    @property
    def usable(self):
        return bool(sum(self.trace.counts.values()))


def analyse(path):
    tr = Trace(path)
    exposure, release = topic_exposure(tr)
    by_topic = {finding.topic: finding for finding in (
        topic_crossing(tr), exposure, release, topic_reply(tr), topic_idle(tr), topic_tracking(tr), topic_upper(tr),
        topic_ramp(tr), topic_jump(tr))}
    findings = [by_topic[topic] for topic in TOPICS]
    incidents = sorted((incident for finding in findings for incident in finding.incidents),
                       key=lambda incident: (incident.t, incident.seat, incident.topic))
    return Account(tr, findings, incidents)


def _select(account, show_all, per=None):
    """Number the incidents that go in the printed index: the heaviest few of each topic and reading, then in time order."""
    shown = []
    for incident in account.incidents:
        incident.number = 0
    for finding in account.findings:
        for reading in READINGS:
            group = sorted((i for i in finding.incidents if i.reading == reading), key=lambda i: -i.weight)
            shown += group if show_all else group[:SHOWN[reading] if per is None else per]
    shown.sort(key=lambda incident: (incident.t, incident.seat, incident.topic))
    for number, incident in enumerate(shown, 1):
        incident.number = number
    return shown


def _cell(text):
    return str(text).replace("|", "\\|").replace("\n", " ")


def _timeline(account):
    """Rows of (span, period, new releases, damage, destroyed, flagged). Quiet periods merge; busy ones run up to a twelfth of the match."""
    tr = account.trace
    width = 10.0 if tr.end_t > 60.0 else 5.0
    count = max(1, math.ceil(tr.end_t / width - 1.e-9))
    longest = max(1, math.ceil(count / 12))
    slot = lambda t: min(count - 1, int(t / width))
    sight = [False] * count
    fire = [[0, 0] for _ in range(count)]
    damage = [[0.0, 0.0] for _ in range(count)]
    lost = [[] for _ in range(count)]
    for series in tr.samples.values():
        for sample in series:
            sight[slot(sample.t)] |= bool(sample.sees_any)
    for event in tr.all_fires:
        if event.start and tr.team(event.seat) is not None:
            fire[slot(event.t)][tr.team(event.seat)] += 1
    for hit in tr.all_hits:
        if hit.friendly is not True and tr.team(hit.seat) is not None:
            damage[slot(hit.t)][tr.team(hit.seat)] += hit.amount
    for death in tr.deaths:
        lost[slot(death.t)].append(death.seat)
    periods, seen, fired = [], False, False
    for index in range(count):
        seen |= sight[index]
        a, b = fire[index]
        quiet = not (a or b)
        if a and b:
            phase = "both sides releasing"
        elif a or b:
            phase = f"only {tr.side(0 if a else 1)} releasing"
        elif fired:
            phase = "lull: no release"
        elif seen:
            phase = "direct sight, no release yet"
        else:
            phase = "approach: no direct sight"
        fired |= not quiet
        last = periods[-1] if periods else None
        if last and last["phase"] == phase and (quiet or index - last["first"] < longest):
            last["last"] = index
        else:
            periods.append({"phase": phase, "first": index, "last": index})
    rows = []
    for period in periods:
        t0, t1 = period["first"] * width, min(tr.end_t, (period["last"] + 1) * width)
        final = period is periods[-1]
        span = range(period["first"], period["last"] + 1)
        inside = Counter(i.reading for i in account.incidents if t0 <= i.t < t1 or (final and i.t >= t0))
        flagged = ", ".join(f"{inside[reading]} {reading}" for reading in READINGS if inside[reading])
        if not inside["negative"]:
            flagged = "ordinary: nothing negative begins here" + (f" ({flagged})" if flagged else "")
        rows.append((f"{t0:.0f}–{t1:.0f}", period["phase"], f"{sum(fire[i][0] for i in span)} / {sum(fire[i][1] for i in span)}",
                     f"{sum(damage[i][0] for i in span):.0f} / {sum(damage[i][1] for i in span):.0f}",
                     ", ".join(str(seat) for i in span for seat in lost[i]) or "–", flagged))
    return rows


def _flagged_spans(account, seat):
    """Merged time spans of a seat's own negative and ambiguous incidents."""
    merged = []
    for t0, t1 in sorted((i.t, i.t_end) for i in account.incidents if i.seat == seat and i.reading in ("negative", "ambiguous")):
        if merged and t0 <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], t1)
        else:
            merged.append([t0, t1])
    return merged


def _stretches(account, limit=6):
    """The longest spells in which a living seat has nothing negative or ambiguous against it, two per seat at most."""
    tr, found = account.trace, []
    for seat in tr.seats:
        samples = tr.samples[seat].items if seat in tr.samples else []
        if not samples:
            continue
        edge, own = samples[0].t, []
        for t0, t1 in _flagged_spans(account, seat) + [[tr.last_t(seat), tr.last_t(seat)]]:
            if t0 - edge >= STRETCH_MIN_S:
                own.append((t0 - edge, edge, t0, seat))
            edge = max(edge, t1)
        found += sorted(own, reverse=True)[:2]
    rows = []
    for length, t0, t1, seat in sorted(found, reverse=True)[:limit]:
        landed = sum(hit.amount for hit in tr.hits_by[seat].between(t0, t1) if hit.friendly is not True) if seat in tr.hits_by else 0.0
        positives = sum(1 for i in account.incidents if i.seat == seat and i.reading == "positive" and t0 <= i.t < t1)
        sight = _held(tr, seat, t0, t1, lambda sample: sample.sight is True)
        rows.append((f"{t0:.1f}–{t1:.1f}", tr.who(seat), f"{length:.0f}", f"{100 * sight / length:.0f}%",
                     str(len(tr.releases(seat, t0, t1))), f"{landed:.0f}", f"{tr.damage_on(seat, t0, t1):.0f}", str(positives)))
    return rows


def _unflagged(account, seat):
    """Share of a seat's sampled time outside every negative or ambiguous incident of its own."""
    samples = account.trace.samples[seat].items if seat in account.trace.samples else []
    total = sum(sample.hold for sample in samples)
    if not total:
        return None
    return max(0.0, 1.0 - sum(t1 - t0 for t0, t1 in _flagged_spans(account, seat)) / total)


def render(account, show_all=False, per=None):
    tr, out = account.trace, []
    m = tr.match
    shown = _select(account, show_all, per)
    size = f"{tr.size}v{tr.size}" if tr.size else "unknown size"
    out.append(f"# Canyon match account: {size}" + (f", fixture {m['fixture']}" if _int(m.get("fixture")) is not None else "")
               + (f", A flying team {tr.a_slot}" if tr.a_slot is not None else ""))
    out.append("")
    out.append(f"Source: `{tr.path.name}`, {sum(tr.counts.values())} usable records"
               + (f", {len(tr.problems)} unusable lines" if tr.problems else "") + ".")
    if not account.usable:
        out += ["", "**No usable record was found, so there is nothing to describe.**", ""]
        out += _limits(account)
        return "\n".join(out) + "\n"
    if tr.has_header:
        aim = {True: "Elite", False: "not Elite (`elite` is false)"}.get(m.get("elite"), "not recorded")
        out.append(f"Start `{m.get('start', '?')}`, seed {m.get('seed', '?')}, limit {m.get('time_limit_s', '?')} s, aim profile {aim}. "
                   f"A is `{m.get('spec_a', '?')}`; B is `{m.get('spec_b', '?')}`.")
    else:
        out.append("**No `match` header.** Size, sides and aim profile are unknown; teams come from spawn records or seat numbers.")
    out.append(_result_line(tr))
    if tr.terrain_impacts:
        totals = {side:sum(n for seat,n in tr.terrain_impacts.items() if tr.side(tr.team(seat)) == side)
                  for side in ["A", "B"]}
        out.append(f"Terrain stopped {totals['A']} projectiles or missiles from A and {totals['B']} from B. "
                   "Each world_impact row links to the firing seat, mount and release time.")
    if tr.precision_ridge_seats:
        seats = ", ".join(map(str, sorted(tr.precision_ridge_seats)))
        label = "Seat" if len(tr.precision_ridge_seats) == 1 else "Seats"
        out.append(f"{label} {seats} used the scripted precision ridge controller. It can change thrust, drive and Gauss timing.")
    for side in ["A", "B"]:
        guided = [seat for seat, heads in tr.guided_heads.items() if heads and tr.side(tr.team(seat)) == side]
        if guided:
            names = {"target_choice":"target selection", "aim_choice":"aim point", "fire_choice":"fire mode",
                     "torso_twist":"torso twist", "move_forward":"forward movement", "move_strafe":"strafe"}
            choices = ", ".join(names.get(h, h.replace("_", " ")) for h in sorted(set().union(*(tr.guided_heads[seat] for seat in guided))))
            out.append(f"On side {side}, a script supplied {choices} for neural seats "
                       + ", ".join(map(str, sorted(guided))) + ". The trace also stores the actor's original request.")
    out += ["", "Rows state what the trace recorded, never why a pilot acted. `Lnnn` is a line of the source file. A reading of "
            "*negative* matches a flagged pattern with its evidence present; *positive* is the supported or completed form; *ordinary* "
            "is unremarkable; *ambiguous* means the trace cannot separate the pattern from a benign explanation, and the row says "
            "what is missing. Scripted seats may carry the scripted pilot's own `reason` label; neural seats have none.", ""]

    out += ["## Overview", "", "| topic | negative | positive | ordinary | ambiguous |", "|---|---:|---:|---:|---:|"]
    for finding in account.findings:
        tally = Counter(incident.reading for incident in finding.incidents)
        out.append(f"| {TITLES[finding.topic]} | " + " | ".join(str(tally[reading]) for reading in READINGS) + " |")
    out.append("")

    out += ["## Seats", "", "Rows per seat are negative / positive / ambiguous. Unflagged time is the share of a seat's sampled time outside "
            "its own negative and ambiguous rows.", "",
            "| seat | side | pilot | fit | jets | outcome | damage landed | new releases | rows −/+/? | unflagged time |",
            "|---:|---|---|---|---|---|---:|---:|---|---:|"]
    for seat in tr.seats:
        spawn = tr.spawn.get(seat, {})
        fit = f"{spawn.get('fit', 'no spawn record')}" + (f" ({tr.weight(seat)})" if tr.weight(seat) else "")
        if seat in tr.death:
            death = tr.death[seat]
            outcome = f"destroyed {death.t:.1f} by seat {death.other}" + (" (friendly)" if death.friendly else "")
        else:
            outcome = "alive at the end" if tr.result else "alive when the trace stops"
        landed = sum(hit.amount for hit in tr.hits_by[seat] if hit.friendly is not True) if seat in tr.hits_by else 0.0
        tally = Counter(incident.reading for incident in account.incidents if incident.seat == seat)
        clean = _unflagged(account, seat)
        out.append(f"| {seat} | {tr.side(tr.team(seat))} | {_cell(tr.pilot(seat))} | {_cell(fit)} | "
                   f"{ {True: 'yes', False: 'no'}.get(spawn.get('jets'), '?') } | {outcome} | {landed:.0f} | "
                   f"{len(tr.releases(seat, 0.0, tr.end_t + 1.0))} | {tally['negative']}/{tally['positive']}/{tally['ambiguous']} | "
                   f"{'n/a' if clean is None else f'{100 * clean:.0f}%'} |")
    out.append("")

    sides = f"{tr.side(0)} / {tr.side(1)}"
    out += ["## Timeline", "", f"| t (s) | period | new releases {sides} | damage landed {sides} | seats destroyed | rows beginning here |",
            "|---|---|---|---|---|---|"]
    out += ["| " + " | ".join(_cell(part) for part in row) + " |" for row in _timeline(account)]
    out.append("")

    spells = _stretches(account)
    if spells:
        out += ["## Ordinary stretches", "", "The longest spells in which a living seat has no negative or ambiguous row of its own.", "",
                "| t (s) | seat | seconds | direct sight of focus | new releases | damage landed | damage taken | positive rows |",
                "|---|---|---:|---:|---:|---:|---:|---:|"]
        out += ["| " + " | ".join(_cell(part) for part in row) + " |" for row in spells]
        out.append("")

    out += ["## Incident index", ""]
    if shown:
        if len(shown) < len(account.incidents):
            out += [f"{len(shown)} of {len(account.incidents)} incidents: the heaviest of each topic and reading. `--all` prints every "
                    "one, `--per N` sets how many of each, and `--json` writes them all.", ""]
        out += ["| # | t (s) | seat | topic | reading | observation | evidence |", "|---:|---|---|---|---|---|---|"]
        for i in shown:
            when = f"{i.t:.1f}" if i.t_end - i.t < 0.05 else f"{i.t:.1f}–{i.t_end:.1f}"
            out.append(f"| {i.number} | {when} | {_cell(tr.who(i.seat))} | {i.topic} | {i.reading} | {_cell(i.text)} | {_cell(i.evidence)} |")
    else:
        out.append("No incident of any reading was found.")
    out.append("")

    out += ["## By topic", ""]
    for finding in account.findings:
        out += [f"### {TITLES[finding.topic]}", ""]
        out += [f"- {line}" for line in finding.stats]
        if finding.incidents:
            parts = []
            for reading in READINGS:
                group = [i for i in finding.incidents if i.reading == reading]
                if group:
                    numbers = ", ".join(f"#{i.number}" for i in sorted(group, key=lambda i: i.number) if i.number)
                    parts.append(f"{len(group)} {reading}" + (f" ({numbers})" if numbers else ""))
            out.append("- Rows: " + "; ".join(parts) + ".")
        else:
            out.append("- None observed." if finding.stats else "- Not assessable from this trace.")
        out += [f"- Limit: {gap}" for gap in finding.gaps]
        out.append("")
    out += _limits(account)
    return "\n".join(out) + "\n"


def _result_line(tr):
    r = tr.result
    if r is None:
        return (f"**No `result` record: the trace stops at {tr.end_t:.1f} s and may be cut short.** Outcomes below are as of that "
                "moment, and seat totals cannot be cross-checked.")
    winner, alive, damage = r.get("winner"), r.get("alive"), r.get("damage")
    how = "at the time limit" if r.get("timeout") is True else "by elimination" if r.get("timeout") is False else "(timeout not recorded)"
    head = f"Draw {how}" if winner == "draw" else f"{winner} won {how}" if winner in ("A", "B") else "Winner not recorded"
    text = f"Result: {head} at {tr.end_t:.1f} s."
    if isinstance(alive, list) and len(alive) == 2:
        text += f" Alive {tr.side(0)} {alive[0]}, {tr.side(1)} {alive[1]}."
    if isinstance(damage, list) and len(damage) == 2 and all(_num(value) is not None for value in damage):
        text += f" Damage dealt {tr.side(0)} {damage[0]:.0f}, {tr.side(1)} {damage[1]:.0f}."
    return text


def _limits(account):
    tr, out = account.trace, ["## Evidence and limits", ""]
    kinds = ", ".join(f"{count} {kind}" for kind, count in sorted(tr.counts.items(), key=lambda item: -item[1]))
    out.append(f"- Records: {kinds or 'none'}.")
    if tr.unknown:
        out.append("- Record types this tool does not know, left out: " + ", ".join(f"{count} `{kind}`" for kind, count in sorted(tr.unknown.items())) + ".")
    if tr.problems:
        out.append(f"- Unusable lines ({len(tr.problems)}): " + "; ".join(tr.problems[:8]) + ("; …" if len(tr.problems) > 8 else "") + ".")
    schema = tr.match.get("schema")
    if tr.has_header and schema != 1:
        out.append(f"- The header says schema {schema!r}; this tool was written for schema 1, so fields may be misread.")
    out += [f"- {note}" for note in tr.notes]
    missing = [seat for seat in tr.seats if seat not in tr.spawn]
    if missing and account.usable:
        how = "taken from the seat number" if tr.inferred_teams else "unknown, so team measures leave them out"
        out.append(f"- Seats without a spawn record: {', '.join(map(str, missing))}. Their fit, class and pilot are unknown and their team is {how}.")
    quiet = [seat for seat in tr.seats if seat in tr.spawn and not len(tr.samples[seat])]
    if quiet:
        out.append(f"- Seats without any decision sample: {', '.join(map(str, quiet))}. Nothing about their sight, guns or movement can be said.")
    gaps = [b.t - a.t for series in tr.samples.values() for a, b in zip(series.items, series.items[1:])]
    if gaps:
        out.append(f"- Decision samples: median gap {statistics.median(gaps):.2f} s, longest {max(gaps):.2f} s. A sample is taken to "
                   f"hold for at most {HOLD_S} s; changes of focus, focus sight, gun readiness and request are sampled within "
                   f"{DECISION_S:.2f} s, everything else within a second.")
    if tr.result is not None:
        for seat, final in sorted(tr.seat_result.items()):
            total = _num(final.get("damage"))
            linked = sum(hit.amount for hit in tr.hits_by[seat] if hit.friendly is not True) if seat in tr.hits_by else 0.0
            if total is not None and abs(total - linked) > max(1.0, 0.02 * total):
                out.append(f"- Seat {seat}: seat_result damage {total:.0f}, hit records {linked:.0f}.")
            if final.get("alive") is True and seat in tr.death:
                out.append(f"- Seat {seat}: seat_result says alive, and a death record exists on L{tr.death[seat].line}.")
            if final.get("alive") is False and seat not in tr.death:
                out.append(f"- Seat {seat}: seat_result says destroyed, and no death record exists.")
    out.append("- `fire_choice` and `motor_mode` are the recorded request and the motor layer's state. They are quoted as values, "
               "not as explanations.")
    out.append("")
    return out


def to_json(account):
    tr = account.trace
    return {
        "source": str(tr.path), "match": {key: tr.match.get(key) for key in ("size", "fixture", "seed", "a_slot", "start", "spec_a", "spec_b", "elite")},
        "end_t": tr.end_t, "complete": tr.result is not None, "unusable_lines": tr.problems, "notes": tr.notes,
        "topics": {f.topic: {"stats": f.stats, "limits": f.gaps} for f in account.findings},
        "incidents": [{"t": round(i.t, 3), "t_end": round(i.t_end, 3), "seat": i.seat, "side": tr.side(tr.team(i.seat)),
                       "pilot": tr.pilot(i.seat), "topic": i.topic, "reading": i.reading, "observation": i.text,
                       "evidence": i.evidence, "indexed": i.number} for i in account.incidents],
    }


def _index_page(accounts):
    out = ["# Canyon match accounts", "", "Negative incidents per match and topic. Open the account for evidence, positives and ordinary periods.",
           "", "| account | result | seconds | " + " | ".join(TOPICS) + " | unusable lines |", "|---|---|---:|" + "---:|" * (len(TOPICS) + 1)]
    for account in accounts:
        tr = account.trace
        result = tr.result.get("winner", "?") if tr.result else "no result record"
        tally = Counter(i.topic for i in account.incidents if i.reading == "negative")
        out.append(f"| [{tr.name}]({tr.name}.md) | {result} | {tr.end_t:.0f} | "
                   + " | ".join(str(tally[topic]) for topic in TOPICS) + f" | {len(tr.problems)} |")
    return "\n".join(out) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description="Write a Markdown account of recorded Canyon matches.")
    parser.add_argument("traces", nargs="+", type=Path, help="match JSON Lines files, plain or gzipped")
    parser.add_argument("-o", "--output", type=Path, help="Markdown file for a single trace (default: standard output)")
    parser.add_argument("--out-dir", type=Path, help="write NAME.md for every trace, and INDEX.md")
    parser.add_argument("--json", action="store_true", help="also write every incident to NAME.incidents.json beside the Markdown")
    parser.add_argument("--all", action="store_true", help="index every incident instead of the heaviest few per topic")
    parser.add_argument("--per", type=int, metavar="N", help="index at most N incidents of each topic and reading "
                        f"(default: {', '.join(f'{count} {reading}' for reading, count in SHOWN.items())})")
    args = parser.parse_args(argv)
    if len(args.traces) > 1 and not args.out_dir:
        parser.error("several traces need --out-dir")
    if args.json and not (args.output or args.out_dir):
        parser.error("--json needs -o or --out-dir")
    if args.per is not None and args.per < 0:
        parser.error("--per cannot be negative")
    failed, accounts = False, []
    for path in args.traces:
        try:
            account = analyse(path)
        except OSError as error:
            print(f"{path}: {error.strerror or error}", file=sys.stderr)
            failed = True
            continue
        failed |= not account.usable
        accounts.append(account)
        text = render(account, args.all, args.per)
        target = args.out_dir / f"{account.trace.name}.md" if args.out_dir else args.output
        if target is None:
            sys.stdout.write(text)
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8")
        if args.json:
            target.with_suffix(".incidents.json").write_text(json.dumps(to_json(account), indent=1) + "\n", encoding="utf-8")
    if args.out_dir and accounts:
        (args.out_dir / "INDEX.md").write_text(_index_page(accounts), encoding="utf-8")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
