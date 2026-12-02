"""Fine-tune the shared actor's jump output using paired, closed-loop Canyon matches."""
import csv
import hashlib
import io
import json
from pathlib import Path
import random
import struct
import subprocess
import tempfile


class JetHead:
    """Locate the jump row in a native pilot. The native evaluator validates the entire input checkpoint."""

    def __init__(self, path):
        self.original = path.read_bytes()
        if len(self.original) < 8:
            raise ValueError(f"truncated checkpoint: {path}")
        magic, hidden = struct.unpack_from("<2I", self.original)
        if magic != 0x37313032 or hidden != 128:
            raise ValueError(f"unsupported Canyon checkpoint: {path}")
        offset = 8
        layers = []
        for _ in range(3):
            if offset + 8 > len(self.original):
                raise ValueError(f"truncated actor layer in {path}")
            inputs, outputs = struct.unpack_from("<2i", self.original, offset)
            if not 0 < inputs <= 1024 or not 0 < outputs <= 1024:
                raise ValueError(f"invalid actor layer in {path}")
            weights = offset + 8
            biases = weights + 4 * inputs * outputs
            offset = biases + 4 * outputs
            if offset > len(self.original):
                raise ValueError(f"truncated actor in {path}")
            layers.append((inputs, outputs))
        if layers not in ([(92, 128), (128, 128), (128, 15)], [(93, 128), (128, 128), (128, 16)],
                          [(99, 128), (128, 128), (128, 16)]):
            raise ValueError(f"unsupported actor shape in {path}: {layers}")
        self.hidden = hidden
        self.weights = weights + 3 * hidden * 4
        self.bias = biases + 3 * 4
        self.initial = (*struct.unpack_from(f"<{hidden}f", self.original, self.weights),
                        struct.unpack_from("<f", self.original, self.bias)[0])

    def checkpoint(self, parameters):
        data = bytearray(self.original)
        struct.pack_into(f"<{self.hidden}f", data, self.weights, *parameters[:-1])
        struct.pack_into("<f", data, self.bias, parameters[-1])
        return data


def score_matches(rows):
    """Reward distinct protected firing windows, retain match performance, charge for unnecessary jumps."""
    if not rows or len({r["parent"] for r in rows}) != 3:
        raise ValueError("jump training needs cases on the Dragon Slayer, Cataphract 3D and Gauss/PPC Timber Wolf")
    if any(r["fit"] not in ("parent", "training") for r in rows):
        raise ValueError("jump training received a reserved evaluation fit")
    points = {"win": 1., "draw": .5, "loss": 0.}
    matches = len(rows)
    score = wins = 0.
    jumps = completed = open_starts = shots = height_shots = completed_matches = 0
    for row in rows:
        launches = int(row["takeoffs"])
        cycles = int(row["complete_flights"])
        air_shots = int(row["air_shot_flights"])
        raised_shots = int(row["height_shot_flights"])
        open_jumps = int(row["open_lane_takeoffs"])
        if not (0 <= cycles <= raised_shots <= air_shots <= launches and 0 <= open_jumps <= launches):
            raise ValueError("inconsistent jump counters in evaluator output")
        own, enemy = float(row["team_damage"]), float(row["enemy_damage"])
        trade = own / (own + enemy) if own + enemy > 0 else .5
        won = points[row["result"]]
        # Cap the benefit of repeated peeks. Count the cost of jumping when a grounded shot was available
        # or when altitude failed to open a firing lane. An always-grounded pilot earns no window credit.
        score += (.35 * min(cycles, 1) + .07 * min(cycles, 2) + .30 * won + .18 * trade
                  + .12 * cycles / max(1, launches) - .12 * min(open_jumps, 4) / 4
                  - .12 * min(launches - raised_shots, 8) / 8)
        wins += won
        jumps += launches
        completed += cycles
        shots += air_shots
        height_shots += raised_shots
        open_starts += open_jumps
        completed_matches += cycles > 0
    return {"objective": score / matches, "match_score": wins / matches, "matches": matches,
            "takeoffs": jumps, "direct_fire_flights": shots, "height_opened_flights": height_shots, "completed": completed,
            "matches_with_cycle": completed_matches, "open_lane_takeoffs": open_starts}


def run(args, executable, map_path, geometry_path, runtime_id):
    if not geometry_path:
        raise ValueError("the jump curriculum needs a runtime with baked firing stations")
    if args.population < 4 or args.population % 2:
        raise ValueError("population must be an even number of at least four")
    dest = args.output_dir.resolve()
    if dest.exists():
        raise ValueError(f"choose a new study directory: {dest}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    initial = args.init.resolve()
    actor = JetHead(initial)
    rng = random.Random(args.seed)
    validation_seed = args.seed + 897131767
    with tempfile.TemporaryDirectory(prefix=".canyon-jumps-", dir=dest.parent) as work:
        stage = Path(work)
        proposal = stage / "proposal.bin"
        training_fits = set()
        def evaluate(parameters, seed, count):
            proposal.write_bytes(actor.checkpoint(parameters))
            command = [executable, proposal, map_path, str(count), str(seed), str(args.threads),
                       "jumps-train", geometry_path]
            proc = subprocess.run(command, text=True, capture_output=True)
            if proc.returncode:
                raise ValueError(f"jump evaluation failed: {proc.stderr.strip() or 'unknown error'}")
            rows = list(csv.DictReader(io.StringIO(proc.stdout)))
            metrics = score_matches(rows)
            training_fits.update(r["parent"] for r in rows)
            return metrics

        center = actor.initial
        best = center
        baseline = evaluate(center, validation_seed, args.val_seeds)
        best_stats = baseline
        history = []
        print(f"Initial jump validation {baseline}", flush=True)
        for epoch in range(args.iters):
            seed = args.seed + 10000019 * (epoch + 1)
            # Perturb only the jump row of the actor. Both signs see identical mechs, terrain and opponents.
            proposals = [center]
            scale = .060 * (.87 ** epoch)
            for pair in range(args.population // 2):
                if pair == 0:
                    direction = [0.] * actor.hidden + [scale * 4.]
                else:
                    direction = [scale * rng.gauss(0., 1.) for _ in range(actor.hidden)]
                    direction.append(scale * 3. * rng.gauss(0., 1.))
                for sign in (-1, 1):
                    proposals.append(tuple(x + sign * d for x, d in zip(center, direction)))
            ranked = [(evaluate(params, seed, args.train_seeds)["objective"], i, params)
                      for i, params in enumerate(proposals)]
            ranked.sort(key=lambda item: (-item[0], item[1]))
            elite = [params for _, _, params in ranked[:max(2, args.population // 4)]]
            center = tuple(sum(values) / len(values) for values in zip(*elite))
            candidates = [ranked[0][2], center]
            validations = [evaluate(params, validation_seed, args.val_seeds) for params in candidates]
            selected = max(range(len(candidates)), key=lambda i: validations[i]["objective"])
            stats = validations[selected]
            improved = stats["objective"] > best_stats["objective"]
            if improved:
                best, best_stats = candidates[selected], stats
            history.append({"iteration": epoch + 1, "train_seed": seed, "validation": stats, "selected": improved})
            print(f"Iteration {epoch + 1}/{args.iters} validation {stats}", flush=True)
        final = actor.checkpoint(best)
        proposal.unlink()
        (stage / "canyon_pilot_candidate.bin").write_bytes(final)
        digest = lambda data: hashlib.sha256(data).hexdigest()
        report = {"runtime_id": runtime_id, "init": str(initial), "init_sha256": digest(actor.original),
                  "candidate_sha256": digest(final), "trainer_sha256": digest(Path(__file__).read_bytes()),
                  "seed": args.seed, "validation_seed": validation_seed, "population": args.population,
                  "train_seeds_per_iteration": args.train_seeds, "validation_seeds": args.val_seeds,
                  "training_fits": sorted(training_fits),
                  "baseline": baseline, "selected": best_stats, "history": history}
        (stage / "training_summary.json").write_text(json.dumps(report, indent=2) + "\n")
        if dest.exists():
            raise ValueError(f"study directory appeared during training: {dest}")
        stage.rename(dest)
    print(dest / "canyon_pilot_candidate.bin")

