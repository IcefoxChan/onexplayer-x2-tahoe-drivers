#!/bin/bash
# fps.sh <secs> <tag> -- poll the panel frame counter every ~5 ms; report bursts (gap>=60ms ends a burst) with frames and fps
perl -MTime::HiRes=time,sleep -e '$e=time+$ARGV[0]; while(time<$e){$v=`sysctl -n debug.nmxfb_panel_ordered`; chomp $v; printf "%.4f %d\n",time,$v; sleep 0.004}' $1 > /tmp/fps-$2.txt &
P=$!; F=/tmp/fps-$2.txt; sleep 0.2; shift 2; "$@"; wait $P
perl -e 'my($pt,$pv,$bs,$bf,$lt,@b); while(<>){($t,$v)=split; if(defined $pv && $v>$pv){ if(!defined $bs || $t-$lt>0.06){ push @b,[$bs,$lt,$bf] if defined $bs; $bs=$pt; $bf=0;} $bf+=$v-$pv; $lt=$t;} ($pt,$pv)=($t,$v);} push @b,[$bs,$lt,$bf] if defined $bs; for(@b){ my $d=$_->[1]-$_->[0]; next if $_->[2]<6; printf "burst %.3fs frames %d fps %.1f\n",$d,$_->[2],$_->[2]/$d;}' $F 2>/dev/null
