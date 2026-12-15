set -e; cd ~/sbtest/trace; L=$1; T=$2; (sudo -n python3 nmxcollect.py $((T+4)) /tmp/ab_$L.bin >/dev/null &); sleep 1; ./cvdl $T >/dev/null; sleep 4; echo "== $L"; python3 ab.py /tmp/ab_$L.bin
