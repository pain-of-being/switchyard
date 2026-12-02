"""Stage 1 pressure test (docs/canyon-ai-redesign.md): one arm and seed, imitation of the v1 teacher, then PPO
self-play, then a fresh fixed-fixture evaluation against the v1 teacher.

Arms differ only in what the actor sees (canyon_token_models.py): the same imitation data recipe, critic, PPO settings,
decision budget and evaluation apply to all of them.

  python canyon_stage1.py --library libmech_canyon_gym.so --arm token --seed 1 --out runs/token-1
  python canyon_stage1.py --library libmech_canyon_gym.so --arm control --init control-best.bin --out runs/control

Evaluation: each fixture fixes a seed, team size (8 then 12) and start (close bowls, then full-map drops) and is played
twice with the pilot flying each team against the teacher. A fixture scores win 1, draw 0.5, averaged over its two games,
and the standard error treats a fixture as one sample, as teacher_arena does.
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
from canyon_torch_policy import CanyonAction, Pilot  # noqa: E402
from canyon_token_models import TokenPilot, VectorPilot, load, save  # noqa: E402
from canyon_training_gym import Gym, load_library  # noqa: E402


POOL = None


def pmap(fn, items):
    """Map over independent matches on the worker pool (or inline with one worker), keeping order."""
    items = list(items)
    return list(POOL.map(fn, items)) if POOL else [fn(x) for x in items]


def inputs(game):
    ctx, alive = game.state()
    tok, mask = game.tokens()
    return ctx, alive.astype(bool), tok, mask


def to_t(*arrays):
    return [torch.from_numpy(np.ascontiguousarray(a)) for a in arrays]


@torch.no_grad()
def act(model, obs, tok, mask, deterministic):
    raw, scale = model(obs, tok, mask)
    dist = CanyonAction(raw, scale)
    return (dist.mode if deterministic else dist.sample()), dist


def log(out, **event):
    event['t'] = round(time.time(), 1)
    line = json.dumps(event)
    print(line, flush=True)
    with (out / 'log.jsonl').open('a') as stream:
        stream.write(line + '\n')


# ---------------------------------------------------------------------------------------------------------------- imitation
def imitation(model, lib, args, out):
    obs_rows, tok_rows, mask_rows, act_rows = [], [], [], []
    with ExitStack() as stack:
        games = [stack.enter_context(Gym(lib, args.assets, args.seed * 1000 + i, (8, 12)[i % 2], (i // 2) % 2 == 0))
                 for i in range(args.bc_games)]
        def teacher_step(game):
            ctx, alive, tok, mask = inputs(game)
            teacher = game.teacher_actions()
            row = (ctx[alive, :99], tok[alive].astype(np.float16), mask[alive], teacher[alive])
            _, done, _ = game.step(teacher)
            if done:
                game.reset()
            return row

        for _ in range(args.bc_steps):
            for o, tk, m, a in pmap(teacher_step, games):
                obs_rows.append(o); tok_rows.append(tk); mask_rows.append(m); act_rows.append(a)
    obs, tok, mask, target = to_t(np.concatenate(obs_rows), np.concatenate(tok_rows), np.concatenate(mask_rows),
                                  np.concatenate(act_rows))
    n = len(obs)
    held = torch.zeros(n, dtype=torch.bool)
    held[torch.randperm(n, generator=torch.Generator().manual_seed(args.seed))[: n // 10]] = True
    optim = torch.optim.Adam(model.parameters(), lr=args.bc_lr)
    for epoch in range(args.bc_epochs):
        model.train()
        losses = []
        for ids in torch.randperm(n).split(args.minibatch):
            ids = ids[~held[ids]]
            raw, scale = model(obs[ids], tok[ids].float(), mask[ids])
            loss = -CanyonAction(raw, scale).log_prob(target[ids]).mean()
            optim.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            optim.step()
            losses.append(float(loss))
        agree = holdout_agreement(model, obs[held], tok[held].float(), mask[held], target[held])
        log(out, phase='imitation', epoch=epoch + 1, samples=n, loss=float(np.mean(losses)), **agree)


@torch.no_grad()
def holdout_agreement(model, obs, tok, mask, target):
    action, _ = act(model, obs, tok, mask, True)
    disc = (action[:, 4:] == target[:, 4:]).float().mean(0).tolist()
    return dict(target_agree=disc[0], aim_agree=disc[1], fire_agree=disc[2],
                control_mae=float((action[:, :4] - target[:, :4]).abs().mean()))


# ---------------------------------------------------------------------------------------------------------------- PPO
@torch.no_grad()
def collect(games, model, horizon):
    rows, results = [], []
    for _ in range(horizon):
        snap = pmap(inputs, games)
        ctx = np.concatenate([s[0] for s in snap]); alive = np.concatenate([s[1] for s in snap])
        tok = np.concatenate([s[2] for s in snap]); mask = np.concatenate([s[3] for s in snap])
        ctx_t, tok_t, mask_t = to_t(ctx, tok, mask)
        actions, dist = act(model, ctx_t[:, :99], tok_t, mask_t, False)
        split = np.split(actions.numpy(), np.cumsum([g.seats for g in games[:-1]]))
        def advance(pair):
            game, action = pair
            reward, done, winner = game.step(action)
            nctx, nalive = game.state()
            end = np.logical_or(~nalive.astype(bool), done)
            if done:
                game.reset()
            return reward, nctx, end, (game.size, winner) if done else None

        rewards, ends, following = [], [], []
        for reward, nctx, end, result in pmap(advance, zip(games, split)):
            rewards.append(reward); following.append(nctx); ends.append(end)
            if result:
                results.append(result)
        nxt = torch.from_numpy(np.concatenate(following))
        rows.append(dict(obs=ctx_t[:, :99], tok=tok_t.half(), mask=mask_t, ctx=ctx_t, action=actions,
                         logp=dist.log_prob(actions), value=model.critic(ctx_t).squeeze(-1),
                         next_value=model.critic(nxt).squeeze(-1), reward=torch.from_numpy(np.concatenate(rewards)),
                         done=torch.from_numpy(np.concatenate(ends)).float(), alive=torch.from_numpy(alive)))
    data = {k: torch.stack([r[k] for r in rows]) for k in rows[0]}
    adv = torch.zeros_like(data['reward'])
    running = torch.zeros_like(data['reward'][0])
    for t in reversed(range(horizon)):
        nonterminal = 1. - data['done'][t]
        delta = data['reward'][t] + 0.99 * data['next_value'][t] * nonterminal - data['value'][t]
        running = delta + 0.99 * 0.95 * nonterminal * running
        adv[t] = running
    data['target'] = adv + data['value']
    data['adv'] = adv
    live = data['alive'].bool()
    flat = {k: v[live] for k, v in data.items()}
    flat['adv'] = (flat['adv'] - flat['adv'].mean()) / flat['adv'].std(unbiased=False).clamp_min(1e-8)
    return flat, results


def ppo_update(batch, model, optim, epochs, minibatch, clip=0.2):
    losses = []
    n = len(batch['obs'])
    for _ in range(epochs):
        for ids in torch.randperm(n).split(minibatch):
            raw, scale = model(batch['obs'][ids], batch['tok'][ids].float(), batch['mask'][ids])
            logp = CanyonAction(raw, scale).log_prob(batch['action'][ids])
            ratio = (logp - batch['logp'][ids]).exp()
            adv = batch['adv'][ids]
            policy = -torch.min(ratio * adv, ratio.clamp(1 - clip, 1 + clip) * adv).mean()
            value = (model.critic(batch['ctx'][ids]).squeeze(-1) - batch['target'][ids]).pow(2).mean()
            loss = policy + 0.5 * value
            optim.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            optim.step()
            losses.append(float(loss))
    return float(np.mean(losses))


# ---------------------------------------------------------------------------------------------------------------- evaluation
@torch.no_grad()
def play_fixture(model, lib, assets, f, base_seed):
    size, close = (8, 12)[f % 2], (f // 2) % 2 == 0
    games = []
    for side in (0, 1):
        with Gym(lib, assets, base_seed + f, size, close) as game:
            ours = slice(side * size, (side + 1) * size)
            while True:
                actions = game.teacher_actions()
                ctx, alive, tok, mask = inputs(game)
                ctx_t, tok_t, mask_t = to_t(ctx[ours], tok[ours], mask[ours])
                pilot, _ = act(model, ctx_t[:, :99], tok_t, mask_t, True)
                actions[ours][alive[ours]] = pilot.numpy()[alive[ours]]
                _, done, winner = game.step(actions)
                if done:
                    games.append(1. if winner == side else (0.5 if winner < 0 else 0.))
                    break
    return size, float(np.mean(games))


@torch.no_grad()
def evaluate(model, lib, assets, fixtures, base_seed):
    model.eval()
    played = pmap(lambda f: play_fixture(model, lib, assets, f, base_seed), range(fixtures))
    per_fixture = [s for _, s in played]
    by_size = {8: [s for z, s in played if z == 8], 12: [s for z, s in played if z == 12]}

    def stat(xs):
        return dict(score=float(np.mean(xs)), se=float(np.std(xs, ddof=1) / math.sqrt(len(xs))) if len(xs) > 1 else 0.)
    return dict(all=stat(per_fixture), **{f'{s}v{s}': stat(v) for s, v in by_size.items() if v})


# ---------------------------------------------------------------------------------------------------------------- main
def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--library', type=Path, required=True)
    p.add_argument('--assets', type=Path, default=Path('Content/CanyonAI'))
    p.add_argument('--arm', choices=('vector', 'token', 'control'), required=True)
    p.add_argument('--init', type=Path, help='native checkpoint for the control arm (evaluation only)')
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--threads', type=int, default=4, help='torch intra-op threads')
    p.add_argument('--workers', type=int, default=1, help='matches stepped in parallel (the native calls release the GIL)')
    p.add_argument('--vector-hidden', type=int, default=256, help='256 matches the token actor size')
    p.add_argument('--token-width', type=int, default=64)
    p.add_argument('--bc-games', type=int, default=4)
    p.add_argument('--bc-steps', type=int, default=1500)
    p.add_argument('--bc-epochs', type=int, default=6)
    p.add_argument('--bc-lr', type=float, default=1e-3)
    p.add_argument('--updates', type=int, default=200)
    p.add_argument('--horizon', type=int, default=128)
    p.add_argument('--games', type=int, default=4)
    p.add_argument('--epochs', type=int, default=2)
    p.add_argument('--minibatch', type=int, default=512)
    p.add_argument('--lr', type=float, default=1e-4)
    p.add_argument('--eval-every', type=int, default=50)
    p.add_argument('--eval-fixtures', type=int, default=16)
    p.add_argument('--final-fixtures', type=int, default=100)
    p.add_argument('--eval-seed', type=int, default=7400001, help='curve fixtures; the final test uses eval-seed + 500000')
    args = p.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    torch.set_num_threads(args.threads)
    global POOL
    POOL = ThreadPoolExecutor(args.workers) if args.workers > 1 else None
    lib = load_library(args.library)
    final_seed = args.eval_seed + 500000

    if args.arm == 'control':
        native = Pilot.load(args.init)
        model = VectorPilot(128)
        model.actor.load_state_dict(native.actor.state_dict())
        model.critic.load_state_dict(native.critic.state_dict())
        with torch.no_grad():
            model.log_std.copy_(native.log_std)
        result = evaluate(model, lib, args.assets, args.final_fixtures, final_seed)
        log(args.out, phase='final', arm='control', fixtures=args.final_fixtures, **result)
        (args.out / 'summary.json').write_text(json.dumps(dict(arm='control', init=str(args.init), final=result), indent=1))
        return

    model = VectorPilot(args.vector_hidden) if args.arm == 'vector' else TokenPilot(width=args.token_width)
    log(args.out, phase='start', actor_parameters=model.parameter_count(), args=vars_json(args))
    start = time.monotonic()
    imitation(model, lib, args, args.out)
    save(model, args.out / 'imitation.pt')
    optim = torch.optim.Adam(model.parameters(), lr=args.lr)
    decisions = 0
    with ExitStack() as stack:
        games = [stack.enter_context(Gym(lib, args.assets, args.seed * 7777 + i, (8, 12)[i % 2], (i // 2) % 2 == 0))
                 for i in range(args.games)]
        for update in range(1, args.updates + 1):
            t0 = time.monotonic()
            model.train()
            batch, results = collect(games, model, args.horizon)
            t1 = time.monotonic()
            loss = ppo_update(batch, model, optim, args.epochs, args.minibatch)
            decisions += len(batch['obs'])
            event = dict(phase='ppo', update=update, decisions=decisions, loss=loss, matches=len(results),
                         collect_s=round(t1 - t0, 2), update_s=round(time.monotonic() - t1, 2))
            if update % args.eval_every == 0 or update == args.updates:
                event['curve'] = evaluate(model, lib, args.assets, args.eval_fixtures, args.eval_seed)
                save(model, args.out / f'update-{update}.pt')
            log(args.out, **event)
    save(model, args.out / 'final.pt')
    result = evaluate(model, lib, args.assets, args.final_fixtures, final_seed)
    log(args.out, phase='final', arm=args.arm, seed=args.seed, decisions=decisions, fixtures=args.final_fixtures,
        hours=round((time.monotonic() - start) / 3600, 2), **result)
    (args.out / 'summary.json').write_text(json.dumps(dict(arm=args.arm, seed=args.seed, decisions=decisions,
                                                           actor_parameters=model.parameter_count(), final=result), indent=1))


def vars_json(args):
    return {k: (str(v) if isinstance(v, Path) else v) for k, v in vars(args).items()}


if __name__ == '__main__':
    main()
