"""Browse Canyon duel bookmarks or replay the recorded samples from a complete -DuelTrace trial."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from datetime import datetime, timezone
import io
import json
import math
import os
from pathlib import Path
import re
import shutil
from statistics import median
import subprocess
from uuid import UUID
import webbrowser


MARKER = re.compile(r"\bDuel (bookmark|seen|shot|missile launch|missile arrival) \|\s*")
FIELDS = re.compile(r"(\w+)=(V\([^)]*\)|[^\s]+)")
INTEGERS = {"pilot", "target", "observer", "anchor", "jointValid", "atImpactValid", "pair", "round", "cmd", "mount", "tube", "region", "facing", "arrivalCmd"}
DECIMALS = {"tick", "seconds", "view", "test", "armor", "structure", "launchView", "arrivalView"}
POINTS = {"muzzle", "impact", "joint", "atImpact"}
CHOICES = {
    "sample": {"fresh", "held", "arrival", "unpaired"},
    "pose": {"display", "history"},
    "side": {"server", "client"},
    "flight": {"missile"},
    "contact": {"MECH", "COVER", "MISS"},
}


def parse_diagnostic(line):
    match = MARKER.search(line)
    if not match:
        return None
    kind = match[1]
    row = {}
    for key, value in FIELDS.findall(line[match.end():]):
        try:
            if key in POINTS:
                # The first Unreal traces used FVector::ToCompactString instead of CSV.
                parts = re.findall(r"[XYZ]=([^, )]+)", value) if value.startswith("V(") else value.split(",")
                point = tuple(map(float, parts))
                if len(point) == 3 and all(map(math.isfinite, point)):
                    row[key] = point
            elif key in INTEGERS:
                row[key] = int(value)
            elif key in DECIMALS:
                number = float(value)
                if math.isfinite(number):
                    row[key] = number
            elif key in CHOICES and value in CHOICES[key]:
                row[key] = value
            elif key == "id" and kind == "bookmark":
                row[key] = str(UUID(value))
            elif key == "utc" and kind == "bookmark":
                date = datetime.fromisoformat(value.replace("Z", "+00:00"))
                if date.tzinfo is None:
                    date = date.replace(tzinfo=timezone.utc)
                row[key] = date.astimezone(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")
        except (ValueError, OverflowError):
            continue
    if row.get("jointValid") == 0 or row.get("anchor") == -1:
        row.pop("joint", None)
    if row.get("atImpactValid") == 0 or row.get("anchor") == -1:
        row.pop("atImpact", None)
    if kind == "bookmark":
        if not {"id", "pilot", "pair", "round", "tick", "seconds", "side"} <= row.keys() or row["seconds"] <= 0:
            return None
    elif not {"cmd", "mount"} <= row.keys():
        return None
    elif kind in {"seen", "shot", "missile arrival"} and "contact" not in row:
        return None
    return kind, row


def read_trace(path):
    with path.open("rb") as raw:
        encoding = "utf-16" if raw.read(2) in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig"
        raw.seek(0)
        with io.TextIOWrapper(raw, encoding=encoding, errors="replace") as stream:
            for line in stream:
                item = parse_diagnostic(line)
                if item:
                    yield item


@dataclass
class Capture:
    marks: dict = field(default_factory=dict)
    events: dict = field(default_factory=dict)
    latest_file: float = 0.0

    def add(self, kind, row):
        identity = tuple(sorted(row.items()))
        if kind == "bookmark":
            self.marks[identity] = row
        else:
            self.events[(kind, identity)] = (kind, row)

    def metadata(self):
        if not self.marks:
            return None
        # The server's stamp takes precedence when clock precision differs between writers.
        mark = min(self.marks.values(), key=lambda r: (r["side"] != "server", r["tick"], r["pilot"]))
        return {key: mark[key] for key in ("id", "pilot", "pair", "round", "tick", "seconds", "utc") if key in mark}

    def recorded_at(self):
        mark = self.metadata()
        if mark and "utc" in mark:
            return datetime.fromisoformat(mark["utc"].replace("Z", "+00:00")).timestamp()
        return self.latest_file

    def perspectives(self):
        return sorted({(r["side"], r.get("observer", -1)) for r in self.marks.values()})


def discover(path):
    direct_id = None
    if path.is_file():
        if path.suffix.lower() != ".duelclip":
            raise ValueError("Choose a .duelclip file or a directory of clips or trial logs.")
        root = next((p for p in path.parents if p.name.lower() == "duelbookmarks"), path.parent)
    elif path.is_dir():
        root = path
    else:
        raise ValueError(f"No replay input at {path}.")
    groups = {}
    warnings = []
    trial_paths = [root / name for name in ("Server.log", "Shooter.log", "Target.log", "Fresh.log")]
    if any(p.is_file() for p in trial_paths):
        trial = Capture()
        for log in trial_paths:
            if log.is_file():
                for kind, row in read_trace(log):
                    if kind != "bookmark":
                        trial.add(kind, row)
        groups["trial"] = trial
    clips = (Path(directory) / name for directory, _, names in os.walk(root) for name in names
             if name.lower().endswith(".duelclip"))
    for clip in sorted(clips):
        items = list(read_trace(clip))
        ids = {r["id"] for kind, r in items if kind == "bookmark"}
        if len(ids) != 1:
            warnings.append(f"Skipping {clip}: expected one shared bookmark ID, found {len(ids)}.")
            continue
        guid = ids.pop()
        if path.is_file() and path.resolve() == clip.resolve():
            direct_id = guid
        capture = groups.setdefault(guid, Capture())
        capture.latest_file = max(capture.latest_file, clip.stat().st_mtime)
        for kind, row in items:
            capture.add(kind, row)
    if path.is_file() and not direct_id:
        raise ValueError(f"{path} has no unambiguous valid bookmark header.")
    if not groups:
        raise ValueError(f"No duel bookmarks or trial logs found in {root}." + ("\n" + "\n".join(warnings) if warnings else ""))
    return root, groups, direct_id, warnings


def contact_difference(seen, verdict):
    if seen["contact"] != verdict["contact"]:
        return "surface"
    if verdict["contact"] != "MECH":
        return "same"
    if "target" in seen and "target" in verdict:
        if min(seen["target"], verdict["target"]) < 0:
            return "unknown"
        if seen["target"] != verdict["target"]:
            return "target"
    if "region" not in seen or "region" not in verdict:
        return "unknown"
    if seen["region"] != verdict["region"]:
        return "section"
    if verdict["region"] in {0, 6, 7}:
        if seen.get("facing") not in {1, 2} or verdict.get("facing") not in {1, 2}:
            return "unknown"
        if seen["facing"] != verdict["facing"]:
            return "facing"
    return "same"


def discharge(row):
    if row.get("pilot", -1) < 0 or row["cmd"] <= 0:
        return None
    return row["pilot"], row.get("pair"), row.get("round"), row["cmd"], row["mount"]


def tube_identity(row):
    key = discharge(row)
    view = row.get("launchView", row.get("view"))
    if key is None or row.get("tube", -1) < 0 or view is None:
        return None
    return (*key, row["tube"], view)


def record_clock(record):
    # A pilot's displayed pose time is available even when no server tick was captured.
    for kind in ("shot", "arrival", "seen", "launch"):
        if "tick" in record.get(kind, {}):
            return record[kind]["tick"]
    for kind, field_name in (("arrival", "arrivalView"), ("seen", "view"), ("launch", "view")):
        if field_name in record.get(kind, {}):
            return record[kind][field_name]
    return 0.0


def replay_samples(capture):
    records = []
    tubes = defaultdict(list)
    views = defaultdict(list)
    observed = []
    used_views = set()
    for kind, row in capture.events.values():
        if kind == "seen":
            observed.append(row)
            if (key := discharge(row)) is not None:
                views[key].append(row)
            continue
        component = {"shot": "shot", "missile launch": "launch", "missile arrival": "arrival"}[kind]
        key = tube_identity(row)
        record = next((r for r in tubes[key] if component not in r), None) if key is not None else None
        if record is None:
            record = {}
            records.append(record)
            if key is not None:
                tubes[key].append(record)
        record[component] = row
    for record in records:
        reference = record.get("shot") or record.get("arrival") or record["launch"]
        candidates = views.get(discharge(reference), [])
        time = reference.get("launchView", reference.get("view"))
        if candidates:
            if len(candidates) == 1:
                seen = candidates[0]
            else:
                timed = [r for r in candidates if "view" in r]
                seen = min(timed, key=lambda r: abs(r["view"] - time)) if time is not None and timed else None
            if seen is not None:
                record["seen"] = seen
                used_views.add(id(seen))
                verdict = record.get("shot") or record.get("arrival")
                if verdict:
                    record["difference"] = contact_difference(seen, verdict)
    records.extend({"seen": r} for r in observed if id(r) not in used_views)
    return sorted(records, key=record_clock)


def clock_label(tick):
    minutes, ms = divmod(round(tick * 1000), 60000)
    return f"{minutes:02d}:{ms / 1000:06.3f}"


def describe(mark):
    if not mark:
        return "Whole trial"
    utc = mark.get("utc", "").replace("T", " ").replace("Z", " UTC")
    return ((utc + " · " if utc else "") + f"{clock_label(mark['tick'])} server time · pairing {mark['pair']}, round {mark['round']} · "
            f"marked by pilot {mark['pilot']} · {mark['id'][:8]}")


def resolve_id(value, groups):
    text = value.strip().lower()
    if text == "trial" and "trial" in groups:
        return "trial"
    prefix = text.strip("{}").replace("-", "")
    matches = [key for key in groups if key != "trial" and prefix and key.replace("-", "").startswith(prefix)]
    if len(matches) != 1:
        raise ValueError(f"Bookmark {value!r} {'is ambiguous' if matches else 'was not found'}. Use --list to see the IDs.")
    return matches[0]


def print_summary(records):
    matches = [r for r in records if "seen" in r and "shot" in r]
    verdicts = [r["shot"] for r in records if "shot" in r]
    offsets = sorted(math.dist(r["seen"]["joint"], r["shot"]["joint"]) for r in matches
                     if "joint" in r["seen"] and "joint" in r["shot"] and
                     ("anchor" not in r["seen"] or "anchor" not in r["shot"] or r["seen"]["anchor"] == r["shot"]["anchor"]))
    print(f"Matched {len(matches)} server samples by pilot, mount and command.")
    if verdicts:
        hits = sum(row["contact"] == "MECH" for row in verdicts)
        print(f"Mech contacts on server shot verdicts: {hits} of {len(verdicts)}.")
    else:
        print("No server shot verdicts are available in this capture.")
    if offsets:
        print(f"Median rendered-to-tested forearm offset {median(offsets):.2f} cm.")
    comparisons = defaultdict(Counter)
    for r in records:
        if "difference" in r:
            projectile = "arrival" in r or r.get("shot", {}).get("sample") == "arrival"
            label = "Launch sight versus projectile arrival" if projectile else "Pilot sight versus server trace"
            comparisons[label][r["difference"]] += 1
            verdict = r.get("shot") or r["arrival"]
            if r["seen"]["contact"] == verdict["contact"] == "MECH":
                known = r["seen"].get("target", -1) >= 0 and verdict.get("target", -1) >= 0
                comparisons[label]["knownTargets" if known else "unknownTargets"] += 1
    for label, differences in comparisons.items():
        details = [f"{differences['surface']} different surfaces", f"{differences['section']} different sections",
                   f"{differences['facing']} different torso facings"]
        if differences["knownTargets"]:
            details.append(f"{differences['target']} different targets in {differences['knownTargets']} identified comparisons")
        if differences["unknownTargets"]:
            details.append(f"target IDs unavailable for {differences['unknownTargets']} mech comparisons")
        if differences["unknown"]:
            details.append(f"{differences['unknown']} contact comparisons lack detail")
        print(label + ": " + ", ".join(details) + ".")
    timing = Counter(r["shot"].get("sample") for r in records if "shot" in r)
    if any(k in timing for k in ("fresh", "held", "arrival")):
        print(f"Received input: {timing['fresh']}. Held input: {timing['held']}. Projectile arrivals: {timing['arrival']}.")
    print(f"{sum('seen' not in r for r in records)} server-only samples, "
          f"{sum(len(r) == 1 and 'seen' in r for r in records)} pilot-only samples.")
    if not records:
        print("No shot or missile events were recorded in this capture.")


def open_in_browser(output):
    target = output.resolve()
    if os.environ.get("WSL_DISTRO_NAME") and not os.environ.get("BROWSER"):
        explorer = shutil.which("explorer.exe")
        converter = shutil.which("wslpath")
        if explorer and converter:
            windows_path = subprocess.check_output([converter, "-w", str(target)], text=True).strip()
            subprocess.Popen([explorer, windows_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return True
    return webbrowser.open(target.as_uri())


def default_source():
    root = Path(__file__).resolve().parents[1]
    guesses = [base / "Saved" / "DuelBookmarks" for base in (Path.cwd(), root, root / "MechPrototype")]
    if local := os.environ.get("LOCALAPPDATA"):
        guesses.append(Path(local) / "MechPrototype" / "Saved" / "DuelBookmarks")
    return next((folder for folder in guesses if folder.is_dir()), guesses[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, nargs="?", default=default_source(),
                        help="Trial folder, bookmark collection, or a .duelclip to open directly (default: Saved/DuelBookmarks)")
    parser.add_argument("--bookmark", help="Select a bookmark by GUID or unique prefix")
    parser.add_argument("--list", action="store_true", help="List available bookmarks with their full IDs")
    parser.add_argument("--open", action="store_true", help="Open the generated offline replay in the default browser")
    parser.add_argument("--output", type=Path, help="HTML destination (default: ShotReplay.html in the input folder)")
    args = parser.parse_args()
    try:
        root, groups, direct_id, warnings = discover(args.source)
        order = sorted(groups, key=lambda key: (key != "trial", -groups[key].recorded_at(), key))
        selected = resolve_id(args.bookmark, groups) if args.bookmark else direct_id or order[0]
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    for note in warnings:
        print(note)
    if args.list:
        for key in order:
            group = groups[key]
            sources = ", ".join(f"{side} {observer}" if observer >= 0 else side for side, observer in group.perspectives())
            print(f"{key}  {describe(group.metadata())}" + (f"  [{sources}]" if sources else ""))
        return
    captures = [{"id": key, "label": describe(groups[key].metadata()), "mark": groups[key].metadata(),
                 "sources": groups[key].perspectives(), "records": replay_samples(groups[key])} for key in order]
    output = args.output or root / "ShotReplay.html"
    if output.suffix.lower() not in {".htm", ".html"} or output.is_dir():
        parser.error("The output must be an HTML file.")
    payload = json.dumps({"selected": selected, "captures": captures}, separators=(",", ":"), allow_nan=False).replace("<", r"\u003c")
    try:
        output.write_text(HTML.replace("__DATA__", payload), encoding="utf-8")
    except OSError as error:
        parser.exit(1, f"{error}\n")
    current = next(c for c in captures if c["id"] == selected)
    print(current["label"])
    print_summary(current["records"])
    print(output)
    if args.open:
        try:
            if not open_in_browser(output):
                parser.exit(1, f"Open {output} in your browser. No default browser responded.\n")
        except (OSError, subprocess.CalledProcessError) as error:
            parser.exit(1, f"Replay saved at {output}. The browser could not open it: {error}\n")


HTML = """<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Canyon duel shot replay</title>
<style>
body{background:#101b24;color:#e5eded;font:16px system-ui;max-width:1000px;margin:32px auto;padding:0 20px}
h1{font-size:24px;margin:0 0 18px}p{line-height:1.5}button,select{font:inherit;padding:4px 6px;max-width:100%}
.controls{display:flex;flex-wrap:wrap;align-items:center;gap:10px 16px;margin:12px 0}.controls label{display:flex;align-items:center;gap:6px}
#exchange{max-width:100%}#index{width:clamp(120px,35vw,430px)}svg{display:block;width:100%;background:#172834;border:1px solid #3b5360}
.client{color:#5cdbca}.server{color:#ffbd63}output,#window{display:block;line-height:1.6;font-variant-numeric:tabular-nums}
output{margin:12px 0}#sources{color:#b3c6ce;margin:5px 0 14px}#window{margin:8px 0 0}
@media(max-width:600px){body{padding:0 10px;margin:12px auto}#exchange{width:100%}}
</style></head><body>
<h1>Canyon duel shot replay</h1>
<label>Exchange <select id="exchange"></select></label>
<p id="window"></p><p id="sources"></p>
<div class="controls">
<label>Firing pilot <select id="pilot"></select></label>
<label>Perspective <select id="perspective"><option value="both">Pilot and server</option><option value="client">Pilot’s sight</option><option value="server">Server evidence</option></select></label>
<label>Contacts <select id="filter"><option value="all">All samples</option><option value="surface">Different surface</option><option value="target">Different target</option><option value="section">Different section</option><option value="facing">Different torso facing</option></select></label>
<label>Timing <select id="timing"><option value="all">All timings</option><option value="fresh">Received input</option><option value="held">Held input</option><option value="launch">Missile launch</option><option value="arrival">Projectile arrival</option></select></label>
<label>Tested pose <select id="pose"><option value="all">All poses</option><option value="display">Shooter’s displayed pose</option><option value="history">Server history</option></select></label>
</div>
<p><span class="client">Teal shows the firing pilot’s sight.</span> <span class="server">Amber shows server evidence.</span> Crosses mark contacts and circles mark forearm joints. The dotted line shows forearm travel. Missile lines connect recorded endpoints of a curved flight.</p>
<div class="controls"><label>Sample <input type="range" id="index" min="0" max="0" value="0"></label><button id="play">Play</button>
<label>View <select id="view"><option value="top">Overhead</option><option value="side">Side</option></select></label></div>
<svg id="scene" viewBox="0 0 960 390" role="img" aria-label="Recorded pilot and server shot geometry"></svg>
<output id="status"></output>
<script id="replay-data" type="application/json">__DATA__</script>
<script>
const archive=JSON.parse(document.getElementById('replay-data').textContent);
const el=id=>document.getElementById(id);
const exchange=el('exchange'),pilot=el('pilot'),perspective=el('perspective'),filter=el('filter'),timing=el('timing'),pose=el('pose');
const index=el('index'),play=el('play'),view=el('view'),scene=el('scene'),status=el('status');
const timings={fresh:'received input',held:'held input',arrival:'projectile arrival',unpaired:'unpaired release'};
const poses={display:'displayed pose',history:'server history'};
const regions=['Center torso','Cockpit','Left arm','Right arm','Left leg','Right leg','Left torso','Right torso'];
let capture,data=[],timer;
for(const entry of archive.captures) exchange.add(new Option(entry.label,entry.id));
exchange.disabled=archive.captures.length===1;
function timestamp(value){
  const ms=Math.round(value*1000);
  return String(Math.floor(ms/60000)).padStart(2,'0')+':'+((ms%60000)/1000).toFixed(3).padStart(6,'0');
}
function sourceName(source){
  if(source[0]==='server') return 'server';
  return source[1]>=0?'client of pilot '+source[1]:'client (observer unrecorded)';
}
function selectCapture(){
  capture=archive.captures.find(c=>c.id===location.hash.slice(1)) || archive.captures.find(c=>c.id===archive.selected);
  exchange.value=capture.id;
  const m=capture.mark;
  const utc=m?.utc?m.utc.replace('T',' ').replace('Z',' UTC')+' · ':'';
  el('window').textContent=m?utc+'Marked by pilot '+m.pilot+' · pairing '+m.pair+', round '+m.round+' · '+
    timestamp(Math.max(0,m.tick-m.seconds))+' to '+timestamp(m.tick)+' server time · '+m.id:'Whole-trial trace';
  el('sources').textContent=capture.mark?'Recorded perspectives: '+capture.sources.map(sourceName).join(', '):'';
  const ids=new Set();
  for(const s of capture.sources) if(s[0]==='client'&&s[1]>=0) ids.add(s[1]);
  if(m&&m.pilot>=0) ids.add(m.pilot);
  for(const r of capture.records){const row=r.shot||r.seen||r.arrival||r.launch;if(row.pilot>=0) ids.add(row.pilot);}
  pilot.replaceChildren(new Option('All pilots','all'));
  for(const id of [...ids].sort((a,b)=>a-b)) pilot.add(new Option('Pilot '+id,id));
  pilot.disabled=!ids.size;
  for(const control of [filter,timing,pose]) control.value='all';
  perspective.value='both';
  const has=r=>capture.records.some(r);
  filter.disabled=!has(r=>r.difference);
  timing.disabled=!has(r=>r.launch||r.arrival||(r.shot&&r.shot.sample in timings));
  pose.disabled=!has(r=>r.shot&&r.shot.pose in poses);
  selectSamples();
}
function stop(){clearInterval(timer);timer=null;play.textContent='Play';}
function selectSamples(){
  stop();
  data=capture.records.filter(r=>{
    const server=r.shot||r.arrival||r.launch,who=(server||r.seen).pilot;
    const matchesTime=timing.value==='all'||r.shot?.sample===timing.value||
      (timing.value==='arrival'&&r.arrival)||(timing.value==='launch'&&r.launch);
    return (pilot.value==='all'||String(who)===pilot.value) &&
      (perspective.value!=='client'||r.seen) && (perspective.value!=='server'||server) &&
      (filter.value==='all'||r.difference===filter.value) && matchesTime &&
      (pose.value==='all'||r.shot?.pose===pose.value);
  });
  index.max=Math.max(0,data.length-1);index.value=0;
  index.disabled=data.length<2;play.disabled=data.length<2;render();
}
function contact(row){
  if(row.contact!=='MECH') return row.contact;
  const facing=[0,6,7].includes(row.region)?({1:' front',2:' rear'}[row.facing]||''):'';
  return (regions[row.region]||'Mech')+facing+(row.target>=0?' on pilot '+row.target:'');
}
function differentAnchors(a,b){
  return a?.anchor>=0 && b?.anchor>=0 && a.anchor!==b.anchor;
}
function draw(a,b,launch){
  const comparable=!differentAnchors(a,b);
  const points=[a?.muzzle,a?.impact,b?.muzzle,b?.impact,launch?.muzzle];
  if(comparable) points.push(a?.joint,b?.joint,b?.atImpact);
  const visible=points.filter(Boolean);
  if(!visible.length) return;
  const ray=[b,a].find(r=>r?.impact&&r.muzzle);
  const dx=ray?ray.impact[0]-ray.muzzle[0]:1,dy=ray?ray.impact[1]-ray.muzzle[1]:0,length=Math.hypot(dx,dy)||1;
  const xy=p=>view.value==='top'?[p[0],p[1]]:[(p[0]*dx+p[1]*dy)/length,p[2]];
  const coords=visible.map(xy),xs=coords.map(p=>p[0]),ys=coords.map(p=>p[1]);
  const x=Math.min(...xs),y=Math.min(...ys),w=Math.max(...xs)-x,h=Math.max(...ys)-y;
  const scale=Math.min(870/Math.max(1,w),300/Math.max(1,h));
  function at(p){const q=xy(p);return [480+scale*(q[0]-x-w/2),195-scale*(q[1]-y-h/2)];}
  function shape(tag,props){
    const node=document.createElementNS('http://www.w3.org/2000/svg',tag);
    for(const [k,v] of Object.entries(props)) node.setAttribute(k,v);
    scene.append(node);
  }
  function line(p,q,color,dash=''){shape('line',{x1:p[0],y1:p[1],x2:q[0],y2:q[1],stroke:color,'stroke-width':2,'stroke-dasharray':dash});}
  for(const [row,color] of [[b,'#ffbd63'],[a,'#5cdbca']]){
    if(!row) continue;
    const p=row.muzzle&&at(row.muzzle),q=row.impact&&at(row.impact);
    if(p&&q) line(p,q,color,row===a?'6 5':'');
    if(q){line([q[0]-5,q[1]-5],[q[0]+5,q[1]+5],color);line([q[0]-5,q[1]+5],[q[0]+5,q[1]-5],color);}
    if(comparable&&row.joint){const j=at(row.joint);shape('circle',{cx:j[0],cy:j[1],r:row===a?5:8,fill:'none',stroke:color,'stroke-width':2});}
  }
  if(comparable&&b?.joint&&b.atImpact) line(at(b.joint),at(b.atImpact),'#ffbd63','3 4');
  if(launch?.muzzle){const p=at(launch.muzzle);shape('rect',{x:p[0]-3,y:p[1]-3,width:6,height:6,fill:'#ffbd63'});}
}
function render(){
  scene.replaceChildren();
  if(!data.length){
    status.textContent=capture.records.length?'No recorded samples match these filters.':'No shots or missile events were recorded by the available perspectives in this window.';
    return;
  }
  const r=data[+index.value], a=perspective.value==='server'?null:r.seen;
  const b=perspective.value==='client'?null:r.shot||r.arrival||r.launch,launch=perspective.value==='client'?null:r.launch;
  draw(a,b,launch);
  const row=b||a,parts=['Sample '+(+index.value+1)+' / '+data.length];
  if(row.pair!==undefined) parts.push('pairing '+row.pair+' round '+row.round);
  if(row.pilot>=0) parts.push('firing pilot '+row.pilot);
  parts.push('input '+row.cmd,'mount '+row.mount);
  if(a) {
    parts.push((r.launch||r.arrival||r.shot?.flight==='missile'?'pilot rack sight ':'pilot sight ')+contact(a));
    if(a.tick!==undefined) parts.push('pilot sample time '+timestamp(a.tick));
  }
  if(b){
    if(b.tick!==undefined) parts.push('server time '+timestamp(b.tick));
    if(b.sample in timings) parts.push(timings[b.sample]);
    if(b.pose in poses) parts.push(poses[b.pose]);
    if(b.tube!==undefined) parts.push('missile tube '+b.tube);
    if(b.contact) parts.push('server contact '+contact(b));
    if(b.armor!==undefined) parts.push('armor damage '+b.armor);
    if(b.structure!==undefined) parts.push('structure damage '+b.structure);
    if(launch&&!r.shot&&!r.arrival) parts.push('missile launch recorded without a captured arrival');
    if(!r.shot&&r.arrival) parts.push('missile arrival recorded without damage details');
  }
  if(differentAnchors(a,b)) parts.push('different reference pilots '+a.anchor+' and '+b.anchor);
  else if(a?.joint&&b?.joint) parts.push('forearm offset '+Math.hypot(...a.joint.map((v,i)=>v-b.joint[i])).toFixed(1)+' cm');
  if(a?.view!==undefined) parts.push('pilot displayed pose '+a.view+' s');
  if(r.shot&&b?.view!==undefined) parts.push('server accepted pose '+b.view+' s');
  if(perspective.value==='both'){
    if(!a) parts.push('pilot sight unrecorded for this input');
    if(!b) parts.push('server result unrecorded for this input');
  }
  status.textContent=parts.join(' · ');
}
play.onclick=()=>{
  if(timer){stop();return;}
  if(+index.value===data.length-1) index.value=0;
  render();
  timer=setInterval(()=>{if(+index.value===data.length-1){stop();return;}index.value=+index.value+1;render();},70);
  play.textContent='Pause';
};
exchange.onchange=()=>{location.hash=exchange.value;};
window.addEventListener('hashchange',selectCapture);
for(const control of [pilot,perspective,filter,timing,pose]) control.onchange=selectSamples;
index.oninput=render;view.onchange=render;selectCapture();
</script></body></html>"""


if __name__ == "__main__":
    main()
