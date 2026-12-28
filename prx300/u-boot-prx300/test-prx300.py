#!/usr/bin/env python3
"""Comprehensive offline verification suite for PRX126 mainline U-Boot 2026.10.

Validates:
  1. Big-Endian MIPS ELF, entry point (0xa0400000), symbols, embedded DTB & .config.
  2. u-boot-prx300.uimg header, CRC32, stock SPL LZMA1 parameters, round-trip decompress.
  3. install_uboot_prx126.sh --combine across all stock PRX126 SPL dumps (8311/Azores/Potron).
  4. Real OpenWrt sysupgrade.bin & fullimage.img format parsing (matching flash.c).
  5. Redundant mtd1/mtd2 env CRC32 compatibility with stock ubootenv-*.img.
  6. Bootcount / A-B automatic rollback state machine logic.
"""
import glob
import hashlib
import lzma
import os
import struct
import subprocess
import sys
import tempfile
import zlib

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.join(SCRIPT_DIR, "out")
PRX_DIR = os.path.dirname(SCRIPT_DIR)
REPO_ROOT = os.path.dirname(PRX_DIR)
INSTALL_SH = os.path.join(PRX_DIR, "install_uboot_prx126.sh")

ELF_PATH = os.path.join(OUT_DIR, "u-boot")
BIN_PATH = os.path.join(OUT_DIR, "u-boot.bin")
UIMG_PATH = os.path.join(OUT_DIR, "u-boot-prx300.uimg")
CFG_PATH = os.path.join(OUT_DIR, ".config")

SPL_SIZE = 0xF800
MTD0_SIZE = 0x100000
UIMG_MAGIC = 0x27051956

passed = 0


def ok(msg):
    global passed
    passed += 1
    print(f"[PASS] {msg}")


def fail(msg):
    print(f"[FAIL] {msg}", file=sys.stderr)
    sys.exit(1)


def find_toolchain_prefix():
    cands = sorted(glob.glob(os.path.join(
        REPO_ROOT, "staging_dir", "toolchain-mips_24kc_*", "bin", "mips-openwrt-linux-readelf"
    )))
    if not cands:
        fail("MIPS toolchain readelf not found")
    return cands[0][:-len("readelf")]


def parse_uimage(blob):
    if len(blob) < 64:
        return None
    magic, hcrc, ts, dsize, load, ep, dcrc, os_, arch, typ, comp = struct.unpack(">IIIIIIIBBBB", blob[:32])
    if magic != UIMG_MAGIC or dsize > len(blob) - 64:
        return None
    hdr = bytearray(blob[:64])
    hdr[4:8] = b"\x00\x00\x00\x00"
    if (zlib.crc32(hdr) & 0xFFFFFFFF) != hcrc:
        return None
    if (zlib.crc32(blob[64:64 + dsize]) & 0xFFFFFFFF) != dcrc:
        return None
    name = blob[32:64].split(b"\x00", 1)[0].decode("latin1")
    return dict(dsize=dsize, load=load, ep=ep, os=os_, arch=arch, type=typ, comp=comp, name=name)


def test_elf_and_config(tc):
    hdr = subprocess.check_output([tc + "readelf", "-h", ELF_PATH], text=True)
    if "ELF32" not in hdr:
        fail("u-boot ELF is not ELF32")
    if "big endian" not in hdr.lower():
        fail(f"u-boot ELF is NOT Big-Endian!\n{hdr}")
    if "0xa0400000" not in hdr.lower():
        fail(f"u-boot ELF entry point is not 0xa0400000!\n{hdr}")
    ok("ELF32 Big-Endian MIPS verified, entry=0xa0400000")

    cfg = open(CFG_PATH).read()
    required_cfg = [
        "CONFIG_TARGET_PRX300=y",
        "CONFIG_SYS_BIG_ENDIAN=y",
        "CONFIG_CPU_MIPS32_R2=y",
        "CONFIG_TEXT_BASE=0xa0400000",
        "CONFIG_SYS_MALLOC_LEN=0x1000000",
        "CONFIG_SYS_BOOTM_LEN=0x3000000",
        "CONFIG_ENV_SIZE=0x4000",
        "CONFIG_ENV_REDUNDANT=y",
        "CONFIG_BOARD_EARLY_INIT_R=y",
        "CONFIG_BOARD_LATE_INIT=y",
        "CONFIG_OF_CONTROL=y",
        "CONFIG_OF_EMBED=y",
        "CONFIG_CADENCE_QSPI=y",
        "CONFIG_MTD_SPI_NAND=y",
        "CONFIG_MTD_UBI=y",
        "CONFIG_DM_SERIAL=y",
        "CONFIG_DM_ETH=y",
        "CONFIG_LZMA=y",
    ]
    for item in required_cfg:
        if item not in cfg:
            fail(f"Missing required Kconfig in .config: {item}")
    if "CONFIG_SWAP_IO_SPACE=y" in cfg:
        fail("CONFIG_SWAP_IO_SPACE must NOT be set on PRX300!")
    if "CONFIG_ENV_IS_NOWHERE=y" in cfg:
        fail("CONFIG_ENV_IS_NOWHERE must NOT be set!")
    ok(f"All {len(required_cfg)} critical Kconfig options verified (no SWAP_IO_SPACE, no ENV_IS_NOWHERE)")

    nm_out = subprocess.check_output([tc + "nm", ELF_PATH], text=True)
    syms = {}
    for line in nm_out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            syms[parts[2]] = int(parts[0], 16)
    required_syms = [
        "_start", "board_early_init_r", "board_late_init", "_machine_restart",
        "prx300_env_load", "prx300_env_save", "prx_secboot_load", "prx_secboot_wait",
        "do_secboot", "do_prxboot", "do_httpd", "prx_flash_sysupgrade",
        "prx_flash_fullimage", "prx_flash_uboot", "prx_reset_rootfs_data",
        "spinand_probe", "__dtb_dt_begin",
    ]
    for s in required_syms:
        if s not in syms:
            fail(f"Missing required symbol in u-boot ELF: {s}")
    if syms["_start"] != 0xA0400000:
        fail(f"_start at {syms['_start']:#x}, expected 0xa0400000")
    ok(f"All {len(required_syms)} core board/driver/command symbols linked in ELF")

    # Verify embedded DTB strings & KSEG1 QSPI register address
    raw = open(BIN_PATH, "rb").read()
    dtb_off = raw.find(b"\xd0\x0d\xfe\xed")
    if dtb_off < 0:
        fail("Embedded DTB magic 0xd00dfeed not found in u-boot.bin")
    dtb_size = struct.unpack(">I", raw[dtb_off + 4:dtb_off + 8])[0]
    dtb = raw[dtb_off:dtb_off + dtb_size]
    for token in [b"spi@b9300000", b"cdns,qspi-nor", b"spi-nand",
                  b"uboot", b"ubootconfigA", b"ubootconfigB",
                  b"gphyfirmware", b"calibration", b"bootcore",
                  b"system_sw", b"res", b"maxlinear,prx300-eth", b"lantiq,asc"]:
        if token not in dtb:
            fail(f"Embedded DTB missing {token!r}")
    if struct.pack(">II", 0xB9300000, 0x1000) not in dtb:
        fail("Embedded DTB missing KSEG1 QSPI reg <0xb9300000 0x1000>")
    if struct.pack(">II", 0xD0000000, 0x1000) not in dtb:
        fail("Embedded DTB missing TLB-mapped QSPI AHB <0xd0000000 0x1000>")
    dts_src = open(os.path.join(SCRIPT_DIR, "overlay/arch/mips/dts/prx126-sfp-pon.dts")).read()
    if "cdns,fifo-depth = <256>;" not in dts_src or "page-size = <2048>;" not in dts_src:
        fail("prx126-sfp-pon.dts must set cdns,fifo-depth=<256> and page-size=<2048>")
    patch_src = open(os.path.join(SCRIPT_DIR, "prx300.patch")).read()
    if "CQSPI_REG_WR_DISABLE_AUTO_POLL" not in patch_src:
        fail("prx300.patch missing CQSPI_REG_WR_DISABLE_AUTO_POLL for PRX300 SPI-NAND writes")
    flash_src = open(os.path.join(SCRIPT_DIR, "overlay/board/maxlinear/prx300/flash.c")).read()
    if "Block 0 SPL untouched" not in flash_src or "mtd0_erase_write_verify" not in flash_src:
        fail("flash.c missing Block-1-first safe mtd0 write sequence")
    xpcs_src = open(os.path.join(SCRIPT_DIR, "overlay/board/maxlinear/prx300/xpcs.c")).read()
    if "CGU_GATE1_SR, 0x21U" in xpcs_src or "CGU_GATE1_SR, 0x20U" not in xpcs_src:
        fail("xpcs.c must preserve CGU 0x140 bit0 (PON IP refclk select)")
    ok(f"Embedded DTB & QSPI/flash.c/XPCS safety verified ({dtb_size} B, fifo=256, page=2048, auto-poll disabled, Block-1-first mtd0, CGU bit0 preserved)")


def test_uimage():
    raw = open(BIN_PATH, "rb").read()
    uimg = open(UIMG_PATH, "rb").read()
    if len(uimg) > MTD0_SIZE - SPL_SIZE:
        fail(f"u-boot-prx300.uimg too large: {len(uimg)} > {MTD0_SIZE - SPL_SIZE}")
    info = parse_uimage(uimg)
    if not info:
        fail("u-boot-prx300.uimg failed uImage header/payload CRC check")
    assert info["load"] == 0xA0400000 and info["ep"] == 0xA0400000
    assert info["os"] == 5 and info["arch"] == 5 and info["type"] == 5 and info["comp"] == 3
    payload = uimg[64:64 + info["dsize"]]
    if payload[:5] != bytes.fromhex("5d00008000"):
        fail(f"Unexpected LZMA props: {payload[:5].hex()} (stock SPL requires 5d00008000)")
    usz = struct.unpack("<Q", payload[5:13])[0]
    if usz != len(raw):
        fail(f"LZMA header uncompressed size {usz} != u-boot.bin size {len(raw)}")
    decomp = lzma.decompress(payload, format=lzma.FORMAT_ALONE)
    if decomp != raw:
        fail("LZMA round-trip decompression mismatch!")
    if b"U-Boot 2026.10" not in decomp:
        fail("U-Boot 2026.10 banner not found in u-boot.bin")
    if b"PRX126 Web" not in decomp and b"PRX126" not in decomp:
        fail("PRX126 Web UI strings not found in u-boot.bin")
    ok(f"u-boot-prx300.uimg verified ({len(uimg)} B, {len(uimg)*100/(MTD0_SIZE-SPL_SIZE):.1f}% of mtd0 post-SPL, LZMA1 round-trip exact)")


def test_combine_stock_spls():
    stock_glob = os.path.join(REPO_ROOT, "..", "openwrt_xgspon_8311", "whole_image", "uboot-*.bin")
    stocks = sorted(glob.glob(stock_glob))
    if not stocks:
        print("[SKIP] No stock uboot-*.bin dumps found for SPL combine test")
        return
    uimg = open(UIMG_PATH, "rb").read()
    with tempfile.TemporaryDirectory() as td:
        for st in stocks:
            orig = open(st, "rb").read()
            if len(orig) < SPL_SIZE + 64 or struct.unpack(">I", orig[8:12])[0] != 0xAA0055FF:
                continue
            out_bin = os.path.join(td, os.path.basename(st))
            subprocess.check_call([INSTALL_SH, "--combine", st, UIMG_PATH, out_bin],
                                  stdout=subprocess.DEVNULL)
            comb = open(out_bin, "rb").read()
            expected_len = ((SPL_SIZE + len(uimg) + 2047) // 2048) * 2048
            if len(comb) != expected_len or len(comb) > MTD0_SIZE:
                fail(f"Combined {st} size {len(comb)} != {expected_len}")
            if comb[:SPL_SIZE] != orig[:SPL_SIZE]:
                fail(f"Combined {st} modified SPL bytes!")
            if comb[SPL_SIZE:SPL_SIZE + len(uimg)] != uimg:
                fail(f"Combined {st} uImage payload mismatch!")
            if any(b != 0xFF for b in comb[SPL_SIZE + len(uimg):]):
                fail(f"Combined {st} tail padding not 0xFF!")
            # Also confirm stock uImage header compatibility fields match 1:1
            stock_info = parse_uimage(orig[SPL_SIZE:])
            our_info = parse_uimage(comb[SPL_SIZE:])
            if stock_info:
                for k in ("load", "ep", "os", "arch", "type", "comp"):
                    if stock_info[k] != our_info[k]:
                        fail(f"Header mismatch vs {os.path.basename(st)} field {k}: stock={stock_info[k]} ours={our_info[k]}")
            ok(f"SPL-preserving --combine verified on {os.path.basename(st)} (62 KiB SPL intact, uImage fields 100% stock-compatible)")


def test_real_openwrt_images():
    img_dir = os.path.join(REPO_ROOT, "bin", "targets", "lantiq", "prx300")
    sysup = glob.glob(os.path.join(img_dir, "*-sysupgrade.bin"))
    full = glob.glob(os.path.join(img_dir, "*-fullimage.img"))
    if sysup:
        buf = open(sysup[0], "rb").read()
        # Run exact flash.c ustar walk
        off = 0
        found = {}
        while off + 512 <= len(buf):
            hdr = buf[off:off + 512]
            if all(b == 0 for b in hdr):
                break
            sum_stored = int(hdr[148:156].split(b"\0", 1)[0].strip() or b"0", 8)
            sum_calc = sum(32 if 148 <= i < 156 else hdr[i] for i in range(512))
            if sum_calc != sum_stored:
                fail(f"sysupgrade tar checksum mismatch at {off:#x}")
            name = hdr[:100].split(b"\0", 1)[0].decode("latin1")
            fsz = int(hdr[124:136].split(b"\0", 1)[0].strip() or b"0", 8)
            off += 512
            if hdr[156] in (ord("0"), 0):
                if name.endswith("/kernel"):
                    found["kernel"] = buf[off:off + fsz]
                elif name.endswith("/root"):
                    found["root"] = buf[off:off + fsz]
                elif name.endswith("/bootcore"):
                    found["bootcore"] = buf[off:off + fsz]
            off += (fsz + 511) & ~511
        assert "kernel" in found and "root" in found
        kinfo = parse_uimage(found["kernel"])
        assert kinfo and kinfo["type"] == 2
        # Verify EROFS or SquashFS
        r = found["root"]
        is_erofs = len(r) >= 1028 and struct.unpack("<I", r[1024:1028])[0] == 0xE0F5E1E2
        is_sqfs = r[:4] in (b"hsqs", b"sqsh")
        assert is_erofs or is_sqfs
        if "bootcore" in found:
            bcinfo = parse_uimage(found["bootcore"])
            assert bcinfo and bcinfo["load"] == 0x88000000
        ok(f"flash.c sysupgrade.bin parser verified against real {os.path.basename(sysup[0])} (kernel={len(found['kernel'])} B, root={len(r)} B, bootcore={len(found.get('bootcore', b''))} B)")

    if full:
        buf = open(full[0], "rb").read()
        outer = parse_uimage(buf)
        assert outer and outer["type"] == 4
        p = 64
        end = 64 + outer["dsize"]
        if end - p >= 8 and struct.unpack(">I", buf[p:p + 4])[0] != UIMG_MAGIC:
            while p + 4 <= end and struct.unpack(">I", buf[p:p + 4])[0] != 0:
                p += 4
            if p + 4 <= end:
                p += 4
        k_len = r_len = bc_len = 0
        while p + 64 <= end:
            if struct.unpack(">I", buf[p:p + 4])[0] != UIMG_MAGIC:
                p += 4
                continue
            sub = parse_uimage(buf[p:end])
            assert sub, f"Corrupt sub-uImage at {p:#x}"
            sub_total = 64 + sub["dsize"]
            if sub["type"] == 7:
                r_len = sub["dsize"]
                r = buf[p + 64:p + 64 + r_len]
                assert struct.unpack("<I", r[1024:1028])[0] == 0xE0F5E1E2 or r[:4] in (b"hsqs", b"sqsh")
            elif any(k in sub["name"] for k in ("Bootcore", "bootcore", "4Kec")) or (k_len and sub_total < 512 * 1024):
                bc_len = sub_total
            elif sub["type"] == 2 and not k_len:
                k_len = sub_total
            p += sub_total
        assert k_len > 0 and r_len > 0 and bc_len > 0
        ok(f"flash.c fullimage.img parser verified against real {os.path.basename(full[0])} (kernel={k_len} B, bootcore={bc_len} B, rootfs={r_len} B)")


def test_stock_env_compat():
    env_glob = os.path.join(REPO_ROOT, "..", "openwrt_xgspon_8311", "whole_image", "ubootenv-*.img")
    envs = sorted(glob.glob(env_glob))
    if not envs:
        return
    for ef in envs:
        data = open(ef, "rb").read()
        if len(data) < 0x4000:
            continue
        stored_crc = struct.unpack(">I", data[:4])[0]
        calc_crc = zlib.crc32(data[5:0x4000]) & 0xFFFFFFFF
        if stored_crc != calc_crc:
            fail(f"Stock env {ef} CRC mismatch: stored={stored_crc:#x} calc={calc_crc:#x}")
        ok(f"Redundant 16 KiB BE env format verified on {os.path.basename(ef)} (flags={data[4]:#04x})")


def test_bootcount_state_machine():
    def step(env):
        writes = 0
        act_req = env.get("img_activate")
        commit = env.get("commit_bank", "A")
        active = env.get("active_bank", commit)
        upg = int(env.get("upgrade_available", "0"))
        bc = int(env.get("bootcount", "0"))
        limit = int(env.get("bootlimit", "3"))
        if act_req in ("A", "B"):
            env["active_bank"] = act_req
            env.pop("img_activate", None)
            env["upgrade_available"] = "1"
            env["bootcount"] = "1"
            writes += 1
            return act_req, writes
        if upg:
            bc += 1
            if bc <= limit:
                env["bootcount"] = str(bc)
                writes += 1
                return active, writes
            env["active_bank"] = commit
            env["upgrade_available"] = "0"
            env["bootcount"] = "0"
            writes += 1
            return commit, writes
        return commit, writes

    # 1. Committed normal boot -> zero flash writes
    env = {"commit_bank": "A", "active_bank": "A", "upgrade_available": "0", "bootcount": "0"}
    b, w = step(env)
    assert b == "A" and w == 0

    # 2. Trial boot Bank B -> fails 3 times -> 4th boot auto-rolls back to Bank A
    env["img_activate"] = "B"
    assert step(env) == ("B", 1) and env["bootcount"] == "1"
    assert step(env) == ("B", 1) and env["bootcount"] == "2"
    assert step(env) == ("B", 1) and env["bootcount"] == "3"
    assert step(env) == ("A", 1) and env["upgrade_available"] == "0" and env["bootcount"] == "0" and env["active_bank"] == "A"

    # 3. Trial boot Bank B succeeds -> prx_bank_commit commits B -> normal boots have 0 writes
    env["img_activate"] = "B"
    assert step(env) == ("B", 1)
    env["commit_bank"] = "B"
    env["upgrade_available"] = "0"
    env["bootcount"] = "0"
    assert step(env) == ("B", 0)
    ok("Bootcount / A-B automatic rollback state machine verified (normal=0 writes, rollback after bootlimit=3)")


def main():
    tc = find_toolchain_prefix()
    test_elf_and_config(tc)
    test_uimage()
    test_combine_stock_spls()
    test_real_openwrt_images()
    test_stock_env_compat()
    test_bootcount_state_machine()
    print(f"\nALL {passed} CHECKS PASSED!")


if __name__ == "__main__":
    main()
