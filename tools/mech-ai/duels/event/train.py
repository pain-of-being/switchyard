"""Estimate incremental win probability for each legal tactic from paired futures."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path

os.environ["OPENBLAS_NUM_THREADS"] = "1"
import numpy as np


def read(path):
    with path.open() as f:
        return list(csv.DictReader(f))


def load(folder):
    pos = read(folder / "positions.csv")
    obs = read(folder / "observations.csv")
    ids = {r["position"]: i for i, r in enumerate(pos)}
    observed = [r["position_id"] for r in obs]
    if (
        not ids
        or len(ids) != len(pos)
        or len(observed) != len(ids)
        or set(observed) != ids.keys()
    ):
        raise ValueError("position IDs and observations must match one-to-one")
    if any(
        r["bank"] not in ("train", "validation", "test") or r["event"] not in ("1", "2")
        for r in pos
    ):
        raise ValueError("invalid fixture bank or event")
    x = np.zeros((len(pos), 101), dtype="f")
    for r in obs:
        i = ids[r["position_id"]]
        x[i, :99] = [float(r[f"obs{k}"]) for k in range(99)]
        x[i, 98 + int(pos[i]["event"])] = 1
    if not np.isfinite(x).all():
        raise ValueError("nonfinite observation")
    wins = np.full((len(pos), 2, 5, 4), np.nan, dtype="f")
    seeds = {}
    for r in read(folder / "branches.csv"):
        i = ids[r["position"]]
        split = {"select": 0, "test": 1}[r["split"]]
        action, replicate, outcome = (
            int(r[k]) for k in ("action", "replicate", "outcome")
        )
        if not (0 <= action < 5 and 0 <= replicate < 4 and outcome in (-1, 0, 1)):
            raise ValueError("invalid branch action, replicate or outcome")
        if (
            any(r[k] != pos[i][k] for k in ("side", "fixture", "opponent"))
            or r["legal"] != "1"
        ):
            raise ValueError("branch metadata differs from its event position")
        if np.isfinite(wins[i, split, action, replicate]):
            raise ValueError("duplicate action outcome for one future")
        if seeds.setdefault((i, split, replicate), r["future"]) != r["future"]:
            raise ValueError("actions must share the same future within a replicate")
        wins[i, split, action, replicate] = outcome == 1
    if len(set(seeds.values())) != len(seeds):
        raise ValueError("replicate RNG keys cross position or split boundaries")
    legal = np.array(
        [[bool(int(p["legal_mask"]) & (1 << a)) for a in range(5)] for p in pos]
    )
    if (
        not legal[:, 0].all()
        or not (np.isfinite(wins) == legal[:, None, :, None]).all()
    ):
        raise ValueError("each legal action requires all eight paired futures")
    y = wins.mean(axis=3)
    paired = y[:, :, 1:] - y[:, :, :1]
    return x, np.nan_to_num(paired), legal, pos


class Regressor:
    def __init__(self):
        rng = np.random.default_rng(94673)
        dims = [101, 16, 8, 4]
        self.params = []
        for a, b in zip(dims, dims[1:]):
            self.params.extend(
                [rng.normal(0, (1 / a) ** 0.5, (a, b)).astype("f"), np.zeros(b, "f")]
            )

    def forward(self, x):
        w, b, v, c, u, d = self.params
        h = np.tanh(x @ w + b)
        k = np.tanh(h @ v + c)
        return k @ u + d, (h, k)

    def train(self, x, y, m, xt, yt, mt):
        best = np.inf
        keep = None
        first = [np.zeros_like(a) for a in self.params]
        second = [np.zeros_like(a) for a in self.params]
        for t in range(1, 201):
            pred, (h, k) = self.forward(x)
            e = 2 * (pred - y) * m / m.sum()
            v, u = self.params[2], self.params[4]
            dk = (e @ u.T) * (1 - k * k)
            dh = (dk @ v.T) * (1 - h * h)
            grads = [x.T @ dh, dh.sum(0), h.T @ dk, dk.sum(0), k.T @ e, e.sum(0)]
            for i, (p, g) in enumerate(zip(self.params, grads)):
                if i % 2 == 0:
                    g += 0.001 * p
                first[i] = 0.9 * first[i] + 0.1 * g
                second[i] = 0.999 * second[i] + 0.001 * g * g
                p -= (
                    0.003
                    * (first[i] / (1 - 0.9**t))
                    / (np.sqrt(second[i] / (1 - 0.999**t)) + 1e-8)
                )
            score = float((((self.forward(xt)[0] - yt) ** 2) * mt).sum() / mt.sum())
            if score < best:
                best = score
                best_epoch = t
                keep = [p.copy() for p in self.params]
        self.params = keep
        return best_epoch, best


def main():
    p = argparse.ArgumentParser()
    p.add_argument("data", type=Path)
    p.add_argument("out", type=Path)
    args = p.parse_args()
    args.out.mkdir(parents=True, exist_ok=False)
    x, y, legal, pos = load(args.data)
    banks = np.array([r["bank"] for r in pos])
    tr = banks == "train"
    val = banks == "validation"
    test = banks == "test"
    if not (tr.any() and val.any() and test.any()):
        raise ValueError(
            "Training requires complete train, validation and test banks. Generate at least 40 fixture pairs."
        )
    seen = {}
    for row in pos:
        if seen.setdefault(row["fixture"], row["bank"]) != row["bank"]:
            raise ValueError("A fixture crosses data banks")
    mu = x[tr].mean(axis=0)
    sd = np.maximum(x[tr].std(axis=0), 0.1)
    norm = np.clip((x - mu) / sd, -5, 5)
    net = Regressor()
    ep, err = net.train(
        norm[tr], y[tr, 0], legal[tr, 1:], norm[val], y[val, 0], legal[val, 1:]
    )
    weights = args.out / "event.bin"
    with weights.open("wb") as f:
        f.write(b"CNEVENT1")
        for a in [mu, sd, *net.params]:
            f.write(np.asarray(a, dtype="<f4").tobytes())
    pred = net.forward(norm)[0]
    full = np.concatenate([np.zeros((len(x), 1)), pred], axis=1)
    full[~legal] = -np.inf
    idx = full.argmax(axis=1)
    ytest = np.concatenate([np.zeros((len(x), 1)), y[:, 1, :]], axis=1)
    probe = args.out / "parity.txt"
    with probe.open("w") as f:
        for i in range(min(32, len(x))):
            f.write(" ".join(map(str, [pos[i]["event"], *x[i, :99], *pred[i]])) + "\n")
    receipt = dict(
        sha256=hashlib.sha256(weights.read_bytes()).hexdigest(),
        banks={k: int((banks == k).sum()) for k in set(banks)},
        epoch=ep,
        validation_mse=err,
    )
    receipt["dataset_sha256"] = {
        n: hashlib.sha256((args.data / n).read_bytes()).hexdigest()
        for n in ("positions.csv", "observations.csv", "branches.csv")
    }
    results = []
    for mask in [test]:
        ix = np.flatnonzero(mask)
        delta = ytest[ix, idx[ix]]
        receipt["test_legal_alternative_mse"] = float(
            np.sum(legal[mask, 1:] * (pred[mask] - y[mask, 1, :]) ** 2)
            / legal[mask, 1:].sum()
        )
        receipt["test_constant_continue_mse"] = float(
            np.sum(legal[mask, 1:] * y[mask, 1, :] ** 2) / legal[mask, 1:].sum()
        )
        by_fixture = {}
        for i, d in zip(ix, delta):
            by_fixture.setdefault(pos[i]["fixture"], []).append(d)
        ds = np.array([np.mean(v) for v in by_fixture.values()])
        rng = np.random.default_rng(8854)
        bs = rng.choice(ds, (10000, len(ds)), replace=True).mean(1)
        receipt["test_branch_gain_at_zero_cutoff_pp"] = 100 * float(delta.mean())
        receipt["test_branch_gain_at_zero_cutoff_ci_pp"] = (
            100 * np.quantile(bs, [0.025, 0.975])
        ).tolist()
        receipt["test_branch_activated_at_zero_cutoff"] = int(sum(idx[ix] != 0))
        for i in ix:
            results.append(
                [
                    pos[i]["fixture"],
                    pos[i]["side"],
                    pos[i]["opponent"],
                    pos[i]["event"],
                    *full[i],
                    *ytest[i],
                    *legal[i],
                ]
            )
    with (args.out / "branch-test.csv").open("w") as f:
        writer = csv.writer(f)
        writer.writerow(
            [
                "fixture",
                "side",
                "opponent",
                "event",
                *[f"p{i}" for i in range(5)],
                *[f"delta{i}" for i in range(5)],
                *[f"legal{i}" for i in range(5)],
            ]
        )
        writer.writerows(results)
    (args.out / "fit.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps(receipt), flush=True)


if __name__ == "__main__":
    main()
