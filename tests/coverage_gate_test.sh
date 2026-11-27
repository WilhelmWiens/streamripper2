#!/bin/sh
set -eu

check_pass() {
    if ! printf '%s\n' "$1" | awk -f coverage_gate.awk; then
	echo "Coverage gate rejected a passing trace" >&2
	exit 1
    fi
}

check_fail() {
    if printf '%s\n' "$1" | awk -f coverage_gate.awk >/dev/null 2>&1; then
	echo "Coverage gate accepted a failing trace" >&2
	exit 1
    fi
}

check_pass 'LF:1000
LH:950
BRF:1000
BRH:801'
check_fail 'LF:1000
LH:949
BRF:1000
BRH:801'
check_fail 'LF:1000
LH:950
BRF:1000
BRH:800'
check_fail 'LF:0
LH:0
BRF:0
BRH:0'
check_pass 'LF:500
LH:475
BRF:500
BRH:400
LF:500
LH:475
BRF:500
BRH:401'
