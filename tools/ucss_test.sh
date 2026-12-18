#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 John Crispin <john@phrozen.org>
#
# Run a ucss image on the CSS of a phone, decode its log and crash block,
# then start the stock css-loader again. Nothing is written to flash.
#
# usage: ucss_test.sh <host> <ucss-loader> [seconds]

set -e

host=$1
image=$2
wait=${3:-1}
tools=$(dirname "$0")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

[ -n "$host" ] && [ -f "$image" ] || {
	echo "usage: $0 <host> <ucss-loader> [seconds]" >&2
	exit 1
}

scp -O -q "$image" "root@$host:/tmp/ucss-test"

ssh "root@$host" "wait=$wait" sh -s > "$tmp/ahbram.hex" <<'EOF'
R=/sys/class/remoteproc/remoteproc0
P=/sys/module/firmware_class/parameters/path

ram_read() {
	a=$1
	e=$(($1 + $2))
	while [ $a -lt $e ]; do
		devmem $a 32
		a=$((a + 4))
	done
}

kill $(pidof uvoiced) 2>/dev/null
echo stop > $R/state 2>/dev/null || true
echo -n /tmp > $P
echo ucss-test > $R/firmware
echo start > $R/state
sleep $wait
echo "ucss: remoteproc $(cat $R/state)" >&2

ram_read $((0x08200000)) $((0x800))
ram_read $((0x08204000)) $((0x60))

echo stop > $R/state
echo -n "" > $P
echo css-loader > $R/firmware
echo start > $R/state
sleep 3
echo "stock: remoteproc $(cat $R/state), $(cat $R/firmware)" >&2
rm -f /tmp/ucss-test
EOF

python3 -I "$tools/ucss_hex2bin.py" "$tmp/ahbram.hex" "$tmp/ahbram.bin"
python3 -I "$tools/ucss_dump.py" "$tmp/ahbram.bin"
