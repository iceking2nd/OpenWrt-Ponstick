if test "${machtype}" = "PRX126_SFP_PON" && test "${loadaddr}" = "0x82000000"; then
    if test "${active_bank}" = A || test "${active_bank}" = B; then
        if run switchbank${active_bank}; then
            if test "${bootcore_vol}" = "bootcore${active_bank}" && test "${kernel_vol}" = "kernel${active_bank}" && test "${rootfs_vol}" = "rootfs${active_bank}"; then
                if ubi part system_sw && ubi read 0xA0400000 ${bootcore_vol}; then
                    if secboot load_os 0x88000000 0xA0400000 0x800000; then
                        if ubi read ${loadaddr} ${kernel_vol} && run flashargs addip addmisc; then
                            bootm ${loadaddr}
                        fi
                    fi
                fi
            fi
        fi
    fi
fi
echo PRX126 SFP handoff stopped
test 0 = 1
