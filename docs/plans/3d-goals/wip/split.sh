T=/private/tmp/claude-501/s/660156740251/scratchpad
base(){ grep -v why.slow $T/e_0.0.jsonl | grep -v picture.get | sed 's/"key": "engine", "value": 1/"key": "engine", "value": 2/'; printf '\n["set", {"node": "f", "key": "count", "value": 1600}]\n["set", {"node": "f", "key": "detail", "value": %s}]\n' "$1"; }
one(){ # name detail extra-lines env
 { base $2; printf "$3"; printf '["why.slow", {"frames": 4}]\n'; } > $T/sp.jsonl
 env $4 INFINITE_ENGINE_PROF=1 CUT=60 timeout 200 python3 $T/look2.py < $T/sp.jsonl >$T/sp.out 2>&1
 grep -E "^set [^0]" $T/sp.out | head -2
 echo "$1 $(grep 'live frame=2[0-4]' /tmp/claude-501/serve.err | sed 's/.*gpu=//' | sort -n | awk '{a[NR]=$1} END{print a[int((NR+1)/2)], "best", a[1]}')"; }
one base 0.35 "" A=1
one noshadow 0.35 '["set", {"node": "r2l", "key": "castShadow", "value": 0}]\n' A=1
one half 0.35 '["set", {"node": "r2", "key": "width", "value": 512}]\n["set", {"node": "r2", "key": "height", "value": 512}]\n' A=1
one notrees 0.35 '["set", {"node": "f", "key": "count", "value": 1}]\n' A=1
one fullshadow 0.35 "" INFINITE_ENGINE_HALFSHADOW=0
