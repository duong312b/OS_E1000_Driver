# TAP Setup

## 1. Create TAP interface

    sudo ip tuntap add dev tap0 mode tap user $USER
    sudo ip addr add 192.168.100.1/24 dev tap0
    sudo ip link set tap0 up

## 2. Run xv6 with TAP

    make qemu NET=tap CPUS=1

## 3. Run host network tests

    make -C tests/host tap-check

## 4. Check TAP interface

    ip addr show tap0
