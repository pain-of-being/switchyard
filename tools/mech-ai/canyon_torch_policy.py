"""Canyon feed-forward checkpoint and hybrid distribution for TorchRL."""
import os
import struct
import tempfile
from pathlib import Path

import numpy as np
import torch
from torch import nn
from torch.distributions import Categorical, Distribution, Normal


def network(inputs, outputs):
    return nn.Sequential(nn.Linear(inputs, 128), nn.Tanh(), nn.Linear(128, 128),
                         nn.Tanh(), nn.Linear(128, outputs))


class Pilot(nn.Module):
    def __init__(self):
        super().__init__()
        self.actor = network(99, 16)
        self.critic = network(115, 1)
        self.log_std = nn.Parameter(torch.zeros(4))

    def forward(self, obs):
        raw = self.actor(obs)
        return raw, self.log_std.clamp(-2.2, 0.3).exp().expand_as(raw[..., :4])

    def fields(self):
        return (self.actor[0], self.actor[2], self.actor[4], self.log_std,
                self.critic[0], self.critic[2], self.critic[4])

    @classmethod
    def load(cls, path):
        """Read the current v3 checkpoint used by the training baseline."""
        model = cls()
        with Path(path).open('rb') as stream, torch.no_grad():
            if stream.read(8) != struct.pack('<II', 0x37313032, 128):
                raise ValueError('Invalid Canyon checkpoint header')
            for field in model.fields():
                params = [field]
                if isinstance(field, nn.Linear):
                    if stream.read(8) != struct.pack('<II', field.in_features, field.out_features):
                        raise ValueError('Expected a v3 Canyon checkpoint with 99 observations')
                    params = [field.weight, field.bias]
                for param in params:
                    buf = stream.read(4 * param.numel())
                    if len(buf) != 4 * param.numel():
                        raise ValueError('Truncated checkpoint')
                    arr = np.frombuffer(buf, dtype='<f4').copy()
                    if not np.isfinite(arr).all():
                        raise ValueError('Non-finite checkpoint')
                    param.copy_(torch.from_numpy(arr).reshape_as(param))
            if stream.read(1):
                raise ValueError('Trailing checkpoint data')
        return model

    def save(self, path):
        path = Path(path)
        path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
            tmp = Path(stream.name)
        try:
            with tmp.open('wb') as stream:
                stream.write(struct.pack('<II', 0x37313032, 128))
                for field in self.fields():
                    params = [field]
                    if isinstance(field, nn.Linear):
                        stream.write(struct.pack('<II', field.in_features, field.out_features))
                        params = [field.weight, field.bias]
                    for param in params:
                        arr = param.detach().cpu().numpy().astype('<f4', copy=False)
                        if not np.isfinite(arr).all():
                            raise ValueError('Non-finite checkpoint')
                        stream.write(arr.tobytes())
            os.replace(tmp, path)
        finally:
            tmp.unlink(missing_ok=True)


class CanyonAction(Distribution):
    """One event = four clamped Gaussian controls and three categorical choices."""
    arg_constraints = {}

    def __init__(self, raw, scale):
        self.controls = Normal(raw[..., :4].tanh(), scale)
        self.choices = [Categorical(logits=head) for head in raw[..., 4:].split((4, 3, 5), -1)]
        super().__init__(raw.shape[:-1], torch.Size([7]), validate_args=False)

    def sample(self, sample_shape=torch.Size()):
        controls = self.controls.sample(sample_shape).clamp(-1, 1)
        discrete = torch.stack([c.sample(sample_shape) for c in self.choices], -1)
        return torch.cat((controls, discrete), -1)

    @property
    def mode(self):
        discrete = torch.stack([c.mode for c in self.choices], -1)
        return torch.cat((self.controls.mean, discrete), -1)

    def log_prob(self, action):
        a = action[..., :4]
        mean, std = self.controls.loc, self.controls.scale
        # At an endpoint the executed control represents a whole Gaussian tail.
        logp = torch.where(a >= 1, torch.special.log_ndtr((mean - 1) / std),
                           torch.where(a <= -1, torch.special.log_ndtr((-1 - mean) / std),
                                       self.controls.log_prob(a))).sum(-1)
        for i, c in enumerate(self.choices):
            logp = logp + c.log_prob(action[..., 4 + i].long()).clamp_min(np.log(1e-8))
        return logp
