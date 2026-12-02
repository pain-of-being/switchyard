#!/usr/bin/env python3
"""Train snapshot, stacked-history, and GRU event selectors from a Canyon event dataset."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import struct

os.environ["OPENBLAS_NUM_THREADS"] = "1"
import numpy as np

FRAMES = 21
FEATURES = 117
MODELS = ("snapshot", "stack", "gru")
THRESHOLDS = (0., .04, .08, .12, .20, 1000.)
HISTORY_COLUMNS = (
    ["mask", "action_mask"]
    + [f"obs{i}" for i in range(99)]
    + ["MoveForward", "MoveStrafe", "TorsoTwist", "JumpJet", "TargetChoice", "AimChoice", "FireChoice"]
)


def encode(raw):
    action_mask = raw[..., 1:2]
    indices = raw[..., 105:].astype("int64")
    categories = []
    for i, size in enumerate((4, 3, 5)):
        if not np.all((indices[..., i] >= 0) & (indices[..., i] < size)):
            raise ValueError("history contains an unknown action category")
        categories.append(np.eye(size, dtype="f")[indices[..., i]] * action_mask)
    return np.concatenate([raw[..., :105], *categories], axis=-1).astype("f")


def normalization(inputs, kind):
    if kind == 0:
        inputs = inputs[:, -1:]
    mean, scale = np.zeros(FEATURES, "f"), np.ones(FEATURES, "f")
    for start, end, mask in ((2, 101, 0), (101, 105, 1)):
        present = inputs[..., start:end][inputs[..., mask] > .5]
        if len(present):
            mean[start:end] = present.mean(0)
            scale[start:end] = np.maximum(present.std(0), .1)
    return mean, scale


def normalize(inputs, mean, scale):
    values = np.clip((inputs - mean) / scale, -5, 5)
    values[..., 101:] *= values[..., 1:2]
    values *= values[..., 0:1]
    return values


def sigmoid(values):
    return 1 / (1 + np.exp(-np.clip(values, -30, 30)))


class Net:
    def __init__(self, kind):
        self.kind = kind
        self.parameters = {}
        self.rng = np.random.default_rng(20451)
        self.layer("e", 99 if kind == 0 else FEATURES, 8)
        if kind == 2:
            for name in ("z", "r", "c"):
                self.layer(name, 27, 19)
        else:
            self.layer("h", 8 if kind == 0 else FRAMES * 8, 144 if kind == 0 else 10)
        self.layer("o", (144, 10, 19)[kind], 4)

    def layer(self, name, inputs, outputs):
        self.parameters[name + "w"] = self.rng.normal(0, (2 / (inputs + outputs)) ** .5,
                                                     (inputs, outputs)).astype("f")
        self.parameters[name + "b"] = np.zeros(outputs, "f")

    def linear(self, key, inputs):
        return inputs @ self.parameters[key + "w"] + self.parameters[key + "b"]

    def forward(self, inputs):
        data = inputs[:, -1:, 2:101] if self.kind == 0 else inputs
        mask = inputs[:, -1:, 0:1] if self.kind == 0 else inputs[:, :, 0:1]
        encoded = np.tanh(self.linear("e", data)) * mask
        steps = []
        if self.kind != 2:
            hidden = np.tanh(self.linear("h", encoded.reshape(len(inputs), -1)))
        else:
            hidden = np.zeros((len(inputs), 19), "f")
            for step in range(encoded.shape[1]):
                frame = encoded[:, step]
                joined = np.concatenate([frame, hidden], 1)
                update = sigmoid(self.linear("z", joined))
                reset = sigmoid(self.linear("r", joined))
                gated = np.concatenate([frame, reset * hidden], 1)
                proposed = np.tanh(self.linear("c", gated))
                steps.append((hidden, joined, update, reset, gated, proposed))
                hidden = hidden + mask[:, step] * (1 - update) * (proposed - hidden)
        return self.linear("o", hidden), (hidden, mask, data, encoded, steps)

    def gradients(self, error, trace):
        hidden, mask, data, encoded, steps = trace
        grads = {key: np.zeros_like(value) for key, value in self.parameters.items()}

        def back(key, inputs, delta):
            grads[key + "w"] += inputs.T @ delta
            grads[key + "b"] += delta.sum(0)
            return delta @ self.parameters[key + "w"].T

        dh = back("o", hidden, error)
        if self.kind != 2:
            de = back("h", encoded.reshape(len(encoded), -1), dh * (1 - hidden * hidden)).reshape(encoded.shape)
        else:
            de = np.zeros_like(encoded)
            for step in reversed(range(len(steps))):
                old, joined, update, reset, gated, proposed = steps[step]
                d = dh * mask[:, step]
                dn = d * (1 - update) * (1 - proposed * proposed)
                dz = d * (old - proposed) * update * (1 - update)
                dw = back("c", gated, dn)
                dr = dw[:, 8:] * old * reset * (1 - reset)
                du = back("z", joined, dz) + back("r", joined, dr)
                de[:, step] = du[:, :8] + dw[:, :8]
                dh = dh - d * (1 - update) + du[:, 8:] + dw[:, 8:] * reset
        de *= mask * (1 - encoded * encoded)
        back("e", data.reshape(-1, data.shape[-1]), de.reshape(-1, 8))
        return grads

    def fit(self, inputs, target, legal):
        first = {key: np.zeros_like(value) for key, value in self.parameters.items()}
        second = {key: np.zeros_like(value) for key, value in self.parameters.items()}
        error_scale = 2 / max(1, legal.sum()) * legal
        for step in range(1, 81):
            pred, trace = self.forward(inputs)
            grad = self.gradients((error_scale * (pred - target)).astype("f"), trace)
            for key, value in self.parameters.items():
                a = grad[key] + (.002 * value if key.endswith("w") else 0)
                first[key] = .9 * first[key] + .1 * a
                second[key] = .999 * second[key] + .001 * a * a
                value -= .003 * (first[key] / (1 - .9 ** step)) / (np.sqrt(second[key] / (1 - .999 ** step)) + 1e-8)

    def export(self, path, mean, scale):
        with path.open("wb") as file:
            file.write(b"CNHIST01" + struct.pack("<4i", self.kind, FEATURES, FRAMES, len(self.parameters)))
            for values in (mean, scale, *self.parameters.values()):
                file.write(np.asarray(values, dtype="<f4").tobytes())


def rows(path):
    with path.open(newline="") as file:
        yield from csv.DictReader(file)


def dataset(paths):
    positions = list(rows(paths["positions"]))
    if not positions or len(positions) % 2:
        raise ValueError("expected side-swapped event position pairs")
    ids = {int(row["position"]): i for i, row in enumerate(positions)}
    if len(ids) != len(positions):
        raise ValueError("duplicate event position")
    for left, right in zip(positions[::2], positions[1::2]):
        if (left["fixture"], left["bank"]) != (right["fixture"], right["bank"]) or {left["side"], right["side"]} != {"0", "1"}:
            raise ValueError("positions must be grouped by side-swapped fixture and bank")
    banks = np.array([row["bank"] for row in positions])
    count = len(positions)
    raw = np.zeros((count, FRAMES, 108), "f")
    found = set()
    for row in rows(paths["history"]):
        key = (ids[int(row["position_id"])], int(row["lag"]))
        if key in found or not 0 <= key[1] < FRAMES:
            raise ValueError("duplicate or out-of-range history frame")
        raw[key] = [float(row[name]) for name in HISTORY_COLUMNS]
        found.add(key)
    if len(found) != FRAMES * count or not np.all(np.isfinite(raw)):
        raise ValueError("history is incomplete or contains nonfinite values")

    wins = np.zeros((2, count, 5), "f")
    futures = np.zeros((2, count, 5), "i")
    for row in rows(paths["branches"]):
        key = (int(row["split"] == "test"), ids[int(row["position"])], int(row["action"]))
        wins[key] += int(row["outcome"]) == 1
        futures[key] += 1
    legal = futures[0] > 0
    if not (np.array_equal(futures[0], futures[1]) and np.all(futures[0][legal] == 4) and np.all(legal[:, 0])):
        raise ValueError("each legal action needs four label and four independent futures")
    wins *= .25
    return banks, encode(raw), wins, legal


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True, help="event generator output")
    parser.add_argument("--out", type=Path, required=True, help="new selector directory")
    args = parser.parse_args()
    paths = {name: (args.data / (name + ".csv")).resolve(strict=True) for name in ("positions", "history", "branches")}
    banks, inputs, wins, legal = dataset(paths)
    train, validation, test = (banks == name for name in ("train", "validation", "test"))
    if not all(mask.any() for mask in (train, validation, test)):
        raise ValueError("the dataset needs training, validation and test banks")
    args.out.mkdir(parents=True)
    delta = wins[0, :, 1:] - wins[0, :, :1]
    summary = {}
    for kind, name in enumerate(MODELS):
        network = Net(kind)
        mean, scale = normalization(inputs[train], kind)
        values = normalize(inputs, mean, scale)
        network.fit(values[train], delta[train], legal[train, 1:])
        model_path = args.out / (name + ".bin")
        network.export(model_path, mean, scale)

        predicted = np.column_stack([np.zeros(len(values), "f"), network.forward(values)[0]])
        predicted[~legal] = -np.inf
        rows_by_position = np.arange(len(values))
        best = np.argmax(predicted, axis=1)

        def choose(threshold):
            return np.where(predicted[rows_by_position, best] > threshold, best, 0)

        def effects(threshold):
            return wins[1, rows_by_position, choose(threshold)] - wins[1, rows_by_position, 0]

        gate = max(THRESHOLDS, key=lambda threshold: (effects(threshold)[validation].mean(), threshold))
        test_effect = effects(gate)[test].reshape(-1, 2).mean(1)
        rng = np.random.default_rng(4009)
        resampled = test_effect[rng.integers(len(test_effect), size=(10000, len(test_effect)))].mean(1)
        summary[name] = {
            "gate": gate, "win_gain": float(test_effect.mean()),
            "interval": np.quantile(resampled, [.025, .975]).tolist(),
            "activations": int((choose(gate)[test] != 0).sum()), "moments": int(test.sum()),
            "validation_gain": float(effects(gate)[validation].mean()),
            "sha256": hashlib.sha256(model_path.read_bytes()).hexdigest(),
        }
    hashes = {}
    for name, path in paths.items():
        digest = hashlib.sha256()
        with path.open("rb") as file:
            for chunk in iter(lambda: file.read(1 << 20), b""):
                digest.update(chunk)
        hashes[name] = digest.hexdigest()
    (args.out / "scores.json").write_text(json.dumps({"inputs": hashes, "models": summary}, indent=2) + "\n")


if __name__ == "__main__":
    main()
