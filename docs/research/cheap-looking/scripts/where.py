#!/usr/bin/env python3
"""Where a slow check spends its time: stops the app N times with gdb during one proof.make and counts what it was doing.

    INFINITE_BIN=build-linux/Infinite xvfb-run -a python3 docs/research/cheap-looking/scripts/where.py <patch> 20   (from the repo root)
"""
import sys,time,subprocess,collections,re,threading
sys.path.insert(0,'docs/research/proof-of-done/scripts')
from session import Session
p=sys.argv[1]; n=int(sys.argv[2]); a=Session(); t=open(p).read()
a.call('load_patch_text',text=t)
def go():
    b=time.time()
    try: a.call('proof.make',before=t,after=t,targets=[],goal=[],seconds=2.0); print('done',time.time()-b,flush=True)
    except Exception as e: print('ended',time.time()-b,str(e)[:80])
th=threading.Thread(target=go,daemon=True); th.start(); time.sleep(4)
c=collections.Counter()
for i in range(n):
    if not th.is_alive(): break
    o=subprocess.run(['gdb','-p',str(a.proc.pid),'-batch','-ex','bt 45'],capture_output=True,text=True).stdout
    fr=re.findall(r'^#\d+\s+(?:0x\w+ in )?([\w:~]+)',o,re.M)
    c[' < '.join([f for f in fr if re.search(r'Node|Probe|Shadow|Draw|Present|Swap|Ui|Imgui|Trace|OfflineRun|LookAt',f)][:4]) or 'other']+=1; time.sleep(1.5)
for k,v in c.most_common(): print(v,k)
a.proc.kill()
