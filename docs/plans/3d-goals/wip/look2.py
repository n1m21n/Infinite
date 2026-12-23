# JSON lines on stdin; {"save":"x.png"} in params (stripped) writes a returned picture there
import subprocess,json,sys,os,base64,re,time
B='build-bench/Infinite.app/Contents/MacOS/Infinite'; S=os.path.dirname(os.path.abspath(__file__))
p=subprocess.Popen([B,"--cli","serve"],stdout=subprocess.PIPE,stderr=open('/tmp/claude-501/serve.err','w'),text=True)
l=""
while not l.startswith('{"') and p.poll() is None: l=p.stdout.readline()
env=dict(os.environ,INFINITE_SESSION=str(json.loads(l)["session"]))
try:
  for a in sys.stdin:
    if not a.strip(): continue
    a=json.loads(a); save=a[1].pop("save",None); t=time.time()
    try: r=subprocess.run([B,"--cli","call",a[0],json.dumps(a[1])],env=env,capture_output=True,text=True,timeout=150)
    except subprocess.TimeoutExpired: print(a[0],"TIMEOUT"); continue
    o=r.stdout+r.stderr
    m=re.search(r'"png"\s*:\s*"([^"]+)"',o)
    if m and save: open(S+"/"+save,"wb").write(base64.b64decode(m[1]))
    if m: o=o.replace(m[1],"<png>")
    print(a[0],r.returncode,"%.1fs"%(time.time()-t),re.sub(r"\s+"," ",o)[:int(os.environ.get("CUT","500"))],flush=True)
finally:
  subprocess.run([B,"--cli","call","quit"],env=env,capture_output=True,timeout=30)
  try: print("exit",p.wait(20))
  except Exception: p.kill()
