# SPDX-License-Identifier: GPL-2.0+
# Execute the local handoff source with shell stand-ins for stock commands.
# Do not source any firmware or environment data.
machtype=$1
active_bank=$2
fault=$3
loadaddr=0x82000000
run() {
    echo "run $*"
    case "$1" in
        switchbankA|switchbankB)
            bootcore_vol=bootcore$active_bank
            kernel_vol=kernel$active_bank
            rootfs_vol=rootfs$active_bank
            if test "$fault" = mixed; then rootfs_vol=rootfsX; fi
            test "$fault" != bank ;;
        flashargs) test "$fault" != args ;;
        *) return 1 ;;
    esac
}
ubi() {
    echo "ubi $*"
    case "$2" in
        system_sw) test "$fault" != attach ;;
        0xA0400000) test "$fault" != bootcore ;;
        0x82000000) test "$fault" != kernel ;;
        *) return 1 ;;
    esac
}
secboot() {
    echo "secboot $*"
    test "$fault" != loader
}
bootm() {
    echo "bootm $*"
    if test "$fault" != bootm; then exit 0; fi
    return 1
}
. ./handoff.cmd
