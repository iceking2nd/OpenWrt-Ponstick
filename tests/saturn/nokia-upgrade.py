#!/usr/bin/env python3
"""Exercise the external installer under host BusyBox ash. No real MTD access."""
import hashlib
import lzma
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

image = Path(sys.argv[1]).resolve()
installer = Path("saturn/saturn_upgrade.sh").read_text()
busybox = shutil.which("busybox-static") or shutil.which("busybox")
if not busybox:
    sys.exit("host busybox required")
stockcmd = "run setparts process setbootargs setdtbargs b"
dtb_hash = "afe46fdb950364b44b661ac163a688dd5f367d8ac96fccb34bb00d4ddabaaf08"


def put(name, data):
    p = root / name
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(f"{data}\n")


def invoke(*args, ok=True, path=image):
    r = subprocess.run([busybox, "ash", "upgrade", *args, path], cwd=root,
                       env={"PATH": str(root / "bin")}, capture_output=True,
                       text=True, input="", timeout=60)
    assert (r.returncode == 0) == ok, (r.stdout, r.stderr)
    return r.stdout


def setup(active):
    (root / "bin").mkdir()
    for name in "awk cat cut dd df grep hexdump mktemp rm sha256sum stat tar tr zcat".split():
        (root / "bin" / name).symlink_to(busybox)
    # Only file-backed fake devices. No real system utilities in the test PATH.
    script = installer.replace('[ -c "/dev/mtd$1" ]', '[ -f "/dev/mtd$1" ]')
    for path in ("/tmp/", "/dev/mtd", "/dev/ubi_ctrl", "/sys/", "/proc/", "/etc/"):
        script = script.replace(path, str(root) + path)
    script = script.replace(str(root) + "/dev/mtdblock", "/dev/mtdblock")
    script = script.replace(str(root) + "/dev/mtd1\"", "/dev/mtd1\"").replace(str(root) + "/dev/mtd11\"", "/dev/mtd11\"")
    script = script.replace("df -k /tmp ", "df -k . ")
    mocks = r"""
id() { echo 0; }
sync() { :; }
ubidetach() { echo detach >>events; rm -rf sys/class/ubi/ubi2; }
flash_erase() {
    echo "erase ${1##*/} $2 $3" >>events
    dd if=/dev/zero of="$1" bs=131072 count="$3" conv=notrunc 2>/dev/null
}
nandwrite() {
    [ "$1" = -q ] && [ "$2" = -N ] || exit 2
    echo "write ${3##*/}" >>events
    dd if="$4" of="$3" bs=131072 conv=notrunc 2>/dev/null
    if [ -e corrupt ]; then echo x >"$3"; fi
}
fw_printenv() { cat "env.$2"; }
fw_setenv() {
    echo activation >>events
    n=11
    if [ -e first ]; then n=1; fi
    : >first
    printf '12345bootcmd=%s\000' "$2" >"dev/mtd$n"
    echo "$2" >"env.$1"
}
"""
    (root / "upgrade").write_text(mocks + script)
    (root / "tmp").mkdir()
    put("proc/cmdline", "ubi.mtd=rootfs0 root=/dev/mtdblock12 rootfstype=squashfs")
    put("proc/device-tree/model", "Cortina Access Saturn SFP+")
    put("proc/meminfo", "MemAvailable: 40960 kB")
    put("proc/self/mountinfo", "1 2 31:12 / / ro - squashfs /dev/root ro")
    put("sys/class/ubi/ubi0/mtd_num", active)
    put("sys/class/ubi/ubi0_0/name", "squashfs_ubi")
    put("sys/class/ubi/ubi2/mtd_num", 11-active)
    put("sys/class/ubi/ubi2/volumes_count", 1)
    put("sys/class/ubi/ubi2_0/name", "squashfs_ubi")
    put("sys/class/mtd/mtd12/name", "squashfs_ubi")
    put("etc/fw_env.config", "/dev/mtd1 0x0000 0x20000 0x20000 8\n/dev/mtd11 0x0000 0x20000 0x20000 8")
    put("env.bootcmd", stockcmd)
    put("env.kernel_addr_r", "0x85100000")
    put("env.fdt_addr_r", "0x85000000")
    put("env.bootdelay", 20)
    a = int(active != 4)
    labels = ["ssb", "uboot-env", f"dtb{a}", f"kernel{a}", f"rootfs{a}",
              f"dtb{1-a}", f"kernel{1-a}", f"rootfs{1-a}", "userdata",
              "mfginfo1", "mfginfo2", "uboot-env2"]
    offset = 0
    for i, (name, size) in enumerate(zip(labels, [4, 1, 1, 6, 40, 1, 6, 40, 20, 1, 1, 1])):
        for attr, value in dict(size=size << 20, offset=offset, erasesize=131072,
                                name=name, bad_blocks=0).items():
            put(f"sys/class/mtd/mtd{i}/{attr}", value)
        put(f"dev/mtd{i}", "untouched")
        offset += size << 20


for active, slot in [(4, "B"), (7, "A")]:
    with tempfile.TemporaryDirectory() as d:
        root = Path(d)
        setup(active)
        rid = 11-active
        result = invoke("--dry-run", "--sha256", hashlib.sha256(image.read_bytes()).hexdigest())
        assert f"root=/dev/mtdblock{rid}" in result
        invoke("--yes", "--sha256", "0"*64, ok=False)
        invoke(ok=False)
        for name, value in [(f"sys/class/mtd/mtd{rid}/bad_blocks", 1),
                            ("sys/class/mtd/mtd8/size", 28 << 20),
                            ("sys/class/ubi/ubi0/mtd_num", rid),
                            ("proc/self/mountinfo", "1 2 31:14 / / ro - squashfs /dev/root ro"),
                            ("proc/meminfo", "MemAvailable: 100 kB")]:
            old = (root / name).read_text()
            put(name, value)
            invoke("--yes", ok=False)
            (root / name).write_text(old)
        damaged = bytearray(image.read_bytes())
        damaged[400000] ^= 1
        (root / "bad.bin").write_bytes(damaged)
        invoke("--yes", ok=False, path=root / "bad.bin")
        assert not (root / "events").exists()
        if active == 4:
            put("corrupt", 1)
            invoke("--yes", "--activate", ok=False)
            assert (root / "events").read_text().splitlines()[-1] == "write mtd7"
            assert (root / "env.bootcmd").read_text().strip() == stockcmd
            (root / "corrupt").unlink()
        if active == 7:
            put("env.bootcmd", "unexpected")
            invoke("--yes", "--activate", ok=False)
            assert not (root / "events").exists()
            put("env.bootcmd", stockcmd)
        result = invoke("--yes", "--activate" if active == 7 else "--no-activate")
        assert 'fdt set /chosen bootargs "${bootargs}"' in result
        assert ("0x3500000" if slot == "B" else "0x600000") in result
        events = (root / "events").read_text().splitlines()
        assert events[0] == "detach"
        assert events[-1] == ("activation" if active == 7 else "write mtd6")
        if active == 7:
            bootcmd = (root / "env.bootcmd").read_text()
            assert "root=/dev/mtdblock4" in bootcmd and "0x600000" in bootcmd
            assert "0x500000" in bootcmd and "0x3500000" not in bootcmd
        with tarfile.open(image) as archive:
            for n, member in [(rid-1, "kernel"+slot), (rid, "root")]:
                data = archive.extractfile("sysupgrade-nokia_xs-010s-q/"+member).read()
                assert (root / f"dev/mtd{n}").read_bytes() == data
        fs = "squashfs" if data[:4] == b"hsqs" else "erofs"
        if fs == "erofs":
            assert data[1024:1028] == bytes.fromhex("e2e1f5e0")
            assert data[1036] == 12 and 0 < int.from_bytes(data[1060:1064], "little") * 4096 <= len(data)
        assert "rootfstype=" + fs in result
        kernel = (root / f"dev/mtd{rid-1}").read_bytes()
        raw = lzma.decompress(kernel[64:64+int.from_bytes(kernel[12:16], "big")])
        assert raw.count(f"SATURN_MTDROOT={rid}".encode()) == 1
        assert raw.count(b"SATURN_ROOTFS=" + fs[0].upper().encode()) == 1
        assert hashlib.sha256((root / f"dev/mtd{rid-2}").read_bytes()[:9032]).hexdigest() == dtb_hash
        if active == 7:
            assert events.count("activation") == 2
            assert (root / "dev/mtd1").read_bytes() == (root / "dev/mtd11").read_bytes()
        for i in set(range(12)) - {rid, rid-1, rid-2} - ({1, 11} if active == 7 else set()):
            assert (root / f"dev/mtd{i}").read_text() == "untouched\n"
        assert not list((root / "tmp").iterdir())
        print(f"Stock mtd{active} -> OpenWrt {slot} verified")
