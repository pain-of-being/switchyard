"""Fit a weak approach prior to broadcast decisions. Hold entire drops out."""
import argparse
import csv
import json
import math
from pathlib import Path


def probability(weights, features):
    return 1 / (1 + math.exp(-sum(w * x for w, x in zip(weights, features))))


def evaluate(rows, weights):
    predicted = [probability(weights, x) for x, _ in rows]
    return {
        'intervals': len(rows),
        'correct': sum((p >= .5) == bool(y) for p, (_, y) in zip(predicted, rows)),
        'brier': round(sum((p - y) ** 2 for p, (_, y) in zip(predicted, rows)) / len(rows), 4)
    }


def fit(csv_path, output):
    splits = {'train': [], 'heldout': []}
    videos = {key: set() for key in splits}
    with csv_path.open(newline='') as stream:
        for row in csv.DictReader(stream):
            split = row['split']
            videos[split].add(row['video_id'])
            # Missing pre-action features contribute zero. The intercept still sees the outcome.
            features = [1] + [{'1': 1, '0': -1, '': 0}[row[key]] for key in ('companion', 'established_lane')]
            y = int(row['closes'])
            if y not in (0, 1) or int(row['end_s']) <= int(row['start_s']):
                raise ValueError(row)
            splits[split].append((features, y))
    if not splits['train'] or videos['train'] & videos['heldout']:
        raise ValueError('Need training rows and distinct held-out matches')
    weights = [0.] * 3
    for _ in range(600):
        # Quadratic shrinkage including the intercept. Each annotated decision gets one vote.
        grad = weights.copy()
        for x, y in splits['train']:
            residual = probability(weights, x) - y
            grad = [g + residual * xi for g, xi in zip(grad, x)]
        weights = [w - .2 * g / len(splits['train']) for w, g in zip(weights, grad)]
    output.mkdir(parents=True, exist_ok=True)
    (output / 'approach.prior').write_text('canyon-approach-v1 ' + ' '.join(map(str, weights)) + '\n')
    report = {key: evaluate(rows, weights) for key, rows in splits.items() if rows}
    if splits['heldout']:
        report['heldout_train_prevalence_baseline'] = evaluate(splits['heldout'], [math.log((1 + sum(y for _, y in splits['train'])) /
            (1 + sum(1 - y for _, y in splits['train']))), 0, 0])
    (output / 'approach_scores.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--csv', type=Path, default=Path(__file__).with_name('approaches.csv'))
    args = parser.parse_args()
    fit(args.csv, args.output)
