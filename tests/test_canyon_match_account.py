"""Match accounts: what each incident reading needs, and what a damaged or partial trace still yields."""
from pathlib import Path
import contextlib
import gzip
import io
import json
import re
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/mech-ai"))
import canyon_match_account as account  # noqa: E402

# Words that attribute a purpose or a state of mind. No account may use them about any seat.
INTENT = re.compile(
    r"\b(decid\w*|chose|choos\w*|want\w*|tried|tries|trying|intend\w*|intent\w*|meant|plan\w*|hesitat\w*|refus\w*|ignor\w*|"
    r"afraid|fear\w*|panic\w*|deliberate\w*|purpose\w*|prefer\w*|hop(ed|ing) to|sought|seek\w*|attempt\w*|strateg\w*|"
    r"think\w*|thought|believ\w*|knew|realis\w*|realiz\w*|goal\w*|in order to|so that it could)\b", re.IGNORECASE)


class Match:
    """A small synthetic trace in the recorder's schema. Seats 0..size-1 are team 0, the rest team 1."""

    def __init__(self, size=2, pilots=("scripted_v2", "neural"), weights=None, jets=(), header=True):
        self.size, self.rows = size, []
        if header:
            self.rows.append({"type": "match", "t": 0, "schema": 1, "size": size, "fixture": 3, "seed": "42", "base_seed": "7",
                              "a_slot": 0, "start": "close", "time_limit_s": 600, "elite": True, "spec_a": "v2", "spec_b": "net=x"})
        for seat in range(2 * size):
            team = seat // size
            self.rows.append({"type": "spawn", "t": 0, "seat": seat, "team": team, "fit": f"TEST-{seat}", "fit_id": seat,
                              "class": (weights or {}).get(seat, "heavy"), "pilot": pilots[team], "jets": seat in jets,
                              "pos": [0, 0, 0], "yaw_deg": 0, "weapons": [{"mount": 0, "weapon": "PPC"}]})

    def decision(self, t, seat, **fields):
        row = {"type": "decision", "t": t, "seat": seat, "target": -1, "pos": [1000.0 * seat, 0.0, 0.0], "range_m": None,
               "direct": False, "spotted": False, "track_age_s": None, "direct_seats": [], "spotted_seats": [], "ready_guns": [],
               "clear_guns": [], "covering_allies": 0, "nearby_allies_150m": 0, "nearest_ally_m": None, "heat_frac": 0.0,
               "grounded": True, "jets_active": False, "fuel": 1.0, "floor_m": 0.0, "team_alive": self.size,
               "enemy_alive": self.size, "reason": "fight" if seat < self.size else None,
               "request": {"forward": 0, "strafe": 0, "twist": 0, "jet": -1, "target_choice": 1, "aim_choice": 0, "fire_choice": 1},
               "motor": {"drive": 0, "steer": 0, "yaw_deg": 0, "pitch_deg": 0, "twisting": False, "jets": False, "trigger": 0, "tapped": 0}}
        twisting = fields.pop("twisting", None)
        row.update(fields)
        if twisting is not None:
            row["motor"] = dict(row["motor"], twisting=twisting)
        self.rows.append(row)

    def hold(self, seat, t0, t1, step=0.5, **fields):
        """Decisions from t0 to t1 inclusive. A callable field value is evaluated at each time."""
        count = int(round((t1 - t0) / step))
        for k in range(count + 1):
            t = t0 + k * step
            self.decision(t, seat, **{name: value(t) if callable(value) else value for name, value in fields.items()})

    def idle(self, t0, t1, *seats, **fields):
        for seat in seats or range(2 * self.size):
            self.hold(seat, t0, t1, 1.0, **fields)

    def fire(self, t, seat, target, starts=1, **fields):
        self.rows.append({"type": "fire", "t": t, "seat": seat, "target": target, "mount": 0, "weapon": "PPC", "starts": starts,
                          "rounds": 1 if starts else 0, "missiles": 0, "beam_damage": 0 if starts else 0.3, "airborne": False, **fields})

    def hit(self, t, seat, victim, damage=10.0, friendly=False):
        self.rows.append({"type": "hit", "t": t, "seat": seat, "victim": victim, "region": "Hull", "damage": damage, "friendly": friendly})

    def death(self, t, seat, killer):
        self.hit(t, killer, seat, 5.0)
        self.rows.append({"type": "death", "t": t, "seat": seat, "killer": killer, "friendly": False})

    def jump(self, kind, t, seat, target=-1):
        self.rows.append({"type": kind, "t": t, "seat": seat, "target": target})

    def finish(self, t, winner="A", spot=None):
        dead = {row["seat"] for row in self.rows if row["type"] == "death"}
        for seat in range(2 * self.size):
            counts = {name: sum(1 for row in self.rows if row["type"] == kind and row["seat"] == seat)
                      for name, kind in (("takeoffs", "takeoff"), ("air_shots", "air_shot"), ("height_shots", "height_shot"),
                                         ("covered_shots", "covered_shot"), ("covered_returns", "covered_return"))}
            damage = sum(row["damage"] for row in self.rows if row["type"] == "hit" and row["seat"] == seat and not row["friendly"])
            self.rows.append({"type": "seat_result", "t": t, "seat": seat, "team": seat // self.size, "alive": seat not in dead,
                              "kills": 0, "damage": damage, "friendly_damage": 0, "spot_damage": (spot or {}).get(seat, 0.0), **counts})
        alive = [sum(1 for seat in range(2 * self.size) if seat // self.size == team and seat not in dead) for team in (0, 1)]
        self.rows.append({"type": "result", "t": t, "winner_team": {"A": 0, "B": 1}.get(winner, -1), "winner": winner,
                          "timeout": bool(alive[0] and alive[1]), "alive": alive, "damage": [0, 0], "friendly_damage": [0, 0],
                          "spot_damage": [0, 0]})

    def text(self):
        return "".join(json.dumps(row) + "\n" for row in sorted(self.rows, key=lambda row: row["t"]))


class AccountCase(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)

    def write(self, content, name="2v2-f3-a0.jsonl"):
        path = Path(self.folder.name) / name
        path.write_text(content if isinstance(content, str) else content.text(), encoding="utf-8")
        return path

    def analyse(self, content):
        return account.analyse(self.write(content))

    def found(self, result, topic, reading=None, seat=None):
        return [i for i in result.incidents if i.topic == topic and reading in (None, i.reading) and seat in (None, i.seat)]

    def one(self, result, topic, reading, seat=None):
        matches = self.found(result, topic, reading, seat)
        self.assertEqual(len(matches), 1, [(i.topic, i.reading, i.seat, i.text) for i in result.incidents if i.topic == topic])
        return matches[0]


class DamagedTraces(AccountCase):
    def test_empty_file_says_so_and_fails_the_run(self):
        path = self.write("")
        result = account.analyse(path)
        self.assertFalse(result.usable)
        self.assertIn("No usable record", account.render(result))
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(account.main([str(path)]), 1)

    def test_unreadable_lines_are_listed_by_number_and_the_rest_is_used(self):
        m = Match()
        m.idle(0, 6)
        m.finish(6.0)
        good = m.text().splitlines()
        bad = ["this is not json", "[1, 2, 3]", '{"t": 1.0, "seat": 0}', '{"type": "decision", "seat": 0}',
               '{"type": "decision", "t": NaN, "seat": 0}', '{"type": "decision", "t": 2.0, "seat": "two"}',
               '{"type": "fire", "t": 2.0, "seat": -4, "target": 1}', '{"type": "hit", "t": 2.0, "seat": 0, "victim": null, "damage": 3}',
               '{"type": "hit", "t": 2.0, "seat": 0, "victim": 2, "damage": "lots"}', '{"type": "telemetry_v9", "t": 2.0}', "",
               '{"type": "decision", "t": 3.0, "seat": 1, "pos": "nowhere", "direct_seats": "all", "ready_guns": [1, "x"],'
               ' "request": 5, "motor": null, "floor_m": "high", "team_alive": 1.5}']
        result = self.analyse("\n".join(good[:10] + bad + good[10:]) + "\n")
        self.assertEqual(len(result.trace.problems), 9)
        self.assertEqual({int(problem[1:problem.index(":")]) for problem in result.trace.problems}, set(range(11, 20)))
        self.assertEqual(result.trace.unknown, {"telemetry_v9": 1})
        text = account.render(result)
        self.assertIn("9 unusable lines", text)
        self.assertIn("L11: not valid JSON", text)
        self.assertIn("`telemetry_v9`", text)
        self.assertIn("Result: A won", text)
        self.assertEqual(result.trace.counts["decision"], 4 * 7 + 1)  # the half-broken decision still counts, with its fields unknown

    def test_a_trace_cut_off_mid_record_is_reported_as_interrupted(self):
        m = Match()
        m.idle(0, 5)
        m.fire(2.0, 0, 2)
        m.hit(2.1, 0, 2)
        text = m.text()
        result = self.analyse(text + text.splitlines()[-1][:25])
        rendered = account.render(result)
        self.assertIn("cut off mid-record", rendered)
        self.assertIn("No `result` record", rendered)
        self.assertIn("alive when the trace stops", rendered)
        self.assertNotIn("alive at the end", rendered)

    def test_gzipped_traces_read_the_same_and_a_broken_stream_keeps_what_came_before(self):
        m = Match()
        m.idle(0, 30)
        m.fire(2.0, 0, 2)
        m.finish(30.0)
        plain = account.render(self.analyse(m))
        packed = Path(self.folder.name) / "2v2-f3-a0.jsonl.gz"
        packed.write_bytes(gzip.compress(m.text().encode()))
        result = account.analyse(packed)
        self.assertEqual(result.trace.name, "2v2-f3-a0")
        self.assertEqual(account.render(result).replace(".jsonl.gz", ".jsonl"), plain)
        packed.write_bytes(packed.read_bytes()[:-200])
        result = account.analyse(packed)
        self.assertTrue(result.usable)
        self.assertIn("The gzip stream is cut short", account.render(result))
        self.assertIn("No `result` record", account.render(result))

    def test_events_alone_without_header_spawns_or_decisions(self):
        rows = [{"type": "fire", "t": 1.0, "seat": 0, "target": 3}, {"type": "hit", "t": 1.2, "seat": 0, "victim": 3, "damage": 12}]
        result = self.analyse("".join(json.dumps(row) + "\n" for row in rows))
        text = account.render(result)
        self.assertIn("No `match` header", text)
        self.assertIn("Seats without a spawn record: 0, 3", text)
        self.assertIn("unknown, so team measures leave them out", text)
        self.assertIn("No decision sample records sight", text)
        self.assertIn("No decision sample carries a position", text)
        self.assertIn("- Not assessable from this trace.", text)
        self.assertIn("No spawn records, so which seats carry jets is unknown", text)
        self.assertEqual(result.incidents, [])

    def test_a_second_match_in_the_same_file_is_left_out(self):
        first, second = Match(), Match()
        first.idle(0, 3)
        first.finish(3.0)
        second.idle(0, 3)
        result = self.analyse(first.text() + second.text())
        self.assertEqual(result.trace.counts["spawn"], 4)
        self.assertTrue(any("starts a second match" in note for note in result.trace.notes))

    def test_out_of_order_records_are_sorted_and_noted(self):
        m = Match()
        m.idle(0, 8)
        m.finish(8.0)
        lines = m.text().splitlines()
        result = self.analyse("\n".join(lines[:6] + lines[20:26] + lines[6:20] + lines[26:]) + "\n")
        self.assertTrue(any("out of time order" in note for note in result.trace.notes))
        for series in result.trace.samples.values():
            self.assertEqual(series.times, sorted(series.times))

    def test_totals_that_disagree_with_the_events_are_listed(self):
        m = Match(jets=(0,))
        m.idle(0, 5)
        m.jump("takeoff", 1.0, 0)
        m.jump("land", 2.0, 0)
        m.hit(3.0, 0, 2, 40.0)
        m.finish(5.0)
        for row in m.rows:
            if row["type"] == "seat_result" and row["seat"] == 0:
                row.update(takeoffs=3, damage=90.0, alive=False)
        text = account.render(self.analyse(m))
        self.assertIn("Seat 0: seat_result takeoffs=3, 1 `takeoff` records", text)
        self.assertIn("Seat 0: seat_result damage 90, hit records 40", text)
        self.assertIn("Seat 0: seat_result says destroyed, and no death record exists", text)


class Crossings(AccountCase):
    def advance(self, m, seat=0, target=2, **fields):
        """Seat walks 80 m toward a stationary focus in 10 s."""
        m.hold(seat, 5, 15, 0.5, target=target, direct=True, track_age_s=0.0, range_m=lambda t: 400 - 8 * (t - 5),
               pos=lambda t: [8 * (t - 5), 0, 0], direct_seats=[target], **fields)

    def scene(self, **kwargs):
        m = Match(size=3, **kwargs)
        m.idle(0, 20, 1, 2, 4, 5)
        m.idle(0, 4, 0)
        m.hold(3, 0, 20, 1.0, pos=[400, 0, 0])
        return m

    def test_unsupported_and_seen_is_negative(self):
        m = self.scene()
        self.advance(m)
        m.hold(4, 5, 15, 1.0, direct_seats=[0], pos=[4000, 0, 0])
        m.hit(9.0, 4, 0, 30.0)
        result = self.analyse(m)
        row = self.one(result, "crossing", "negative", seat=0)
        self.assertIn("Closed 80 m on seat 2", row.text)
        self.assertIn("no covering ally, no teammate within 150 m, 3 of its team alive", row.text)
        self.assertIn("Up to 1 opposing seats had direct sight", row.text)
        self.assertIn("Took 30 damage", row.text)
        self.assertRegex(row.evidence, r"^L\d+–L\d+; covering_allies=0 and nearby_allies_150m=0 on L\d+–L\d+")

    def test_unsupported_but_unseen_and_unhurt_is_ambiguous(self):
        m = self.scene()
        self.advance(m)
        row = self.one(self.analyse(m), "crossing", "ambiguous", seat=0)
        self.assertIn("No opposing seat had direct sight of it in any sample", row.text)
        self.assertIn("unexposed as far as the trace shows", row.text)

    def test_an_advance_across_two_foci_names_both(self):
        m = self.scene()
        m.hold(0, 5, 15, 0.5, target=lambda t: 2 if t < 10 else 3, direct=True, track_age_s=0.0, range_m=300,
               pos=lambda t: [8 * (t - 5), 0, 0], covering_allies=1)
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] in (2, 3))]
        m.hold(2, 0, 20, 1.0, pos=[400, 0, 0])
        m.hold(3, 0, 20, 1.0, pos=[400, 30, 0])
        row = self.one(self.analyse(m), "crossing", "positive", seat=0)
        self.assertIn("on seats 2, 3 in turn", row.text)

    def test_covered_advance_is_positive(self):
        m = self.scene()
        self.advance(m, covering_allies=2, nearby_allies_150m=0)
        row = self.one(self.analyse(m), "crossing", "positive", seat=0)
        self.assertIn("covering ally recorded for 100% of the advance (up to 2)", row.text)

    def test_a_nearby_teammate_without_cover_is_ordinary(self):
        m = self.scene()
        self.advance(m, nearby_allies_150m=1)
        self.one(self.analyse(m), "crossing", "ordinary", seat=0)

    def test_the_last_survivor_has_nobody_to_wait_for(self):
        m = self.scene()
        self.advance(m, team_alive=1)
        row = self.one(self.analyse(m), "crossing", "ordinary", seat=0)
        self.assertIn("last living seat of its team", row.text)

    def test_lights_and_stale_tracks_are_left_out(self):
        m = self.scene(weights={0: "light"})
        self.advance(m)
        result = self.analyse(m)
        self.assertEqual(self.found(result, "crossing"), [])
        self.assertIn("1 light seat left out", account.render(result))
        m = self.scene()
        m.hold(0, 5, 15, 0.5, target=2, track_age_s=5.0, range_m=300, pos=lambda t: [8 * (t - 5), 0, 0])
        self.assertEqual(self.found(self.analyse(m), "crossing"), [])

    def test_missing_support_fields_are_reported_as_missing(self):
        m = self.scene()
        self.advance(m, covering_allies=None, nearby_allies_150m=None)
        row = self.one(self.analyse(m), "crossing", "ambiguous", seat=0)
        self.assertIn("is missing for most of it", row.text)

    def test_the_pilots_own_track_is_the_goal_when_recorded(self):
        m = self.scene()
        # The focus itself retreats as fast as the seat walks, but the recorded track stays put, as a delayed track would.
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] == 2)]
        m.hold(2, 0, 20, 0.5, pos=lambda t: [400 + 8 * max(0, t - 5), 0, 0])
        self.advance(m, track_pos=[400, 0, 0])
        result = self.analyse(m)
        self.assertEqual(len(self.found(result, "crossing", seat=0)), 1)
        self.assertNotIn("Closure was measured against", account.render(result))


class Guns(AccountCase):
    def scene(self):
        m = Match()
        m.idle(0, 30, 1, 2, 3)
        m.idle(0, 9, 0)
        m.idle(21, 30, 0)
        return m

    def sight(self, m, t0, t1, **fields):
        m.hold(0, t0, t1, 0.5, target=2, direct=True, track_age_s=0.0, range_m=300, direct_seats=[2], **fields)
        m.decision(t1 + 0.5, 0, target=2, track_age_s=0.5, range_m=300)

    def test_dry_exposure_with_a_clear_ready_gun_is_negative(self):
        m = self.scene()
        self.sight(m, 10, 13, ready_guns=[0], clear_guns=[0])
        row = self.one(self.analyse(m), "exposure", "negative", seat=0)
        self.assertIn("Direct sight of its focus, seat 2, for 3.5 s; a ready gun had a clear lane for 3.5 s", row.text)
        self.assertIn("scripted reason `fight`", row.evidence)

    def test_dry_exposure_while_hot_or_holding_for_a_wingman_is_ambiguous(self):
        for fields in ({"heat_frac": 0.95}, {"lane_hold_s": lambda t: t - 10}):
            m = self.scene()
            self.sight(m, 10, 13, ready_guns=[0], clear_guns=[0], **fields)
            result = self.analyse(m)
            self.assertEqual(self.found(result, "exposure", "negative"), [], fields)
            self.one(result, "exposure", "ambiguous", seat=0)

    def test_screened_muzzles_are_named(self):
        m = self.scene()
        self.sight(m, 10, 12, ready_guns=[0, 1], clear_guns=[])
        row = self.one(self.analyse(m), "exposure", "negative", seat=0)
        self.assertIn("ready guns had no terrain-clear muzzle lane in any sample", row.text)
        self.assertIn("ready_guns [0,1], clear_guns []", row.evidence)

    def test_exposure_without_a_ready_gun_is_not_held_against_the_seat(self):
        m = self.scene()
        m.decision(25.0, 0, target=2, direct=True, ready_guns=[0], clear_guns=[0], direct_seats=[2])  # it does carry a gun
        m.fire(25.1, 0, 2)
        self.sight(m, 10, 12)
        result = self.analyse(m)
        row = self.one(result, "exposure", "ambiguous", seat=0)
        self.assertIn("no unguided gun was ready and in range in any sample", row.text)
        self.assertEqual(self.found(result, "exposure", "negative"), [])

    def test_short_clear_lane_is_ambiguous(self):
        m = self.scene()
        m.hold(0, 10, 11, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0])
        m.decision(11.5, 0, target=2)
        self.one(self.analyse(m), "exposure", "ambiguous", seat=0)

    def test_prompt_release_is_positive_and_a_later_one_ordinary(self):
        m = self.scene()
        self.sight(m, 10, 12, ready_guns=[0], clear_guns=[0])
        m.fire(10.3, 0, 2)
        row = self.one(self.analyse(m), "exposure", "positive", seat=0)
        self.assertIn("first release 0.30 s after a ready gun first had a clear lane", row.text)
        m = self.scene()
        self.sight(m, 10, 12, ready_guns=[0], clear_guns=[0])
        m.fire(11.6, 0, 2)
        self.one(self.analyse(m), "exposure", "ordinary", seat=0)

    def test_sight_that_was_already_open_or_never_closes_is_not_a_brief_exposure(self):
        m = Match()
        m.idle(0, 10, 1, 2, 3)
        m.hold(0, 0, 10, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0])
        self.assertEqual(self.found(self.analyse(m), "exposure"), [])

    def test_long_wait_on_a_clear_lane_is_a_release_incident(self):
        m = self.scene()
        m.hold(0, 9, 23, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0],
               motor={"twisting": False, "trigger": 4, "tapped": 0})
        m.fire(15.0, 0, 2)
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] == 0 and row["direct"] is False)]
        row, after = self.found(self.analyse(m), "release", "negative", seat=0)
        self.assertIn("first new release 6.0 s after a ready gun first had a clear lane", row.text)
        self.assertIn("motor trigger set 100% of it", row.evidence)
        self.assertIn("after a release at 15.0, with no further release in that span", after.text)

    def test_a_long_spell_after_the_first_release_is_measured_too(self):
        m = self.scene()
        m.hold(0, 9, 23, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0])
        m.fire(9.5, 0, 2)
        m.fire(17.0, 0, 2)
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] == 0 and row["direct"] is False)]
        result = self.analyse(m)
        rows = self.found(result, "release", "negative", seat=0)
        self.assertEqual(len(rows), 2)
        self.assertIn("a ready gun kept a clear lane for 7.5 s after a release at 9.5, until the next one", rows[0].text)
        self.assertIn("a ready gun kept a clear lane for 6.2 s after a release at 17.0, with no further release in that span", rows[1].text)
        self.assertIn("A: 1 clear-lane span with a new release; median wait 0.50 s, 100% within 0.5 s; 2 spells of 4 s or more",
                      account.render(result))

    def test_a_burning_beam_is_not_a_new_release(self):
        m = self.scene()
        m.hold(0, 9, 23, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0])
        for k in range(30):
            m.fire(9.0 + 0.1 * k, 0, 2, starts=0)
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] == 0 and row["direct"] is False)]
        row = self.one(self.analyse(m), "release", "negative", seat=0)
        self.assertIn("with no new release in that span", row.text)

    def test_twisting_away_explains_a_wait(self):
        m = self.scene()
        m.hold(0, 9, 23, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0], twisting=True)
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] == 0 and row["direct"] is False)]
        result = self.analyse(m)
        self.assertEqual(self.found(result, "release", "negative"), [])
        self.one(result, "release", "ambiguous", seat=0)


class FireControl(AccountCase):
    """The detailed recorder's command-translator gate turns an unexplained wait into a recorded mechanism."""

    def wait(self, **control):
        m = Match(pilots=("neural", "scripted_v2"))
        m.idle(0, 30, 1, 2, 3)
        m.idle(0, 9, 0)
        m.hold(0, 10, 20, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0, 1], clear_guns=[0, 1],
               torso_yaw_deg=89.0, motor={"twisting": False, "trigger": 0, "tapped": 0, "yaw_deg": 140.0},
               fire_control={"gate": "checked_mounts", "aim_tolerance_deg": 0.2, "torso_error_deg": 30.0, "arm_error_deg": 12.0,
                             "aim_rejected_mounts": [], "ally_blocked_mounts": [], "pre_lane_groups": 3, "post_lane_groups": 3,
                             "post_heat_budget_groups": 3, "charged_release_mounts": [], **control})
        return self.analyse(m)

    def test_aim_off_the_sightline_is_the_flagged_pattern_with_its_mechanism(self):
        result = self.wait(aim_rejected_mounts=[0, 1])
        row = self.one(result, "release", "negative", seat=0)
        self.assertIn("The command translator recorded aim outside tolerance on every clear mount for 100% of the untriggered samples",
                      row.text)
        self.assertIn("median error torso 30.0°, arm 12.0°, tolerance 0.20°; torso yaw 51° short of the commanded yaw", row.evidence)
        text = account.render(result)
        self.assertIn("by what the command translator recorded: aim outside tolerance on every clear mount 100%", text)
        self.assertIn("quoted as the mechanism that stopped a release, for scripted and neural seats alike", text)
        self.assertNotIn("so aim alignment is unknown", text)

    def test_a_teammate_in_the_lane_or_the_heat_budget_is_ordinary(self):
        for control in ({"ally_blocked_mounts": [0, 1]}, {"post_heat_budget_groups": 0}, {"gate": "heat_ceiling"}):
            result = self.wait(**control)
            self.assertEqual(self.found(result, "release", "negative"), [], control)
            self.one(result, "release", "ordinary", seat=0)

    def test_a_request_that_suppresses_fire_is_left_open(self):
        row = self.one(self.wait(gate="escape"), "release", "ambiguous", seat=0)
        self.assertIn("recorded its `escape` gate for 100% of the untriggered samples: the request itself suppressed fire", row.text)

    def test_an_unexplained_mount_condition_stays_negative(self):
        row = self.one(self.wait(aim_rejected_mounts=[0]), "release", "negative", seat=0)
        self.assertIn("recorded another mount condition", row.text)

    def test_a_gauss_rifle_that_passed_the_recorded_checks_is_named(self):
        m = Match(pilots=("neural", "scripted_v2"))
        for row in m.rows:
            if row["type"] == "spawn" and row["seat"] == 0:
                row["weapons"] = [{"mount": 0, "weapon": "ERPPC"}, {"mount": 1, "weapon": "GaussRifle"}]
        m.idle(0, 30, 1, 2, 3)
        m.idle(0, 9, 0)
        m.hold(0, 10, 20, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0, 1], clear_guns=[0, 1],
               fire_control={"gate": "checked_mounts", "aim_tolerance_deg": 0.2, "torso_error_deg": 1.4, "arm_error_deg": 1.4,
                             "aim_rejected_mounts": [0], "ally_blocked_mounts": [], "pre_lane_groups": 0, "post_lane_groups": 0,
                             "post_heat_budget_groups": 0, "charged_release_mounts": []})
        result = self.analyse(m)
        row = self.one(result, "release", "negative", seat=0)
        self.assertIn("recorded a Gauss rifle short of its own charge and release thresholds, with any other clear mount outside aim "
                      "tolerance for 100%", row.text)
        self.assertIn("median error torso 1.4°, arm 1.4°, tolerance 0.20°", row.evidence)
        self.assertIn("A Gauss rifle is never listed in `aim_rejected_mounts`", account.render(result))

    def test_a_charged_release_counts_as_a_trigger(self):
        result = self.wait(aim_rejected_mounts=[0, 1], charged_release_mounts=[0])
        row = self.one(result, "release", "negative", seat=0)
        self.assertIn("motor trigger set 100% of it", row.evidence)
        self.assertNotIn("fire_control:", row.evidence)


class ReturnFire(AccountCase):
    def scene(self, **fields):
        m = Match()
        m.idle(0, 12, 1, 3)
        m.hold(0, 0, 12, 0.5, target=2, direct=True, direct_seats=[2], **fields)
        m.hold(2, 0, 12, 0.5, target=0, direct=True, direct_seats=[0])
        return m

    def stats(self, result):
        return " ".join(finding.stats[0] for finding in result.findings if finding.topic == "reply" and finding.stats)

    def test_a_new_release_in_a_later_decision_interval_is_return_fire(self):
        m = self.scene()
        m.fire(5.0, 2, 0)
        m.fire(5.9, 0, 2)
        result = self.analyse(m)
        row = self.one(result, "reply", "positive", seat=0)
        self.assertIn("a new release on seat 2 followed 0.90 s later", row.text)

    def test_a_release_sooner_than_a_reaction_time_is_not_an_example(self):
        m = self.scene()
        m.fire(5.10, 2, 0)
        m.fire(5.20, 0, 2)
        result = self.analyse(m)
        self.assertEqual(self.found(result, "reply", "positive", seat=0), [])
        row = self.one(result, "reply", "ordinary", seat=0)
        self.assertIn("sooner than a pilot's reaction time, so the two releases may be unrelated", row.text)
        self.assertIn("Return fire within 2 s on 1 (100%)", self.stats(result))

    def test_shots_in_the_same_decision_interval_are_simultaneous(self):
        m = self.scene()
        m.fire(5.02, 2, 0)
        m.fire(5.05, 0, 2)
        self.assertEqual(self.found(self.analyse(m), "reply", "positive", seat=0), [])

    def test_no_return_fire_is_indexed_only_with_a_clear_ready_gun(self):
        m = self.scene(ready_guns=[0], clear_guns=[0])
        m.fire(5.0, 2, 0)
        row = self.one(self.analyse(m), "reply", "negative", seat=0)
        self.assertIn("although a ready gun had a clear lane on it for 2.0 s of them", row.text)
        m = self.scene()
        m.fire(5.0, 2, 0)
        result = self.analyse(m)
        self.assertEqual(self.found(result, "reply"), [])
        self.assertIn("Return fire within 2 s on 0 (0%)", self.stats(result))

    def test_a_beam_already_burning_counts_for_the_arena_rate_only(self):
        m = self.scene(ready_guns=[0], clear_guns=[0])
        for k in range(40):
            m.fire(4.0 + 0.1 * k, 0, 2, starts=0)
        m.fire(5.0, 2, 0)
        result = self.analyse(m)
        self.assertEqual(self.found(result, "reply", seat=0), [])
        self.assertIn("1 only by a beam that was already burning", self.stats(result))

    def test_a_seat_destroyed_inside_the_window_had_no_opportunity(self):
        m = self.scene(ready_guns=[0], clear_guns=[0])
        m.fire(5.0, 2, 0)
        m.death(5.5, 0, 2)
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] == 0 and row["t"] > 5.5)]
        self.assertEqual(self.found(self.analyse(m), "reply", seat=0), [])


class IdleGuns(AccountCase):
    def scene(self, **fields):
        m = Match()
        m.idle(0, 60, 1, 2, 3, **({"spot_damage": 0.0} if "spot_damage" in fields else {}))
        m.hold(0, 0, 60, 1.0, **fields)
        m.fire(2.0, 2, 1)
        m.hit(2.2, 2, 1)
        m.fire(5.0, 0, 2)
        return m

    def test_a_long_gap_is_negative_when_spot_credit_is_ruled_out(self):
        m = self.scene()
        m.fire(40.0, 0, 2)
        m.finish(60.0)
        result = self.analyse(m)
        row, later = self.found(result, "idle", "negative", seat=0)
        self.assertIn("No release for 35.0 s, from 5.0 to its next release or spot credit; 20.0 s beyond the 15 s allowance", row.text)
        self.assertIn("seat_result spot_damage 0", row.evidence)
        self.assertIn("from 40.0 to the end of the match; 5.0 s beyond", later.text)

    def test_unknown_spot_credit_timing_makes_it_ambiguous(self):
        m = self.scene()
        m.fire(40.0, 0, 2)
        m.finish(60.0, spot={0: 250.0})
        result = self.analyse(m)
        self.assertEqual(self.found(result, "idle", "negative", seat=0), [])
        row = self.found(result, "idle", "ambiguous", seat=0)[0]
        self.assertIn("it earned 250 spot credit in the match, at times this trace does not give", row.text)
        self.assertIn("Decision samples carry no running `spot_damage`", account.render(result))

    def test_running_spot_credit_counts_as_activity(self):
        m = self.scene(spot_damage=lambda t: 10.0 * min(t, 30.0))
        m.finish(60.0, spot={0: 300.0})
        result = self.analyse(m)
        row = self.one(result, "idle", "negative", seat=0)
        self.assertIn("No release or spot credit for 30.0 s, from 30.0 to the end of the match", row.text)
        self.assertNotIn("Decision samples carry no running `spot_damage`", account.render(result))

    def test_no_hostile_hit_means_no_idle_clock(self):
        m = Match()
        m.idle(0, 60)
        result = self.analyse(m)
        self.assertEqual(self.found(result, "idle"), [])
        self.assertIn("the fight never started by the arena's definition", account.render(result))


class Tracking(AccountCase):
    def test_no_track_while_a_teammate_has_sight_is_negative(self):
        m = Match()
        m.idle(0, 40, 2, 3)
        m.hold(0, 0, 3, 1.0, target=2, direct=True, direct_seats=[2])
        m.hold(0, 4, 40, 1.0)
        m.hold(1, 0, 40, 1.0, target=2, direct=True, direct_seats=[2])
        row = self.one(self.analyse(m), "tracking", "negative", seat=0)
        self.assertIn("No direct sight of any opposing seat and no track newer than 8 s for 36.0 s", row.text)
        self.assertIn("A teammate had direct sight of an opposing seat for 100% of it", row.text)

    def test_no_track_for_the_whole_team_is_ordinary(self):
        m = Match()
        m.idle(0, 40, 1, 2, 3)
        m.hold(0, 0, 3, 1.0, target=2, direct=True, direct_seats=[2])
        m.hold(0, 4, 40, 1.0)
        self.one(self.analyse(m), "tracking", "ordinary", seat=0)

    def test_teammates_whose_focus_flips_together_are_one_row(self):
        m = Match(size=3)
        m.idle(0, 20, 3, 4, 5)
        for seat in (0, 1):
            m.hold(seat, 0, 20, 0.5, target=lambda t: 3 if (int(2 * t) % 2 == 0 or not 5 <= t <= 7.5) else 4, direct=True,
                   direct_seats=[3, 4], ready_guns=[0], clear_guns=[0])
        m.hold(2, 0, 20, 0.5, target=3, direct=True, direct_seats=[3])
        row = self.one(self.analyse(m), "tracking", "negative")
        self.assertIn("Focus changed 6 times in 2.5 s (3→4→3→4→3→4→3), together with seat 1", row.text)
        self.assertIn("no new release during it although a ready gun had a clear lane", row.text)

    def test_focus_changes_with_releases_are_ordinary(self):
        m = Match(size=3)
        m.idle(0, 20, 1, 2, 3, 4, 5)
        m.hold(0, 0, 20, 0.5, target=lambda t: 3 if (int(2 * t) % 2 == 0 or not 5 <= t <= 7.5) else 4, direct=True, direct_seats=[3, 4])
        m.fire(6.0, 0, 3)
        row = self.one(self.analyse(m), "tracking", "ordinary", seat=0)
        self.assertIn("1 new release came during it", row.text)

    def test_a_focus_kept_until_destroyed_is_positive(self):
        m = Match()
        m.idle(0, 20, 1, 3)
        m.hold(0, 0, 20, 0.5, target=2, direct=True, direct_seats=[2])
        m.hold(2, 0, 12, 0.5)
        m.hit(8.0, 0, 2, 60.0)
        m.death(12.0, 2, 0)
        row = self.one(self.analyse(m), "tracking", "positive", seat=0)
        self.assertIn("Kept seat 2 as its focus for 12.0 s up to that seat's destruction, with own direct sight for 100% of it, "
                      "and landed 65 damage on it", row.text)

    def test_bursts_without_own_sight_split_by_whether_a_teammate_spotted(self):
        m = Match()
        m.idle(0, 20, 1, 2, 3)
        m.hold(0, 0, 9, 1.0, target=2, direct=False, spotted=True, track_age_s=0.2)
        m.hold(0, 10, 20, 1.0, target=2, direct=False, spotted=False, track_age_s=6.0, radio_only=True)
        for t in (3.0, 6.0, 12.0):
            m.fire(t, 0, 2)
        result = self.analyse(m)
        self.assertIn("2 bursts begun on a teammate's spot, without own sight of the focus (on seat 2)",
                      self.one(result, "tracking", "positive", seat=0).text)
        row = self.one(result, "tracking", "ambiguous", seat=0)
        self.assertIn("1 burst begun with no own sight of the focus and no teammate's spot on it", row.text)
        self.assertIn("Track up to 6.0 s old", row.text)


class Terrain(AccountCase):
    def test_a_spell_on_high_ground_with_hits_is_positive_and_one_without_contact_ordinary(self):
        m = Match()
        m.idle(0, 40, 2, 3)
        m.hold(0, 0, 40, 1.0, floor_m=lambda t: 62.0 if 10 <= t <= 30 else 20.0, target=2, direct=True, direct_seats=[2])
        m.hold(1, 0, 40, 1.0, floor_m=lambda t: 55.0 if 10 <= t <= 30 else 20.0)
        m.fire(15.0, 0, 2)
        m.hit(15.2, 0, 2, 25.0)
        result = self.analyse(m)
        row = self.one(result, "upper", "positive", seat=0)
        self.assertIn("On surveyed ground of 50 m or more for 21.0 s (floor up to 62 m)", row.text)
        self.assertIn("1 new release, 1 of them from 10 m or more above the ground under the seat shot at; 25 damage landed, 0 taken",
                      row.text)
        self.one(result, "upper", "ordinary", seat=1)
        self.assertIn("A: 52% of sampled seat time on surveyed ground of 50 m or more", account.render(result))

    def test_recorded_upper_route_legs_are_indexed_and_their_absence_is_stated(self):
        m = Match()
        m.idle(0, 40, 1, 3)
        m.hold(2, 0, 40, 1.0, floor_m=10.0)
        m.hold(0, 0, 40, 1.0, floor_m=lambda t: 20.0 + min(max(t - 10, 0), 12), high_route_legs=lambda t: int(t >= 10),
               target=2, direct=True, direct_seats=[2])
        m.fire(25.0, 0, 2)
        result = self.analyse(m)
        row = self.one(result, "upper", "positive", seat=0)
        self.assertIn("An upper-route leg was recorded (`high_route_legs` 0→1). Over the next 30 s its floor went from 20 m to as "
                      "high as 32 m, with 1 new release, 1 of them from 10 m or more above the ground under the seat shot at", row.text)
        self.assertIn("A: 0% of sampled seat time on surveyed ground of 50 m or more; 1 upper-route leg recorded", account.render(result))
        m = Match()
        m.idle(0, 10)
        self.assertIn("This trace has no `high_route_legs`", account.render(self.analyse(m)))

    def ramp(self, speed, releases=0, slope=0.25):
        """Three teammates 6 m apart on a ramp rising along x, all moving at the given speed."""
        m = Match(size=3)
        m.idle(0, 12, 3, 4, 5)
        for seat in (0, 1, 2):
            x = lambda t, seat=seat: 100.0 + 6.0 * seat + speed * t
            m.hold(seat, 0, 12, 0.5, pos=lambda t, x=x, seat=seat: [x(t), 3.0 * seat, slope * x(t)],
                   floor_m=lambda t, x=x: slope * x(t), nearest_ally_m=6.0)
        # Earlier traffic over the same ground, so the trace holds floor heights around the group.
        for k in range(60):
            m.decision(13.0 + 0.01 * k, 4, pos=[90.0 + 2.0 * k, -4.0 + (k % 5) * 3.0, slope * (90.0 + 2.0 * k)],
                       floor_m=slope * (90.0 + 2.0 * k))
        for k in range(releases):
            m.fire(3.0 + k, 0, 3)
        return m

    def test_teammates_stopped_together_on_a_slope_are_a_ramp_cluster(self):
        result = self.analyse(self.ramp(speed=0.5))
        row = self.one(result, "ramp", "negative")
        self.assertIn("Seats 0, 1, 2 within 18 m of each other on sloped ground (gradient about 0.25", row.text)
        self.assertIn("seats 0, 1, 2 under 2 m/s for", row.text)
        self.assertIn("No release from any of them meanwhile", row.text)
        self.assertIn("seat 0: scripted reason `fight` 100%", row.evidence)

    def test_a_stopped_group_that_is_shooting_may_be_a_firing_line(self):
        row = self.one(self.analyse(self.ramp(speed=0.5, releases=3)), "ramp", "ambiguous")
        self.assertIn("3 new releases meanwhile, so this may be a firing line on a slope and not a queue", row.text)

    def test_a_group_that_keeps_moving_on_a_slope_is_positive(self):
        row = self.one(self.analyse(self.ramp(speed=6.0)), "ramp", "positive")
        self.assertIn("crossed sloped ground together", row.text)

    def test_a_stopped_group_on_flat_ground_is_not_a_ramp_cluster(self):
        result = self.analyse(self.ramp(speed=0.5, slope=0.0))
        self.assertEqual(self.found(result, "ramp"), [])
        self.assertIn("None observed", account.render(result))


class Jumps(AccountCase):
    def scene(self):
        m = Match(jets=(0,))
        m.idle(0, 30, 1, 3)
        m.hold(0, 0, 30, 0.5, target=2)
        return m

    def test_covered_shot_and_return_is_positive(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.jump("takeoff", 10.0, 0, 2)
        for kind in ("air_shot", "height_shot", "covered_shot"):
            m.jump(kind, 11.5, 0, 2)
        m.fire(11.5, 0, 2, airborne=True)
        m.hit(11.6, 0, 2, 30.0)
        m.jump("covered_return", 12.6, 0, 2)
        m.jump("land", 13.0, 0, 2)
        m.finish(30.0)
        result = self.analyse(m)
        row = self.one(result, "jump", "positive", seat=0)
        self.assertIn("released on seat 2, which was hidden at takeoff, through a lane blocked at ground height at +1.5 s, and was back "
                      "out of that seat's sight at +2.6 s. Landed 30 damage", row.text)
        self.assertNotIn("seat_result", " ".join(gap for finding in result.findings for gap in finding.gaps))

    def test_covered_shot_then_landing_in_the_targets_sight_is_negative(self):
        m = self.scene()
        m.hold(2, 0, 30, 0.5, direct_seats=lambda t: [0] if t >= 11 else [])
        m.jump("takeoff", 10.0, 0, 2)
        for kind in ("air_shot", "height_shot", "covered_shot"):
            m.jump(kind, 11.5, 0, 2)
        m.jump("land", 13.0, 0, 2)
        row = self.one(self.analyse(m), "jump", "negative", seat=0)
        self.assertIn("No covered return is recorded. Seat 2 still listed it in direct sight a second after the landing", row.text)

    def test_the_referees_line_check_at_touchdown_settles_the_landing(self):
        for screened, reading, words in (([2], "positive", "seat 2's eyes had no line to its hull (referee check)"),
                                         ([], "negative", "seat 2's eyes still had a line to its hull (referee check)")):
            m = self.scene()
            m.hold(2, 0, 30, 0.5, direct_seats=[0])  # stale by up to a second; the referee's check is the better evidence
            m.jump("takeoff", 10.0, 0, 2)
            for kind in ("air_shot", "height_shot", "covered_shot"):
                m.jump(kind, 11.5, 0, 2)
            m.rows.append({"type": "land", "t": 13.0, "seat": 0, "target": 2, "air_shot_targets": [2],
                           "screened_from_shot_targets": screened})
            result = self.analyse(m)
            self.assertIn(words, self.one(result, "jump", reading, seat=0).text)
            self.assertIn(f"Of 1 landing after an unguided airborne release, {len(screened)} touched down screened", account.render(result))

    def test_a_jumper_destroyed_in_the_air_after_its_shot_did_not_land_in_cover(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.jump("takeoff", 10.0, 0, 2)
        for kind in ("air_shot", "height_shot", "covered_shot"):
            m.jump(kind, 11.5, 0, 2)
        m.death(12.5, 0, 3)
        m.rows = [row for row in m.rows if not (row["type"] == "decision" and row["seat"] == 0 and row["t"] > 12.5)]
        row = self.one(self.analyse(m), "jump", "negative", seat=0)
        self.assertIn("destroyed before a landing was recorded", row.text)
        self.assertIn("It was destroyed in the air 1.0 s after that release", row.text)

    def test_a_usable_gun_needs_a_second_of_clear_lane_in_the_air(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.decision(12.75, 0, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0], grounded=False)
        m.jump("takeoff", 10.0, 0, 2)
        m.jump("land", 13.0, 0, 2)
        result = self.analyse(m)
        self.assertEqual(self.found(result, "jump", "negative", seat=0), [])
        self.assertIn("No ready gun had a clear lane for as long as a second while it was up", self.one(result, "jump", "ambiguous", seat=0).text)

    def test_covered_shot_without_a_verified_return_but_out_of_sight_is_ambiguous(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.jump("takeoff", 10.0, 0, 2)
        for kind in ("air_shot", "height_shot", "covered_shot"):
            m.jump(kind, 11.5, 0, 2)
        m.jump("land", 13.0, 0, 2)
        row = self.one(self.analyse(m), "jump", "ambiguous", seat=0)
        self.assertIn("Seat 2 did not list it in direct sight a second after the landing. The strict check also fails when", row.text)

    def test_height_shot_and_plain_airborne_release_are_told_apart(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.jump("takeoff", 5.0, 0, 2)
        m.jump("air_shot", 6.0, 0, 2)
        m.jump("height_shot", 6.0, 0, 2)
        m.jump("land", 7.0, 0, 2)
        m.jump("takeoff", 15.0, 0, 2)
        m.jump("air_shot", 16.0, 0, 2)
        m.jump("land", 17.0, 0, 2)
        result = self.analyse(m)
        self.assertIn("through a lane blocked at ground height", self.one(result, "jump", "positive", seat=0).text)
        self.assertIn("that was not a height shot", self.one(result, "jump", "ordinary", seat=0).text)

    def test_a_flight_with_a_usable_gun_and_no_release_is_negative(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.hold(0, 10.25, 12.75, 0.5, target=2, direct=True, direct_seats=[2], ready_guns=[0], clear_guns=[0], grounded=False)
        m.jump("takeoff", 10.0, 0, 2)
        m.jump("land", 13.0, 0, 2)
        row = self.one(self.analyse(m), "jump", "negative", seat=0)
        self.assertIn("with no airborne release. A ready gun had a clear lane on its focus for a second or more while it was up", row.text)

    def test_a_lone_hop_nobody_saw_is_ambiguous_and_a_long_move_ordinary(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.jump("takeoff", 10.0, 0)
        m.jump("land", 11.0, 0)
        row = self.one(self.analyse(m), "jump", "ambiguous", seat=0)
        self.assertIn("Nothing recorded separates a hop that gained nothing from a move", row.text)
        m = Match(jets=(0,))
        m.idle(0, 30, 1, 2, 3)
        m.hold(0, 0, 30, 0.5, pos=lambda t: [40.0 * min(max(t - 10, 0), 2), 0, 0])
        m.jump("takeoff", 10.0, 0)
        m.jump("land", 12.0, 0)
        self.assertIn("Moved 80 m", self.one(self.analyse(m), "jump", "ordinary", seat=0).text)

    def test_repeated_hops_without_a_release_are_one_series(self):
        m = self.scene()
        m.hold(2, 0, 30, 0.5, direct_seats=lambda t: [0] if 12 <= t <= 13 else [])
        for k in range(6):
            m.jump("takeoff", 10.0 + 1.5 * k, 0, 2)
            m.jump("land", 10.8 + 1.5 * k, 0, 2)
        m.finish(30.0)
        result = self.analyse(m)
        row = self.one(result, "jump", "negative", seat=0)
        self.assertIn("6 powered flights in 8.3 s with no airborne release: 0.8 s up at the median", row.text)
        self.assertIn("an opposing seat listed it in direct sight in 2", row.text)
        self.assertIn("A: 6 powered flights; 0 with an airborne release", account.render(result))

    def test_jump_records_without_a_takeoff_cannot_be_described(self):
        m = self.scene()
        m.idle(0, 30, 2)
        m.jump("air_shot", 5.0, 0, 2)
        m.jump("land", 6.0, 0, 2)
        row = self.one(self.analyse(m), "jump", "ambiguous", seat=0)
        self.assertIn("2 jump records (air_shot, land) with no recorded takeoff before", row.text)

    def test_absence_of_jumps_is_stated_by_capability(self):
        m = Match(jets=(1,))
        m.idle(0, 10)
        self.assertIn("1 seat with jump jets; no powered takeoff recorded", account.render(self.analyse(m)))
        m = Match()
        m.idle(0, 10)
        self.assertIn("No seat in this match carries jump jets", account.render(self.analyse(m)))


class Wording(AccountCase):
    def busy(self, pilots):
        """A match that trips every topic on both sides."""
        m = Match(size=3, pilots=pilots, jets=(0, 3))
        m.idle(0, 60, 1, 2, 4, 5)
        for seat, foe in ((0, 3), (3, 0)):
            sign = 1 if seat == 0 else -1
            m.hold(seat, 0, 60, 0.5, target=foe, direct=lambda t: 10 <= t <= 14 or 30 <= t <= 40, track_age_s=0.0,
                   range_m=300, direct_seats=lambda t, foe=foe: [foe] if 10 <= t <= 14 or 30 <= t <= 40 else [],
                   ready_guns=[0], clear_guns=lambda t: [0] if 10 <= t <= 14 or 30 <= t <= 40 else [],
                   pos=lambda t, sign=sign, seat=seat: [1000.0 * seat + sign * 9.0 * min(t, 20), 0, 0],
                   reason="trade", motor_mode="repeek", floor_m=lambda t: 60.0 if t > 41 else 5.0)
            m.jump("takeoff", 20.0, seat, foe)
            m.jump("land", 21.0, seat, foe)
            m.fire(31.0, seat, foe)
            m.hit(31.2, seat, foe, 20.0)
        m.finish(60.0, winner="draw")
        return m

    def test_no_account_attributes_a_purpose_to_any_seat(self):
        for pilots in (("neural", "neural"), ("scripted_v2", "neural"), ("scripted_v1", "scripted_v2")):
            result = self.analyse(self.busy(pilots))
            self.assertGreaterEqual(len({incident.topic for incident in result.incidents}), 5)
            text = account.render(result, show_all=True)
            for line in text.splitlines():
                stripped = re.sub(r"`[^`]*`", "", line)  # quoted field names and scripted labels are data
                self.assertIsNone(INTENT.search(stripped), line)

    def test_scripted_reason_labels_are_quoted_for_scripted_seats_only(self):
        result = self.analyse(self.busy(("scripted_v2", "neural")))
        scripted = [i for i in result.incidents if i.seat == 0 and "scripted reason" in i.evidence]
        self.assertTrue(scripted)
        self.assertIn("scripted reason `trade`", scripted[0].evidence)
        for incident in result.incidents:
            if incident.seat == 3:
                self.assertNotIn("reason", incident.evidence + incident.text)
                self.assertNotIn("trade", incident.evidence + incident.text)
        text = account.render(result)
        self.assertIn("neural seats have none", text)
        self.assertRegex(text, r"\| 3 · B · neural \|")

    def test_archived_aim_profile_is_labelled(self):
        m = Match()
        m.idle(0, 5)
        self.assertIn("aim profile Elite", account.render(self.analyse(m)))
        m.rows[0]["elite"] = False
        self.assertIn("aim profile not Elite", account.render(self.analyse(m)))
        del m.rows[0]["elite"]
        self.assertIn("aim profile not recorded", account.render(self.analyse(m)))


class Report(AccountCase):
    def test_ordinary_periods_and_stretches_sit_beside_the_flagged_ones(self):
        m = Match()
        m.idle(0, 60, 1, 3)
        m.hold(0, 0, 60, 0.5, target=2, direct=lambda t: t >= 20, direct_seats=lambda t: [2] if t >= 20 else [], track_age_s=0.0)
        m.hold(2, 0, 60, 0.5, target=0, direct=lambda t: t >= 20, direct_seats=lambda t: [0] if t >= 20 else [], track_age_s=0.0)
        for t in range(22, 58, 3):
            m.fire(float(t), 0, 2)
            m.hit(t + 0.2, 0, 2, 8.0)
            m.fire(t + 1.0, 2, 0)
        m.finish(60.0, winner="draw")
        text = account.render(self.analyse(m))
        self.assertIn("| 0–20 | approach: no direct sight | 0 / 0 | 0 / 0 | – | ordinary: nothing negative begins here |", text)
        self.assertIn("## Ordinary stretches", text)
        self.assertRegex(text, r"\| 0\.0–60\.0 \| 0 · A · scripted v2 \| 60 \| 67% \| 12 \| 96 \| 0 \| \d+ \|")
        self.assertIn("Draw at the time limit at 60.0 s", text)

    def test_the_index_is_capped_per_topic_and_reading_unless_all_is_asked_for(self):
        m = Match(jets=(0,))
        m.idle(0, 200, 1, 2, 3)
        m.hold(0, 0, 200, 0.5)
        for k in range(12):
            m.jump("takeoff", 10.0 + 12 * k, 0)
            m.jump("land", 11.0 + 12 * k, 0)
        result = self.analyse(m)
        self.assertEqual(len(self.found(result, "jump", "ambiguous")), 12)
        capped, full = account.render(result), account.render(result, show_all=True)
        self.assertIn("2 of 12 incidents", capped)
        self.assertEqual(len(re.findall(r"\| jump \| ambiguous \|", capped)), 2)
        self.assertEqual(len(re.findall(r"\| jump \| ambiguous \|", full)), 12)
        self.assertIn("12 ambiguous (#1, #2)", capped)
        self.assertEqual(len(re.findall(r"\| jump \| ambiguous \|", account.render(result, per=1))), 1)
        self.assertNotIn("| jump |", account.render(result, per=0))

    def test_out_dir_writes_an_account_per_trace_with_an_index_and_json(self):
        good, empty = Match(), ""
        good.idle(0, 5)
        good.finish(5.0)
        paths = [self.write(good, "2v2-f0-a0.jsonl"), self.write(empty, "2v2-f0-a1.jsonl")]
        out = Path(self.folder.name) / "accounts"
        self.assertEqual(account.main([str(path) for path in paths] + ["--out-dir", str(out), "--json"]), 1)
        self.assertEqual(sorted(path.name for path in out.iterdir()),
                         ["2v2-f0-a0.incidents.json", "2v2-f0-a0.md", "2v2-f0-a1.incidents.json", "2v2-f0-a1.md", "INDEX.md"])
        index = (out / "INDEX.md").read_text()
        self.assertIn("[2v2-f0-a0](2v2-f0-a0.md) | A |", index)
        self.assertIn("[2v2-f0-a1](2v2-f0-a1.md) | no result record |", index)
        payload = json.loads((out / "2v2-f0-a0.incidents.json").read_text())
        self.assertEqual(payload["complete"], True)
        self.assertEqual(set(payload["topics"]), set(account.TOPICS))

    def test_a_missing_file_is_an_error_not_a_crash(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            self.assertEqual(account.main([str(Path(self.folder.name) / "absent.jsonl"), "-o", str(Path(self.folder.name) / "x.md")]), 1)
        self.assertIn("absent.jsonl", err.getvalue())


RECORDED = sorted((ROOT / "Saved/match-study/records").glob("*/*.jsonl"))


@unittest.skipUnless(RECORDED, "no recorder traces in Saved/match-study/records")
class RecordedTraces(unittest.TestCase):
    """The recorder's own output, when this checkout has some. Saved/ is not versioned, so this is skipped elsewhere."""

    def test_every_recorded_match_reads_cleanly_and_agrees_with_its_own_totals(self):
        smallest = sorted(RECORDED, key=lambda path: path.stat().st_size)[:3]
        for path in smallest:
            with self.subTest(path=path.name):
                result = account.analyse(path)
                trace = result.trace
                self.assertEqual(trace.problems, [])
                self.assertEqual(trace.unknown, {})
                self.assertIsNotNone(trace.result)
                self.assertEqual(len(trace.spawn), 2 * trace.size)
                # The recorder's per-seat jump totals come from the same collector as its jump events.
                jump = next(finding for finding in result.findings if finding.topic == "jump")
                self.assertEqual([gap for gap in jump.gaps if "seat_result" in gap], [])
                self.assertEqual(sum(1 for seat in trace.seats if seat in trace.death),
                                 2 * trace.size - sum(trace.result["alive"]))
                text = account.render(result)
                for heading in ("## Overview", "## Seats", "## Timeline", "## Ordinary stretches", "## Incident index", "## By topic",
                                "### Crossings", "### Jump shots and landings", "## Evidence and limits"):
                    self.assertIn(heading, text)
                for line in text.splitlines():
                    self.assertIsNone(INTENT.search(re.sub(r"`[^`]*`", "", line)), line)
                for incident in result.incidents:
                    if not trace.scripted(incident.seat):
                        self.assertNotIn("scripted reason", incident.evidence)


if __name__ == "__main__":
    unittest.main()
