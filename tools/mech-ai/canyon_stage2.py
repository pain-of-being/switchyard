"""Stage 2 pressure test (docs/canyon-ai-redesign.md): does memory pay? One arm and seed of a MemoryPilot
(canyon_memory_models.py), trained exactly like Stage 1 (imitation of the v1 teacher, then PPO self-play, then a fresh
side-swapped fixture test against v1), but on sequences.

Training works on spans: each PPO or imitation target is a run of `--chunk` consecutive decisions of one seat, preceded by
up to `window` earlier decisions of the same match as a burn-in, so the memory sees the context the live pilot had.
Rollouts carry the last `window` decisions over to the next collection for the same reason.

The final test also runs the M2 ablation: the same pilot with its memory output zeroed.

  python canyon_stage2.py --library libmech_canyon_gym.so --base token --memory attn --seed 1 --out runs/attn-1
"""
import argparse
import json
import math
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import canyon_stage1 as s1  # noqa: E402
from canyon_memory_models import MemoryPilot, save  # noqa: E402
from canyon_torch_policy import CanyonAction  # noqa: E402
from canyon_training_gym import Gym, load_library  # noqa: E402

FIELDS = ('obs', 'tok', 'mask', 'valid', 'age', 'segment')


class Live:
    """Per-seat memory state and match bookkeeping across all training matches."""

    def __init__(self, model, games):
        self.games = games
        self.seats = sum(g.seats for g in games)
        self.state = model.initial_state(self.seats)
        self.age = np.zeros(self.seats, np.int64)
        self.fresh = np.ones(self.seats, bool)
        self.match = np.zeros(self.seats, np.int64)
        self.offsets = np.cumsum([0] + [g.seats for g in games])
        self.counter = 0

    def reset_game(self, index):
        lo, hi = self.offsets[index], self.offsets[index + 1]
        self.counter += 1
        self.match[lo:hi] = self.counter
        self.age[lo:hi] = 0
        self.fresh[lo:hi] = True


def snapshot(games):
    snap = s1.pmap(s1.inputs, games)
    return [np.concatenate([s[i] for s in snap]) for i in range(4)]  # ctx, alive, tok, mask


@torch.no_grad()
def decide(model, live, ctx, alive, tok, mask, deterministic):
    ctx_t, tok_t, mask_t = s1.to_t(ctx, tok, mask)
    e = model.embed(ctx_t[:, :99], tok_t, mask_t)
    h, live.state = model.step(e, torch.from_numpy(live.age), live.state, torch.from_numpy(live.fresh))
    raw, scale = model.heads(e, h)
    dist = CanyonAction(raw, scale)
    action = dist.mode if deterministic else dist.sample()
    return action, dist, ctx_t, tok_t, mask_t


def advance_ages(live):
    live.age += 1
    live.fresh[:] = False


# ---------------------------------------------------------------------------------------------------------------- spans
def make_spans(store, seats, ends, chunk, window):
    """Gather spans from a (S, B, ...) store: for seat b and end position p, steps [p - chunk - window, p). Positions before
    the store's start are padding. Returns a dict of (n, window + chunk, ...) tensors and the target mask."""
    span = window + chunk
    idx = torch.as_tensor(ends).view(-1, 1) - span + torch.arange(span).view(1, -1)
    real = idx >= 0
    idx = idx.clamp_min(0)
    seat = torch.as_tensor(seats).view(-1, 1).expand_as(idx)
    out = {k: store[k][idx, seat] for k in store}
    out['valid'] = out['valid'] & real
    out['segment'] = torch.where(real, out['segment'], -1 - torch.arange(span).view(1, -1).expand_as(idx))
    target = torch.zeros_like(real)
    target[:, window:] = True
    out['target'] = target & out['valid']
    return out


def span_forward(model, batch):
    n, s = batch['obs'].shape[:2]
    flat = lambda x: x.reshape(n * s, *x.shape[2:])  # noqa: E731
    e = model.embed(flat(batch['obs']), flat(batch['tok']).float(), flat(batch['mask'])).view(n, s, -1)
    h = model.sequence(e, batch['segment'], batch['age'], batch['valid'])
    raw, scale = model.heads(e, h)
    return raw, scale


def chunk_ends(length, chunk, offset):
    return list(range(offset + chunk, offset + length + 1, chunk))


# ---------------------------------------------------------------------------------------------------------------- imitation
def imitation(model, lib, args, out):
    with ExitStack() as stack:
        games = [stack.enter_context(Gym(lib, args.assets, args.seed * 1000 + i, (8, 12)[i % 2], (i // 2) % 2 == 0))
                 for i in range(args.bc_games)]
        live = Live(model, games)
        rows = {k: [] for k in FIELDS + ('action',)}
        for _ in range(args.bc_steps):
            ctx, alive, tok, mask = snapshot(games)
            teacher = np.concatenate(s1.pmap(lambda g: g.teacher_actions(), games))
            for k, v in (('obs', ctx[:, :99]), ('tok', tok.astype(np.float16)), ('mask', mask), ('valid', alive),
                         ('age', live.age.copy()), ('segment', live.match.copy()), ('action', teacher)):
                rows[k].append(v)
            split = np.split(teacher, live.offsets[1:-1])
            advance_ages(live)
            for gi, done in enumerate(s1.pmap(lambda p: p[0].step(p[1])[1], zip(games, split))):
                if done:
                    games[gi].reset()
                    live.reset_game(gi)
    store = {k: torch.from_numpy(np.stack(v)) for k, v in rows.items()}
    store['valid'] = store['valid'].bool()
    steps, seats = store['obs'].shape[:2]
    ends = chunk_ends(steps, args.chunk, 0)
    pairs = [(b, p) for b in range(seats) for p in ends]
    rng = np.random.default_rng(args.seed)
    rng.shuffle(pairs)
    held = pairs[: len(pairs) // 10]
    train = pairs[len(pairs) // 10:]
    optim = torch.optim.Adam(model.parameters(), lr=args.bc_lr)
    for epoch in range(args.bc_epochs):
        model.train()
        order = rng.permutation(len(train))
        losses = []
        for start in range(0, len(order), args.spans):
            sel = [train[i] for i in order[start:start + args.spans]]
            batch = make_spans(store, [b for b, _ in sel], [p for _, p in sel], args.chunk, model.window)
            raw, scale = span_forward(model, batch)
            logp = CanyonAction(raw, scale).log_prob(batch['action'])
            t = batch['target']
            if not t.any():
                continue
            loss = -(logp * t).sum() / t.sum()
            optim.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            optim.step()
            losses.append(float(loss.detach()))
        with torch.no_grad():
            model.eval()
            batch = make_spans(store, [b for b, _ in held], [p for _, p in held], args.chunk, model.window)
            raw, scale = span_forward(model, batch)
            mode = CanyonAction(raw, scale).mode
            t = batch['target']
            agree = (mode[..., 4:] == batch['action'][..., 4:])[t].float().mean(0).tolist()
        s1.log(out, phase='imitation', epoch=epoch + 1, samples=int(store['valid'].sum()), loss=float(np.mean(losses)),
               target_agree=agree[0], aim_agree=agree[1], fire_agree=agree[2])


# ---------------------------------------------------------------------------------------------------------------- PPO
@torch.no_grad()
def collect(games, live, model, horizon, carry):
    rows = {k: [] for k in FIELDS + ('ctx', 'action', 'logp', 'value', 'next_value', 'reward', 'done')}
    results = []
    for _ in range(horizon):
        ctx, alive, tok, mask = snapshot(games)
        age, segment = live.age.copy(), live.match.copy()
        action, dist, ctx_t, tok_t, mask_t = decide(model, live, ctx, alive, tok, mask, False)
        split = np.split(action.numpy(), live.offsets[1:-1])
        advance_ages(live)

        def advance(pair):
            game, act = pair
            reward, done, winner = game.step(act)
            nctx, nalive = game.state()
            return reward, nctx, np.logical_or(~nalive.astype(bool), done), done, winner

        stepped = s1.pmap(advance, zip(games, split))
        for gi, (_, _, _, done, winner) in enumerate(stepped):
            if done:
                results.append((games[gi].size, winner))
                games[gi].reset()
                live.reset_game(gi)
        nxt = torch.from_numpy(np.concatenate([x[1] for x in stepped]))
        for k, v in (('obs', ctx_t[:, :99]), ('tok', tok_t.half()), ('mask', mask_t), ('valid', torch.from_numpy(alive)),
                     ('age', torch.from_numpy(age)), ('segment', torch.from_numpy(segment)), ('ctx', ctx_t),
                     ('action', action), ('logp', dist.log_prob(action)), ('value', model.critic(ctx_t).squeeze(-1)),
                     ('next_value', model.critic(nxt).squeeze(-1)),
                     ('reward', torch.from_numpy(np.concatenate([x[0] for x in stepped]))),
                     ('done', torch.from_numpy(np.concatenate([x[2] for x in stepped])).float())):
            rows[k].append(v)
    data = {k: torch.stack(v) for k, v in rows.items()}
    data['valid'] = data['valid'].bool()
    adv = torch.zeros_like(data['reward'])
    running = torch.zeros_like(data['reward'][0])
    for t in reversed(range(horizon)):
        nonterminal = 1. - data['done'][t]
        delta = data['reward'][t] + 0.99 * data['next_value'][t] * nonterminal - data['value'][t]
        running = delta + 0.99 * 0.95 * nonterminal * running
        adv[t] = running
    data['target_value'] = adv + data['value']
    live_adv = adv[data['valid']]
    data['adv'] = (adv - live_adv.mean()) / live_adv.std(unbiased=False).clamp_min(1e-8)
    # Prepend the carried context (the previous rollout's last `window` steps) for the burn-in.
    if carry is not None:
        offset = carry['obs'].shape[0]
        # Only the inputs are carried; the other fields are never targets in the prefix, so they are zero-padded to keep
        # every field aligned on the same time axis.
        full = {k: torch.cat([carry[k] if k in carry else torch.zeros((offset,) + data[k].shape[1:], dtype=data[k].dtype),
                              data[k]]) for k in data}
    else:
        full, offset = data, 0
    new_carry = {k: full[k][-model.window:] for k in FIELDS}
    return full, offset, results, new_carry


def ppo_update(full, offset, horizon, model, optim, args):
    store = {k: full[k] for k in FIELDS + ('action', 'logp', 'adv', 'target_value', 'ctx')}
    seats = store['obs'].shape[1]
    ends = chunk_ends(horizon, args.chunk, offset)
    pairs = [(b, p) for b in range(seats) for p in ends]
    losses = []
    for _ in range(args.epochs):
        order = np.random.permutation(len(pairs))
        for start in range(0, len(order), args.spans):
            sel = [pairs[i] for i in order[start:start + args.spans]]
            batch = make_spans(store, [b for b, _ in sel], [p for _, p in sel], args.chunk, model.window)
            t = batch['target']
            if not t.any():
                continue
            raw, scale = span_forward(model, batch)
            logp = CanyonAction(raw, scale).log_prob(batch['action'])
            ratio = (logp - batch['logp']).exp()
            adv = batch['adv']
            policy = -torch.min(ratio * adv, ratio.clamp(0.8, 1.2) * adv)[t].mean()
            value = (model.critic(batch['ctx'][t]).squeeze(-1) - batch['target_value'][t]).pow(2).mean()
            loss = policy + 0.5 * value
            optim.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            optim.step()
            losses.append(float(loss.detach()))
    return float(np.mean(losses)) if losses else float('nan')


# ---------------------------------------------------------------------------------------------------------------- evaluation
@torch.no_grad()
def play_fixture(model, lib, assets, f, base_seed):
    size, close = (8, 12)[f % 2], (f // 2) % 2 == 0
    scores = []
    for side in (0, 1):
        with Gym(lib, assets, base_seed + f, size, close) as game:
            ours = slice(side * size, (side + 1) * size)
            state = model.initial_state(size)
            age = torch.zeros(size, dtype=torch.long)
            fresh = torch.ones(size, dtype=torch.bool)
            while True:
                actions = game.teacher_actions()
                ctx, alive, tok, mask = s1.inputs(game)
                ctx_t, tok_t, mask_t = s1.to_t(ctx[ours], tok[ours], mask[ours])
                e = model.embed(ctx_t[:, :99], tok_t, mask_t)
                h, state = model.step(e, age, state, fresh)
                raw, scale = model.heads(e, h)
                pilot = CanyonAction(raw, scale).mode.numpy()
                actions[ours][alive[ours]] = pilot[alive[ours]]
                age += 1
                fresh[:] = False
                _, done, winner = game.step(actions)
                if done:
                    scores.append(1. if winner == side else (0.5 if winner < 0 else 0.))
                    break
    return size, float(np.mean(scores))


def evaluate(model, lib, assets, fixtures, base_seed):
    model.eval()
    played = s1.pmap(lambda f: play_fixture(model, lib, assets, f, base_seed), range(fixtures))

    def stat(xs):
        return dict(score=float(np.mean(xs)), se=float(np.std(xs, ddof=1) / math.sqrt(len(xs))) if len(xs) > 1 else 0.)
    return dict(all=stat([s for _, s in played]),
                **{f'{z}v{z}': stat([s for zz, s in played if zz == z]) for z in (8, 12) if any(zz == z for zz, _ in played)})


# ---------------------------------------------------------------------------------------------------------------- main
def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--library', type=Path, required=True)
    p.add_argument('--assets', type=Path, default=Path('Content/CanyonAI'))
    p.add_argument('--base', choices=('token', 'vector'), default='token')
    p.add_argument('--memory', choices=('none', 'gru', 'attn'), required=True)
    p.add_argument('--window', type=int, default=32, help='decisions of context (32 = 5.3 s at 6 Hz)')
    p.add_argument('--chunk', type=int, default=32)
    p.add_argument('--spans', type=int, default=32, help='spans per minibatch')
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--threads', type=int, default=2)
    p.add_argument('--workers', type=int, default=4)
    p.add_argument('--bc-games', type=int, default=4)
    p.add_argument('--bc-steps', type=int, default=1500)
    p.add_argument('--bc-epochs', type=int, default=6)
    p.add_argument('--bc-lr', type=float, default=1e-3)
    p.add_argument('--updates', type=int, default=600)
    p.add_argument('--horizon', type=int, default=128)
    p.add_argument('--games', type=int, default=4)
    p.add_argument('--epochs', type=int, default=2)
    p.add_argument('--lr', type=float, default=1e-4)
    p.add_argument('--eval-every', type=int, default=100)
    p.add_argument('--eval-fixtures', type=int, default=16)
    p.add_argument('--final-fixtures', type=int, default=100)
    p.add_argument('--eval-seed', type=int, default=7400001)
    args = p.parse_args()
    if args.horizon % args.chunk:
        p.error('--horizon must be a multiple of --chunk')
    args.out.mkdir(parents=True, exist_ok=True)
    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    torch.set_num_threads(args.threads)
    s1.POOL = ThreadPoolExecutor(args.workers) if args.workers > 1 else None
    lib = load_library(args.library)
    model = MemoryPilot(base=args.base, memory=args.memory, window=args.window)
    s1.log(args.out, phase='start', actor_parameters=model.parameter_count(), args=s1.vars_json(args))
    start = time.monotonic()
    imitation(model, lib, args, args.out)
    save(model, args.out / 'imitation.pt')
    optim = torch.optim.Adam(model.parameters(), lr=args.lr)
    decisions = 0
    with ExitStack() as stack:
        games = [stack.enter_context(Gym(lib, args.assets, args.seed * 7777 + i, (8, 12)[i % 2], (i // 2) % 2 == 0))
                 for i in range(args.games)]
        live = Live(model, games)
        carry = None
        for update in range(1, args.updates + 1):
            t0 = time.monotonic()
            model.train()
            full, offset, results, carry = collect(games, live, model, args.horizon, carry)
            t1 = time.monotonic()
            loss = ppo_update(full, offset, args.horizon, model, optim, args)
            decisions += int(full['valid'][offset:].sum())
            event = dict(phase='ppo', update=update, decisions=decisions, loss=loss, matches=len(results),
                         collect_s=round(t1 - t0, 2), update_s=round(time.monotonic() - t1, 2))
            if update % args.eval_every == 0 or update == args.updates:
                event['curve'] = evaluate(model, lib, args.assets, args.eval_fixtures, args.eval_seed)
                save(model, args.out / f'update-{update}.pt')
            s1.log(args.out, **event)
    save(model, args.out / 'final.pt')
    final_seed = args.eval_seed + 500000
    result = evaluate(model, lib, args.assets, args.final_fixtures, final_seed)
    ablation = None
    if args.memory != 'none':
        model.zero_memory = True
        ablation = evaluate(model, lib, args.assets, args.final_fixtures, final_seed)
        model.zero_memory = False
    s1.log(args.out, phase='final', base=args.base, memory=args.memory, seed=args.seed, decisions=decisions,
           fixtures=args.final_fixtures, hours=round((time.monotonic() - start) / 3600, 2), zero_memory=ablation, **result)
    (args.out / 'summary.json').write_text(json.dumps(dict(base=args.base, memory=args.memory, seed=args.seed,
                                                           decisions=decisions, actor_parameters=model.parameter_count(),
                                                           final=result, zero_memory=ablation), indent=1))


if __name__ == '__main__':
    main()
