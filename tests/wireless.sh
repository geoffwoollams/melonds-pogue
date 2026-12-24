#!/bin/bash
# One host and some clients in a network of their own, with delay and loss.
# usage: tests/wireless.sh PROGRAM CLIENTS SECONDS [NETEM...], such as: delay 5ms loss 1%   (the delay is one way)
if [ "$1" != --inside ]; then exec unshare -rn "$0" --inside "$@"; fi
shift; program=$1 clients=$2 seconds=$3; shift 3
ip link set lo up
[ $# = 0 ] || tc qdisc add dev lo root netem limit 100000 "$@" || exit 1
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
for ((i = 1; i <= clients; i++)); do
    mkdir "$work/$i"; "$program" client "$work/$i" $((seconds + 6)) "$clients" "$i" > "$work/$i.txt" 2> "$work/$i.log" &
done
mkdir "$work/0"; "$program" host "$work/0" "$seconds" "$clients" 2> "$work/0.log"
wait
cat "$work"/[1-9]*.txt | grep client
grep -h "^wireless: .*back" "$work/0.log" "$work/1.log"; grep -h "runtime error\|Sanitizer" "$work"/*.log
