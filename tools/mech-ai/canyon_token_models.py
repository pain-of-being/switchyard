"""Canyon pilot actors for the redesign pressure tests (docs/canyon-ai-redesign.md, Stages 1-2).

Every model has the same action heads as the shipped pilot (4 Gaussian controls, then 4 target, 3 aim and 5 fire
logits, decoded by canyon_torch_policy.CanyonAction) and the same centralized critic on the 115-float team input, so an
experiment changes only what the actor sees and how it remembers.

  VectorPilot   today's design: an MLP on the 99-float Observe() vector
  TokenPilot    A2: attention over the 33 tokens of CanyonTokenObservation.h, no memory
"""
import torch
from torch import nn


def mlp(inputs, hidden, outputs):
    return nn.Sequential(nn.Linear(inputs, hidden), nn.Tanh(), nn.Linear(hidden, hidden), nn.Tanh(),
                         nn.Linear(hidden, outputs))


class _Base(nn.Module):
    actor_out = 16

    def __init__(self):
        super().__init__()
        self.critic = mlp(115, 128, 1)
        self.log_std = nn.Parameter(torch.full((4,), -0.55))

    def scale(self, raw):
        return self.log_std.clamp(-2.2, 0.3).exp().expand_as(raw[..., :4])

    def parameter_count(self):
        actor = sum(p.numel() for n, p in self.named_parameters() if not n.startswith('critic'))
        return actor


class VectorPilot(_Base):
    kind = 'vector'

    def __init__(self, hidden=128):
        super().__init__()
        self.hidden = hidden
        self.actor = mlp(99, hidden, self.actor_out)

    def forward(self, obs, tokens=None, mask=None):
        raw = self.actor(obs)
        return raw, self.scale(raw)

    def config(self):
        return dict(kind=self.kind, hidden=self.hidden)


class TokenPilot(_Base):
    """Pre-norm transformer encoder over the entity tokens; the self token's output and a masked mean feed the heads."""
    kind = 'token'

    def __init__(self, token_dim=40, width=64, layers=2, heads=4):
        super().__init__()
        self.token_dim, self.width, self.layers, self.heads = token_dim, width, layers, heads
        self.embed = nn.Sequential(nn.Linear(token_dim, width), nn.LayerNorm(width))
        block = nn.TransformerEncoderLayer(width, heads, dim_feedforward=2 * width, dropout=0.0, activation='gelu',
                                           batch_first=True, norm_first=True)
        self.encoder = nn.TransformerEncoder(block, layers, enable_nested_tensor=False)
        self.norm = nn.LayerNorm(width)
        self.head = mlp(2 * width, 128, self.actor_out)

    def forward(self, obs, tokens, mask):
        keep = mask.bool().clone()
        keep[:, 0] = True  # a destroyed seat has no tokens; its (ignored) output must still be finite
        x = self.encoder(self.embed(tokens), src_key_padding_mask=~keep)
        x = self.norm(x)
        weights = keep.unsqueeze(-1).float()
        pooled = (x * weights).sum(1) / weights.sum(1).clamp_min(1.)
        raw = self.head(torch.cat([x[:, 0], pooled], -1))
        return raw, self.scale(raw)

    def config(self):
        return dict(kind=self.kind, token_dim=self.token_dim, width=self.width, layers=self.layers, heads=self.heads)


def build(config):
    config = dict(config)
    kind = config.pop('kind')
    return {'vector': VectorPilot, 'token': TokenPilot}[kind](**config)


def save(model, path, extra=None):
    torch.save(dict(config=model.config(), state=model.state_dict(), extra=extra or {}), path)


def load(path):
    blob = torch.load(path, map_location='cpu', weights_only=False)
    model = build(blob['config'])
    model.load_state_dict(blob['state'])
    return model
