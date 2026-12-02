"""Train the shared Canyon pilot using TorchRL PPO and the native match simulator."""
import argparse
import json
import time
from contextlib import ExitStack
from pathlib import Path

import numpy as np
import torch
from tensordict import TensorDict
from tensordict.nn import TensorDictModule
from torchrl.modules import ProbabilisticActor
from torchrl.objectives import ClipPPOLoss
from torchrl.objectives.value.functional import generalized_advantage_estimate

from canyon_torch_policy import CanyonAction, Pilot


def objective(model):
    module = TensorDictModule(model, in_keys=['obs'], out_keys=['raw', 'scale'])
    actor = ProbabilisticActor(module, in_keys={'raw': 'raw', 'scale': 'scale'},
                               out_keys=['action'], distribution_class=CanyonAction,
                               return_log_prob=True, log_prob_key='action_log_prob')
    critic = TensorDictModule(model.critic, in_keys=['critic_obs'], out_keys=['state_value'])
    return ClipPPOLoss(actor, critic, functional=False, critic_coeff=0.5, entropy_bonus=False,
                       normalize_advantage=False, loss_critic_type='l2')


@torch.no_grad()
def collect(games, model, horizon, device, unsupported_advance_cost=0.):
    rows = []
    completed = []
    for _ in range(horizon):
        states = [game.state() for game in games]
        ctx = torch.from_numpy(np.concatenate([s[0] for s in states])).to(device)
        alive = torch.from_numpy(np.concatenate([s[1] for s in states])).to(device).bool()
        obs = ctx[:, :99]
        dist = CanyonAction(*model(obs))
        actions = dist.sample()
        per_game = np.split(actions.cpu().numpy(), np.cumsum([g.seats for g in games[:-1]]))
        rewards, ends, following = [], [], []
        for game, action in zip(games, per_game):
            reward, done, winner = game.step(action)
            next_ctx, next_alive = game.state()
            rewards.append(reward)
            ends.append(np.logical_or(~next_alive.astype(bool), done))
            following.append(next_ctx)
            if done:
                completed.append((game.seats // 2, winner))
                game.reset()
        step_reward = torch.from_numpy(np.concatenate(rewards)).to(device)
        if unsupported_advance_cost:
            # Actor entries 93..95 encode covering allies, known local threats, and nearby allies.
            # The latter two are counts capped at four. Escape/sprint retains its original reward.
            threats, nearby = 4 * obs[:, 94], 4 * obs[:, 95]
            unsupported = (obs[:, 93] == 0) & (threats >= 2) & (threats > nearby + 1)
            advance = (actions[:, 0] > .25) & (actions[:, 6] != 4)
            step_reward = step_reward - unsupported_advance_cost * (unsupported & advance & alive)
        nxt = torch.from_numpy(np.concatenate(following)).to(device)
        rows.append(TensorDict(dict(
            obs=obs, critic_obs=ctx, action=actions, action_log_prob=dist.log_prob(actions),
            state_value=model.critic(ctx), next_value=model.critic(nxt), alive=alive,
            reward=step_reward.unsqueeze(-1),
            done=torch.from_numpy(np.concatenate(ends)).to(device).unsqueeze(-1)),
            batch_size=[len(obs)]))
    data = torch.stack(rows)
    advantage, target = generalized_advantage_estimate(
        0.99, 0.95, data['state_value'], data['next_value'], data['reward'], data['done'], time_dim=0)
    data.set('advantage', advantage)
    data.set('value_target', target)
    live = data[data['alive']]
    adv = live['advantage']
    live.set('advantage', (adv - adv.mean()) / adv.std(unbiased=False).clamp_min(1e-8))
    return live, completed


def update(batch, model, loss, optimizer, epochs, minibatch):
    losses = []
    for _ in range(epochs):
        for ids in torch.randperm(len(batch), device=batch['obs'].device).split(minibatch):
            metrics = loss(batch[ids])
            total = metrics['loss_objective'] + metrics['loss_critic']
            optimizer.zero_grad(set_to_none=True)
            total.backward()
            torch.nn.utils.clip_grad_norm_(model.parameters(), 1.0, error_if_nonfinite=True)
            optimizer.step()
            losses.append(float(total.detach()))
    return float(np.mean(losses))


def main():
    from canyon_training_gym import Gym, load_library
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library', type=Path, required=True)
    parser.add_argument('--assets', type=Path, default=Path('Content/CanyonAI'))
    parser.add_argument('--init', type=Path, default=Path('Content/CanyonAI/pilot.bin'))
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--seed', type=int, default=73191)
    parser.add_argument('--updates', type=int, default=4)
    parser.add_argument('--horizon', type=int, default=128)
    parser.add_argument('--games', type=int, default=4, help='Alternates 8v8 and 12v12')
    parser.add_argument('--epochs', type=int, default=2)
    parser.add_argument('--minibatch', type=int, default=256)
    parser.add_argument('--lr', type=float, default=0.0001)
    parser.add_argument('--device', default='cpu')
    parser.add_argument('--threads', type=int, default=2)
    parser.add_argument('--unsupported-advance-cost', type=float, default=0.,
                        help='Training cost per forward decision when locally outnumbered without reported cover')
    args = parser.parse_args()
    if not np.isfinite(args.unsupported_advance_cost) or args.unsupported_advance_cost < 0.:
        parser.error('--unsupported-advance-cost must be finite and nonnegative')
    if min(args.games, args.updates, args.horizon, args.epochs, args.minibatch, args.threads) < 1:
        parser.error('Counts must be positive')
    if not np.isfinite(args.lr) or args.lr <= 0:
        parser.error('The learning rate must be finite and positive')
    if args.seed < 0 or args.seed + args.games - 1 >= 2**64:
        parser.error('Match seeds must fit in an unsigned 64-bit integer')
    if args.out.resolve() == args.init.resolve():
        parser.error('Choose a separate output checkpoint')
    torch.manual_seed(args.seed)
    torch.set_num_threads(args.threads)
    model = Pilot.load(args.init).to(args.device)
    loss = objective(model)
    optim = torch.optim.Adam(model.parameters(), lr=args.lr)
    lib = load_library(args.library)
    with ExitStack() as stack:
        games = [stack.enter_context(Gym(lib, args.assets, args.seed + i, (8, 12)[i % 2],
                                         (i // 2) % 2 == 0)) for i in range(args.games)]
        for index in range(args.updates):
            start = time.monotonic()
            batch, completed = collect(games, model, args.horizon, args.device, args.unsupported_advance_cost)
            mid = time.monotonic()
            mean_loss = update(batch, model, loss, optim, args.epochs, args.minibatch)
            print(json.dumps(dict(update=index + 1, live_samples=len(batch), loss=mean_loss,
                                  completed=completed, collect_s=mid - start,
                                  update_s=time.monotonic() - mid)), flush=True)
    model.save(args.out)


if __name__ == '__main__':
    main()
