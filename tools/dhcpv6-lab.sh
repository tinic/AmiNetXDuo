#!/usr/bin/env bash
# shellcheck disable=SC2034 # PEER_NIC and capture belong to the sourcing harness.
# Source after parsing -P. "isolated" re-execs only this test on a Linux
# veth pair. No physical NIC, forwarding, SSH peer or host DHCP service.
# SPDX-License-Identifier: MIT
if [ "$PEER" = isolated ]; then
    if [ "${ANXD_PRIVATE_LINK:-}" != ready ]; then
        exec unshare --user --map-root-user --net --ipc --mount --pid --fork --kill-child --mount-proc \
            bash -eu -c '
                mount -t sysfs sysfs /sys
                ip link set lo up
                ip link add anxbr type bridge
                ip tuntap add dev anxguest mode tap
                ip link add anxport type veth peer name anxpeer
                ip link set anxguest master anxbr
                ip link set anxport master anxbr
                ip link set anxbr up
                ip link set anxport up
                ip link set anxguest up
                ip link set anxpeer up
                ip -6 addr add fd00:aa5:1::1/64 dev anxpeer nodad
                export ANXD_PRIVATE_LINK=ready
                exec "$@"
            ' lab "$0" "$@"
    fi
    # Never advertise on a pre-existing network, even on a bad invocation.
    [ "$$" = 1 ] && [ "$(ip -o link show | wc -l)" -eq 5 ] &&
        ip link show anxpeer | grep -q 'anxpeer@anxport:' ||
        { echo "result=badinvocation reason=not_private"; exit 2; }
    BACKEND=anxguest
    PEER_NIC=anxpeer
    export AMINETXDUO_AMIBERRY_BACKEND="$BACKEND"
    # uid 0 here maps to the invoking user. No tcpdump account is mapped.
    capture=(tcpdump -Z root)
    sleep 2
else
    capture=(tcpdump)
fi
