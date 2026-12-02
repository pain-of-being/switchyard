"""Verify the TorchRL pilot against C++ inference on live Canyon states."""
import argparse
import hashlib
import os
import sys
import tempfile
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/mech-ai'))
from canyon_torch_policy import CanyonAction, Pilot
from canyon_training_gym import F, I, Gym, load_library


@torch.no_grad()
def verify(lib, assets, checkpoint):
    torch.set_num_threads(1)
    model = Pilot.load(checkpoint)
    with tempfile.TemporaryDirectory() as tmp:
        saved = Path(tmp) / 'pilot.bin'
        model.save(saved)
        assert saved.read_bytes() == checkpoint.read_bytes(), 'Checkpoint round trip changed bytes'
    native = lib.canyon_policy_load(os.fsencode(checkpoint))
    if not native:
        raise ValueError('Native loader rejected checkpoint')
    try:
        for size in (8, 12):
            maxima = np.zeros(3)
            seats = 2 * size
            with Gym(lib, assets, 91217 + size, size, True) as game:
                for _ in range(64):
                    state, _ = game.state()
                    obs = np.ascontiguousarray(state[:, :99])
                    raw = np.empty((seats, 16), np.float32)
                    cont = np.empty((seats, 4), np.float32)
                    cat = np.empty((seats, 3), np.int32)
                    value = np.empty(seats, np.float32)
                    rc = lib.canyon_policy_forward(native, seats, obs.ctypes.data_as(F),
                            state.ctypes.data_as(F), raw.ctypes.data_as(F), cont.ctypes.data_as(F),
                            cat.ctypes.data_as(I), value.ctypes.data_as(F))
                    assert rc == seats
                    py_raw, scale = model(torch.from_numpy(obs))
                    action = CanyonAction(py_raw, scale).mode.numpy()
                    py_value = model.critic(torch.from_numpy(state)).flatten().numpy()
                    errors = [np.max(abs(py_raw.numpy() - raw)), np.max(abs(action[:, :4] - cont)),
                              np.max(abs(py_value - value))]
                    maxima = np.maximum(maxima, errors)
                    np.testing.assert_array_equal(action[:, 4:], cat)
                    _, done, _ = game.step(action)
                    if done:
                        game.reset()
            assert np.all(maxima < 5e-5), maxima
            print(f'{size}v{size}: {64 * seats} rows; max |raw, control, value| errors {maxima}')
    finally:
        lib.canyon_policy_destroy(native)
    # Check both probability masses against an independent math.erfc calculation.
    import math
    zeros = torch.zeros((2, 16), dtype=torch.float64)
    dist = CanyonAction(zeros, torch.ones((2, 4), dtype=torch.float64))
    actions = torch.zeros((2, 7), dtype=torch.float64)
    actions[0, :4] = -1
    actions[1, :4] = 1
    expected = 4 * math.log(math.erfc(1 / math.sqrt(2)) / 2) - math.log(4 * 3 * 5)
    np.testing.assert_allclose(dist.log_prob(actions).numpy(), expected, atol=1e-10)
    print(f'Checkpoint {hashlib.sha256(checkpoint.read_bytes()).hexdigest()} passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library', type=Path, required=True)
    parser.add_argument('--assets', type=Path, default=Path('Content/CanyonAI'))
    parser.add_argument('--checkpoint', type=Path, default=Path('Content/CanyonAI/pilot.bin'))
    args = parser.parse_args()
    verify(load_library(args.library), args.assets, args.checkpoint)
