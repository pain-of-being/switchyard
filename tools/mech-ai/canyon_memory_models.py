"""Stage 2 memory pilots (docs/canyon-ai-redesign.md, items A3-A4 and decision D1).

One per-step encoder (the Stage 1 token or vector actor without its heads) feeds a memory over the pilot's own recent
decisions, then the shipped action heads. The arms differ only in the memory:

  none   the step embedding alone (Stage 1's design, as the control)
  gru    a GRU carried from step to step, reset at a new match
  attn   one pre-norm causal attention block over the last `window` step embeddings of the same match, with a sinusoidal
         code of each step's age in the match. A single block keeps the receptive field at exactly `window` steps, so the
         live pilot (which keeps that many embeddings per seat) and the training pass compute the same function.

The heads read [step embedding, memory output], so the step's own information never has to pass through the memory, and
`zero_memory` (the M2 ablation) replaces the memory output with zeros.

Contact memory (A3) is already in the input: CanyonTokenObservation.h keeps every known enemy for 30 s with its age.
"""
import math

import torch
from torch import nn

from canyon_token_models import mlp


class StepEncoder(nn.Module):
    """Stage 1's actor body: tokens through attention (token) or the 99-float vector through an MLP (vector)."""

    def __init__(self, base, width, vector_hidden, token_dim=40, layers=2, heads=4):
        super().__init__()
        self.base = base
        if base == 'token':
            self.embed = nn.Sequential(nn.Linear(token_dim, width), nn.LayerNorm(width))
            block = nn.TransformerEncoderLayer(width, heads, dim_feedforward=2 * width, dropout=0.0, activation='gelu',
                                               batch_first=True, norm_first=True)
            self.encoder = nn.TransformerEncoder(block, layers, enable_nested_tensor=False)
            self.norm = nn.LayerNorm(width)
            self.out_dim = 2 * width
        else:
            self.body = nn.Sequential(nn.Linear(99, vector_hidden), nn.Tanh(), nn.Linear(vector_hidden, vector_hidden), nn.Tanh())
            self.out_dim = vector_hidden

    def forward(self, obs, tok, mask):
        if self.base != 'token':
            return self.body(obs)
        keep = mask.bool().clone()
        keep[:, 0] = True
        x = self.norm(self.encoder(self.embed(tok), src_key_padding_mask=~keep))
        w = keep.unsqueeze(-1).float()
        return torch.cat([x[:, 0], (x * w).sum(1) / w.sum(1).clamp_min(1.)], -1)


def age_code(age, dim):
    """Sinusoidal code of a step's age in its match (in decisions), (..., dim)."""
    half = dim // 2
    freq = torch.exp(-math.log(10000.) * torch.arange(half, dtype=torch.float32, device=age.device) / half)
    angle = age.float().unsqueeze(-1) * freq
    return torch.cat([angle.sin(), angle.cos()], -1)


class MemoryPilot(nn.Module):
    def __init__(self, base='token', memory='attn', width=64, model_dim=128, window=32, vector_hidden=256, heads=4):
        super().__init__()
        self.cfg = dict(base=base, memory=memory, width=width, model_dim=model_dim, window=window,
                        vector_hidden=vector_hidden, heads=heads)
        self.memory, self.window, self.d = memory, window, model_dim
        self.encoder = StepEncoder(base, width, vector_hidden)
        self.proj = nn.Sequential(nn.Linear(self.encoder.out_dim, model_dim), nn.LayerNorm(model_dim))
        if memory == 'gru':
            self.cell = nn.GRUCell(model_dim, model_dim)
        elif memory == 'attn':
            self.block = nn.TransformerEncoderLayer(model_dim, heads, dim_feedforward=2 * model_dim, dropout=0.0,
                                                    activation='gelu', batch_first=True, norm_first=True)
        self.head = mlp(2 * model_dim, 128, 16)
        self.critic = mlp(115, 128, 1)
        self.log_std = nn.Parameter(torch.full((4,), -0.55))
        self.zero_memory = False

    def config(self):
        return dict(self.cfg)

    def parameter_count(self):
        return sum(p.numel() for n, p in self.named_parameters() if not n.startswith('critic'))

    def scale(self, raw):
        return self.log_std.clamp(-2.2, 0.3).exp().expand_as(raw[..., :4])

    def embed(self, obs, tok, mask):
        return self.proj(self.encoder(obs, tok, mask))

    def heads(self, e, h):
        if self.zero_memory or self.memory == 'none':
            h = torch.zeros_like(e)
        raw = self.head(torch.cat([e, h], -1))
        return raw, self.scale(raw)

    # ---------------------------------------------------------------- training pass over spans
    def sequence(self, e, segment, age, valid):
        """Memory over spans. e (N, S, d) step embeddings; segment (N, S) match ids (a step attends only to its own match);
        age (N, S) decisions since the match began; valid (N, S) real steps. Returns h (N, S, d)."""
        n, s, d = e.shape
        if self.memory == 'none':
            return torch.zeros_like(e)
        if self.memory == 'gru':
            h = e.new_zeros(n, d)
            out = []
            for t in range(s):
                fresh = (segment[:, t] != segment[:, t - 1]) if t else torch.ones(n, dtype=torch.bool, device=e.device)
                h = torch.where((fresh | ~valid[:, t]).unsqueeze(-1), torch.zeros_like(h), h)
                h = self.cell(e[:, t], h)
                out.append(h)
            return torch.stack(out, 1)
        x = e + age_code(age, d)
        i = torch.arange(s, device=e.device)
        causal = (i.view(1, s) <= i.view(s, 1)) & (i.view(s, 1) - i.view(1, s) < self.window)    # (query, key)
        allowed = causal.unsqueeze(0) & (segment.unsqueeze(2) == segment.unsqueeze(1)) & valid.unsqueeze(1)
        allowed = allowed | torch.eye(s, dtype=torch.bool, device=e.device).unsqueeze(0)      # every step sees itself
        heads = self.block.self_attn.num_heads
        mask = (~allowed).repeat_interleave(heads, 0)
        return self.block(x, src_mask=mask)

    # ---------------------------------------------------------------- live pilot, one step at a time
    def initial_state(self, n):
        if self.memory == 'gru':
            return dict(h=torch.zeros(n, self.d))
        if self.memory == 'attn':
            return dict(e=torch.zeros(n, 0, self.d), age=torch.zeros(n, 0, dtype=torch.long))
        return {}

    def step(self, e, age, state, fresh):
        """One decision for n seats. e (n, d); age (n,) decisions since the match began; fresh (n,) seats whose memory must
        be cleared (a new match). Returns (h, new_state)."""
        if self.memory == 'none':
            return torch.zeros_like(e), state
        if self.memory == 'gru':
            h = torch.where(fresh.unsqueeze(-1), torch.zeros_like(state['h']), state['h'])
            h = self.cell(e, h)
            return h, dict(h=h)
        prev_e, prev_age = state['e'], state['age']
        if prev_e.shape[1]:
            keep = ~fresh
            prev_e = prev_e * keep.view(-1, 1, 1)
        seq_e = torch.cat([prev_e, e.unsqueeze(1)], 1)[:, -self.window:]
        seq_age = torch.cat([prev_age, age.view(-1, 1)], 1)[:, -self.window:]
        s = seq_e.shape[1]
        # A slot is usable if it belongs to the current match: its age must be older than the newest step by the same gap.
        newest = seq_age[:, -1:]
        gap = torch.arange(s - 1, -1, -1).view(1, s)
        valid = (seq_age == newest - gap) & (newest - gap >= 0)
        segment = torch.where(valid, torch.zeros_like(seq_age), torch.arange(1, s + 1).view(1, s).expand_as(seq_age))
        h = self.sequence(seq_e, segment, seq_age.clamp_min(0), valid)[:, -1]
        return h, dict(e=seq_e, age=seq_age)


def build(config):
    return MemoryPilot(**config)


def save(model, path, extra=None):
    torch.save(dict(config=model.config(), state=model.state_dict(), extra=extra or {}), path)


def load(path):
    blob = torch.load(path, map_location='cpu', weights_only=False)
    model = build(blob['config'])
    model.load_state_dict(blob['state'])
    return model
