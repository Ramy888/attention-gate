#!/bin/sh
# Codelab VM check (Dec 12): -m re-push, secpolgenerate monitoring line, the socket trap, ability_id.
cd "$HOME/replay"
pw() { echo qnxuser; }
S() { pw | sudo -S -p "" "$@"; }
SEC=$HOME/sec
echo "== date"; date
echo "== uid 40 in passwd?"; grep ':40:' /etc/passwd || echo "no uid 40 entry"
echo "== ability_id as qnxuser, no policy pushed yet"
./ability_id network/jailroot network/privport no/such-ability
echo "== compile: full policy and a copy without network/jailroot, both mutable (-m)"
grep -v 'network/jailroot' attention_gate.pol > ag-nojail.pol
$SEC/secpolcompile -m -o ag-m.bin attention_gate.pol && echo "compiled ag-m.bin"
$SEC/secpolcompile -m -o ag-nojail-m.bin ag-nojail.pol && echo "compiled ag-nojail-m.bin"
echo "== push the no-jailroot policy, then push it again (mutable re-push)"
S secpolpush ag-nojail-m.bin; echo "first push rc=$?"
S secpolpush ag-nojail-m.bin; echo "second push rc=$?"
echo "== start secpolgenerate in monitoring mode as secpolgen_t (codelab step 7 line)"
S on -S ag-nojail-m.bin -T secpolgen_t -u 40 $SEC/secpolgenerate -S ag-nojail-m.bin > sg.out 2>&1 &
sleep 3; pidin -p secpolgenerate 2>/dev/null | tail -n +2 | head -3; cat sg.out
echo "== Bridge as bridge_t WITHOUT network/jailroot"
S on -S ag-nojail-m.bin -T bridge_t -u 1000 ./bridge 5611 > br1.out 2>&1 &
sleep 3; cat br1.out; slay -f bridge 2>/dev/null
echo "== /dev/secpolgenerate/errors"
S cat /dev/secpolgenerate/errors 2>&1 | tail -40
S slay -f secpolgenerate 2>/dev/null; sleep 1
echo "== push the FULL policy over it (mutable)"
S secpolpush ag-m.bin; echo "push full rc=$?"
echo "== Bridge as bridge_t WITH network/jailroot"
S on -S ag-m.bin -T bridge_t -u 1000 ./bridge 5612 > br2.out 2>&1 &
sleep 3; cat br2.out; S slay -f bridge 2>/dev/null
echo "== ability_id as qnxuser, policy pushed"
./ability_id network/jailroot network/privport no/such-ability
echo "== done"; sync
