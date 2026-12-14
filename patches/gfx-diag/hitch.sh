#!/bin/bash
# hitch.sh <tag> [sample] -- Finder fullscreen enter+exit: Dock invert-step gaps (first-frame hitch), panel frame gaps and fps bursts
T=$1; OUT=~/sbtest/prof/hitch; mkdir -p $OUT
osascript -e 'tell application "Finder" to make new Finder window to (POSIX file "/Users/chen/sbtest")' -e 'tell application "Finder" to activate' >/dev/null 2>&1; sleep 2
if [ "$2" = sample ]; then for p in WindowServer Dock Finder; do sudo -n sample $(pgrep -x $p) 3 1 -mayDie -file $OUT/$T-$p.sample >/dev/null 2>&1 & done; sleep 0.3; fi
front(){ osascript -e "tell application \"System Events\" to get name of first process whose frontmost is true" 2>/dev/null; }
S=$(date "+%Y-%m-%d %H:%M:%S")
[ "$(front)" = Finder ] || { echo "ABORT: frontmost is $(front), not Finder"; osascript -e "tell application \"Finder\" to close Finder window \"sbtest\"" >/dev/null 2>&1; exit 1; }
~/sbtest/fps.sh 2.5 $T-in osascript -e 'tell application "System Events" to keystroke "f" using {control down, command down}' | sed 's/^/enter /'
[ "$(front)" = Finder ] || { echo "ABORT: frontmost is $(front), not Finder"; osascript -e "tell application \"Finder\" to close Finder window \"sbtest\"" >/dev/null 2>&1; exit 1; }
~/sbtest/fps.sh 2.5 $T-out osascript -e 'tell application "System Events" to keystroke "f" using {control down, command down}' | sed 's/^/exit  /'
wait
sleep 1.5; osascript -e 'tell application "Finder" to close Finder window "sbtest"' >/dev/null 2>&1
LC_ALL=C log show --start "$S" --style compact --predicate '(process == "Dock" AND eventMessage CONTAINS "invert=") OR (process == "kernel" AND eventMessage CONTAINS "panel frame of surface") OR eventMessage CONTAINS "NVMTL: slow:"' 2>/dev/null | grep -E 'invert=|panel frame|slow:' | awk '!seen[$0]++' > $OUT/$T-log.txt
for d in in out; do perl -e 'while(<STDIN>){($t,$v)=split; if(defined $pv && $v!=$pv){ if($lt && $t-$lt>0.05){ @l=localtime($lt); printf "  panel gap %.0f ms after %02d:%02d:%06.3f\n",1000*($t-$lt),$l[2],$l[1],$l[0]+$lt-int($lt);} $lt=$t;} $pv=$v;}' < /tmp/fps-$T-$d.txt; done
grep 'panel frame' $OUT/$T-log.txt | sed -E 's/^[0-9-]+ ([0-9:.]+).*surface (0x[0-9a-f]+) published after ([0-9]+) ms.*/  gpu-slow \1 \2 \3 ms/'
grep invert= $OUT/$T-log.txt | perl -e 'my @r; while(<>){ if(/(\d\d):(\d\d):(\d\d\.\d+).*invert=([\d.]+)/){ push @r,[$1*3600+$2*60+$3,$4,"$1:$2:$3"]; } }
  my @seg; my $cur; for my $i (0..$#r){ if(!$cur || $r[$i][0]-$r[$i-1][0]>1.0){ $cur=[]; push @seg,$cur;} push @$cur,$r[$i]; }
  for my $s (@seg){ next if @$s<4; my ($a,$b)=($s->[0][1],$s->[-1][1]); my ($mx,$at)=(0,"");
    for my $i (1..$#$s){ my $g=$s->[$i][0]-$s->[$i-1][0]; if($g>$mx){$mx=$g;$at=$s->[$i-1][2]." ".$s->[$i-1][1]."->".$s->[$i][1];} }
    printf "dock %.1f->%.1f: dur %.0f ms, max gap %.0f ms (at %s), %d steps\n",$a,$b,1000*($s->[-1][0]-$s->[0][0]),1000*$mx,$at,scalar @$s; }'
grep 'slow:' $OUT/$T-log.txt | perl -ne 'print "  nvmtl $1 $2 $3\n" if /^\S+ (\S+) \S+ ([^\[]+)\[.*slow: (.*)$/'
