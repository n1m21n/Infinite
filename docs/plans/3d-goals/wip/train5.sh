while pgrep -f train4.sh >/dev/null; do sleep 20; done
S=/private/tmp/claude-501/s/660156740251/scratchpad/tune5
go(){ $S search /tmp/claude-501/$1.txt --from /tmp/claude-501/$2.txt --goal walk --hard 0.5 --rounds 90 --many 20 --step 0.04 --threads 3 --speed $3 --lean $4 > /tmp/claude-501/$1.log 2>&1; }
$S search /tmp/claude-501/a125.txt --from /tmp/claude-501/w3.txt --goal walk --hard 0.5 --rounds 200 --many 24 --step 0.04 --threads 3 > /tmp/claude-501/a125.log 2>&1
go a100 a125 1.0 -99
go a080 a100 0.8 -99
go a060 a080 0.6 -99
go a145 a125 1.45 -99
go a165 a145 1.65 -99
go aslump a100 0.9 9
go aproud a125 1.3 -2
echo done
