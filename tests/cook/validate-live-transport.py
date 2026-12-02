import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import uuid

nonce = uuid.uuid4().hex[:10]
linux_root = Path.home() / '.cache' / 'cook-validation' / nonce
native_root = (Path(__file__).resolve().parents[2] / 'work') / ("WSL transport O'Brien 雪 " + nonce)
launcher = Path(__file__).resolve().parents[2] / 'tools/cook/codex-claude-collab-wsl.sh'
results = []
sessions = []

stub = r'''#!/usr/bin/python3
import base64, hashlib, json, os, sys, termios, tty
from pathlib import Path
role=Path(sys.argv[0]).name
root=Path(__file__).parent/'logs'
(root/(role+'.startup.json')).write_text(json.dumps({'argv':sys.argv[1:],'cwd':os.getcwd(),'pid':os.getpid()}))
tty.setraw(sys.stdin.fileno())
os.write(1, ('STUB_READY_@@NONCE@@'+'\r\n').encode())
buf=bytearray()
while True:
    b=os.read(0,1)
    if not b or b==b'\x04': break
    if b==b'\r':
        data=bytes(buf)
        with (root/(role+'.input.jsonl')).open('a') as f: f.write(json.dumps({'base64':base64.b64encode(data).decode()})+'\n')
        marker='SUBMITTED_'+hashlib.sha256(data).hexdigest()
        os.write(1, (marker+'\r\n').encode())
        buf.clear()
    else: buf.extend(b)
'''
# The source is raw so replace the doubled escapes used for the nested script.
stub = stub.replace('\\\\', '\\')

def run(args, **kwargs):
    return subprocess.run(args, text=True, capture_output=True, check=True, **kwargs)

def wait_for(test, label, seconds=15):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        found=test()
        if found: return found
        time.sleep(.1)
    raise AssertionError(label)

def tmux(*args):
    if args[0]=='capture-pane': args=(args[0],'-J',*args[1:])
    return run(['tmux',*args]).stdout

try:
    for root, current in [(linux_root,False),(native_root,True)]:
        root.mkdir(parents=True)
        logs=root/'logs'; logs.mkdir()
        for role in ['codex-stub','claude-stub']:
            p=root/role; p.write_text(stub.replace('@@NONCE@@',nonce)); p.chmod(0o755)
        env=os.environ | {'CODEX_BIN':str(root/'codex-stub'),'CLAUDE_BIN':str(root/'claude-stub'),
                          'COOK_TEST_LOG_ROOT':str(logs),'COOK_TEST_NONCE':nonce}
        name='cook-test-'+nonce+('-native' if current else '-linux')
        args=['bash',str(launcher),'-n',name]
        args+=['--current-thread','--headless'] if current else ['--detach']
        run(args,cwd=root,env=env)
        sessions.append(name)
        expected=1 if current else 2
        panes=tmux('list-panes','-t',name,'-F','#{pane_id} #{pane_title}').splitlines()
        assert len(panes)==expected,panes
        pane=next(p.split(' ',1)[0] for p in panes if 'Claude' in p)
        wait_for(lambda:(logs/'claude-stub.startup.json').exists(),'stub launch')
        startup=json.loads((logs/'claude-stub.startup.json').read_text())
        assert startup['cwd']==str(root.resolve()),startup
        assert str(root.resolve()) in startup['argv'][-1]
        if current: assert not (logs/'codex-stub.startup.json').exists()
        else: wait_for(lambda:(logs/'codex-stub.startup.json').exists(),'Codex stub launch')
        wait_for(lambda:'STUB_READY_'+nonce in tmux('capture-pane','-p','-t',pane,'-S','-200'),'new stub readiness')
        message='Quotes " apostrophe \' Unicode 雪 JSON {"a":"b&c"}\n$HOME %PATH% ! ` & | ; '+('long-text-'*1300)
        tmux('send-keys','-t',pane,'-l','--',message)
        assert not (logs/'claude-stub.input.jsonl').exists(),'literal input submitted early'
        tmux('send-keys','-t',pane,'Enter')
        wait_for(lambda:(logs/'claude-stub.input.jsonl').exists(),'submission')
        received=json.loads((logs/'claude-stub.input.jsonl').read_text().splitlines()[0])
        assert base64.b64decode(received['base64'])==message.encode(),'literal bytes differ'
        digest=hashlib.sha256(message.encode()).hexdigest()
        wait_for(lambda:'SUBMITTED_'+digest in tmux('capture-pane','-p','-t',pane,'-S','-200'),'captured reply')
        tmux('resize-window','-t',name,'-x','140','-y','35')
        assert 'SUBMITTED_'+digest in tmux('capture-pane','-p','-t',pane,'-S','-200')
        results.append({'workspace':str(root),'mode':'current-thread/headless' if current else 'fresh/detach',
                        'startupArgv':True,'sharedWorkingDirectory':True,'literalBytes':len(message.encode()),
                        'separateSubmit':True,'capturedReply':True,'resizePreservesReply':True,
                        'noDuplicateCodex':current})
    # Distinct UUID-based sessions are alive simultaneously and use distinct panes.
    assert tmux('list-panes','-t',sessions[0],'-F','#{pane_id}') != tmux('list-panes','-t',sessions[1],'-F','#{pane_id}')
    report={'passed':True,'backend':'real Ubuntu WSL2 tmux 3.4 with raw-terminal stub agents',
            'results':results,'simultaneousSessionIsolation':True,
            'providerReadiness':'Not established by stubs; requires authenticated model replies.'}
    Path(sys.argv[1]).write_text(json.dumps(report,indent=2))
    print(json.dumps(report,indent=2))
finally:
    for name in sessions: subprocess.run(['tmux','kill-session','-t',name],capture_output=True)
