"""The live one-step memory (MemoryPilot.step) and the training pass over spans (MemoryPilot.sequence) must agree, including
across a match reset, or PPO would compare the wrong action probabilities.

  Saved/Training/venv/bin/python tests/test_canyon_memory_models.py
"""
import sys
from pathlib import Path

import torch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'mech-ai'))
from canyon_memory_models import MemoryPilot  # noqa: E402


def check(memory, window, steps=70, reset_at=40, seats=3):
    torch.manual_seed(0)
    model = MemoryPilot(base='vector', memory=memory, window=window).eval()
    e = torch.randn(seats, steps, model.d)
    age = torch.cat([torch.arange(reset_at), torch.arange(steps - reset_at)]).expand(seats, steps)
    segment = torch.cat([torch.zeros(reset_at), torch.ones(steps - reset_at)]).long().expand(seats, steps)
    valid = torch.ones(seats, steps, dtype=torch.bool)
    with torch.no_grad():
        whole = model.sequence(e, segment, age, valid)
        state = model.initial_state(seats)
        live = []
        for t in range(steps):
            fresh = torch.full((seats,), t in (0, reset_at))
            h, state = model.step(e[:, t], age[:, t], state, fresh)
            live.append(h)
        live = torch.stack(live, 1)
    if memory == 'gru':
        # Training recomputes a GRU from a burn-in, so compare only where the burn-in covers the whole match so far.
        whole, live = whole[:, :window], live[:, :window]
    diff = (whole - live).abs().max().item()
    print(f'{memory:5s} window {window:3d}: max |sequence - step| = {diff:.2e}')
    return diff < 1e-4


ok = all([check('attn', 32), check('attn', 8), check('gru', 32), check('none', 32)])
print('passed' if ok else 'FAILED')
sys.exit(0 if ok else 1)
