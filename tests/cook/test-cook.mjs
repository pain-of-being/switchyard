import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import assert from 'node:assert/strict';
const root=process.cwd();
const sandbox=path.join(root,"work/Cook tests O'Brien 雪");
const bin=path.join(sandbox,'stubs');
fs.mkdirSync(bin,{recursive:true});
const bash='C:/Program Files/Git/bin/bash.exe';
const unix=p=>p.replace(/\\/g,'/').replace(/^([A-Za-z]):/,(_,d)=>'/'+d.toLowerCase());
const launcher=unix(path.join(root,'tools/cook/codex-claude-collab-wsl.sh'));
for (const name of ['codex','claude']) fs.writeFileSync(path.join(bin,name),'#!/usr/bin/env bash\nprintf "unexpected provider launch\\n" >> "$COOK_TEST_LOG"\nexit 99\n');
fs.writeFileSync(path.join(bin,'agy'),`#!/usr/bin/env bash
printf 'agy %s\\n' "$*" >> "$COOK_TEST_LOG"
if [[ $1 == models ]]; then
  [[ \${COOK_TEST_MODEL_FAIL:-0} == 0 ]] || exit 7
  printf '%b' "\${COOK_TEST_MODELS:-}"
  exit 0
fi
exit 99
`);
fs.writeFileSync(path.join(bin,'tmux'),`#!/usr/bin/env bash
printf 'tmux %s\\n' "$*" >> "$COOK_TEST_LOG"
[[ $1 == has-session ]] && exit "\${COOK_TEST_DUPLICATE:-1}"
exit 90
`);
const log=path.join(sandbox,'calls.txt');
const baseEnv={...process.env,PATH:`${unix(bin)}:/usr/bin:/bin`,CODEX_BIN:unix(path.join(bin,'codex')),CLAUDE_BIN:unix(path.join(bin,'claude')),GEMINI_BIN:unix(path.join(bin,'agy')),COOK_TEST_LOG:unix(log),GEMINI_MODEL:'',DISPLAY:'',WAYLAND_DISPLAY:''};
const results=[];
function run(name,args,expectExit,check,extra={}) {
  fs.writeFileSync(log,'');
  const res=spawnSync(bash,['--noprofile','--norc',launcher,...args],{cwd:sandbox,env:{...baseEnv,...extra},encoding:'utf8',timeout:10000});
  const out=res.stdout+res.stderr;
  assert.equal(res.status,expectExit,`${name}: ${out}`);
  check?.(out,fs.readFileSync(log,'utf8'));
  results.push({name,passed:true});
}
run('help without dependencies',['--help'],0,(o,l)=>{assert.match(o,/Usage:/);assert.equal(l,'');},{PATH:'/usr/bin:/bin',CODEX_BIN:'/missing',CLAUDE_BIN:'/missing',GEMINI_BIN:'/missing'});
run('default dry-run no subprocesses',['--dry-run'],0,(o,l)=>{assert.match(o,/--dangerously-bypass-approvals-and-sandbox/);assert.match(o,/O'Brien 雪/);assert.equal(l,'');});
run('three-agent default',['-all','--dry-run'],0,(o,l)=>{assert.match(o,/gemini-3\.8-flash-high/);assert.equal(l,'');});
run('with-gemini default',['--with-gemini','--dry-run'],0,(o,l)=>{assert.match(o,/gemini-4-argon-high/);assert.equal(l,'');});
run('environment model override',['-all','--dry-run'],0,o=>assert.match(o,/model-env/),{GEMINI_MODEL:'model-env'});
run('explicit model overrides environment',['--gemini-model','model-cli','--dry-run'],0,o=>{assert.match(o,/model-cli/);assert.doesNotMatch(o,/model-env/);},{GEMINI_MODEL:'model-env'});
run('current thread needs no Codex binary',['--current-thread','--headless','--dry-run'],0,(o,l)=>{assert.match(o,/not started/);assert.equal(l,'');},{CODEX_BIN:'/missing'});
for(const [name,args] of [['unknown',['--wat']],['headless standalone',['--headless']],['all current-thread',['-all','--current-thread']],['missing model',['--gemini-model']],['model flag as value',['--gemini-model','--detach']],['missing name',['--name']],['name flag as value',['--name','--detach']],['colon name',['-n','a:b']],['terminal separator name',['-n','a;b']]]) run(name,args,1);
run('missing collaborator',['--dry-run'],1,o=>assert.match(o,/claude was not found/),{CLAUDE_BIN:'/missing'});
run('model enumeration error before creation',['--with-gemini','--detach'],1,(o,l)=>{assert.match(o,/could not verify/);assert.doesNotMatch(l,/new-session/);},{COOK_TEST_MODEL_FAIL:'1'});
run('unavailable exact model before creation',['--gemini-model','model-a','--detach'],1,(o,l)=>{assert.match(o,/not available/);assert.doesNotMatch(l,/new-session/);},{COOK_TEST_MODELS:'model-ab\\n'});
run('CRLF exact model accepted before mocked transport stops',['--gemini-model','model-a','--detach'],90,(o,l)=>{assert.doesNotMatch(o,/not available/);assert.match(l,/new-session/);},{COOK_TEST_MODELS:'model-a\\r\\n'});
run('duplicate session abort',['--detach','-n','existing'],1,(o,l)=>{assert.match(o,/already exists/);assert.doesNotMatch(l,/new-session/);},{COOK_TEST_DUPLICATE:'0'});
for(const file of ['setup-ubuntu.sh','codex-claude-collab-wsl.sh','cook','cook-doctor','shell.bash']) {
  const res=spawnSync(bash,['-n',unix(path.join(root,'tools/cook',file))],{encoding:'utf8'});
  assert.equal(res.status,0,res.stderr);results.push({name:`Bash syntax: ${file}`,passed:true});
}
fs.writeFileSync(path.join(root,'work/validation-bash.json'),JSON.stringify({testedAt:new Date().toISOString(),environment:'Git Bash on Windows; stub CLIs; no WSL or live providers',results,liveTransport:'Not covered by this stub suite; use the live transport check.'},null,2));
console.log(`${results.length} launcher/syntax checks passed. This stub suite does not test live provider authentication.`);
