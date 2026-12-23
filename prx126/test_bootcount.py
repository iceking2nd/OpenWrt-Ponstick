#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test stock-style autoboot with copied NAND environments, never device nodes."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zlib

root = Path(__file__).resolve().parents[1]
base = root / 'target/linux/lantiq/prx300/base-files'
init = base / 'etc/init.d/prx_bank_commit'
upgrade = base / 'lib/upgrade/platform.sh'
fs = root / 'build_dir/target-mips_24kc_musl/root-lantiq'
if not __debug__:
    raise SystemExit('Run without -O to enable checks')
backup = Path(sys.argv[1])
work = tempfile.TemporaryDirectory()
tmp = Path(work.name)
config = tmp / 'fw_env.config'
with config.open('w') as config_file:
    for n in (1, 2):
        data = (backup/f'mtd{n}.bin').read_bytes()
        assert len(data) == 0x40000
        assert int.from_bytes(data[:4], 'big') == zlib.crc32(data[5:0x4000])
        path = tmp/f'bank{n}'
        path.write_bytes(data)
        print(path, 0, '0x4000', '0x20000', file=config_file)

# Functions override both fw tools, never invoke host fw_*.
harness = '''
. "$INIT"
. "$UPGRADE"
fw_printenv() { qemu-mips -L "$FS" "$FS/usr/sbin/fw_printenv" -c "$CONFIG" -l "$TMP" "$@"; }
fw_setenv() { qemu-mips -L "$FS" "$FS/usr/sbin/fw_setenv" -c "$CONFIG" -l "$TMP" "$@"; }
logger() { :; }
prx_running_bank() { echo "$BANK"; }
prx_overlay_ready() { test "$READY" != ram; }
ubus() { test "$READY" != no; }
sleep() { :; }
'''
env = dict(os.environ, FS=str(fs), TMP=str(tmp), CONFIG=str(config),
           INIT=str(init), UPGRADE=str(upgrade))


def shell(command, ok=True, **kw):
    p = subprocess.run(['/bin/sh', '-c', harness + command], env={**env, **kw},
                       capture_output=True, text=True, timeout=15)
    assert (p.returncode == 0) == ok, (command, p.returncode, p.stderr)
    return p.stdout.strip()


def read(key):
    return shell('fw_printenv -n "$KEY" 2>/dev/null || :', KEY=key)


def update(**values):
    shell('printf "%s" "$BATCH" | fw_setenv -s -',
          BATCH=''.join((f'{k} {v}' if v else k)+'\n' for k, v in values.items()))


def confirm(bank, ready=True, ok=True):
    shell('boot', BANK=bank, READY='yes' if ready else 'no', ok=ok)


# Only execute macros from the local init script. Match the native select_image
# command against a fixed, reviewed fixture before using it in the mock shell.
select = ('if test -n "${img_activate}"; then echo "Activated image: ${img_activate}"; '
          'run switchbank${img_activate}; setenv img_activate; saveenv; '
          'elif test "${commit_bank}" != "${active_bank}"; then echo "Committed image: "${commit_bank}""; '
          'run switchbank"${commit_bank}"; saveenv; elif test -n "${commit_bank}"; '
          'then echo "Committed image: ${commit_bank}"; run switchbank${commit_bank}; '
          'else echo "no active image"; run switchbankA; fi;')
assert read('select_image') == select
macros = dict(s.split(' ', 1) for s in shell('prx_macros').splitlines())
cmd = 'run prx_guard; run flash_flash'
mock = '''
setenv() {
    case "$1" in
        prx_tries) prx_tries=$2 ;;
        img_activate) img_activate=$2 ;;
        *) exit 20 ;;
    esac
}
saveenv() {
    {
        echo "active_bank $active_bank"
        echo "prx_tries $prx_tries"
        if test "$pending" = yes; then echo img_activate; fi
    } | fw_setenv -s - || exit 21
}
run() {
    case "$1" in
        switchbankA) active_bank=A ;;
        switchbankB) active_bank=B ;;
        flash_flash) select_image ;;
        *) "$1" ;;
    esac
}
'''
mock += 'select_image() { '+select+' }\n'
for name, body in macros.items():
    mock += name+'() { '+body+'; }\n'
mock += cmd+'\necho "$active_bank"\n'


def cycle(expected, count):
    # Each invocation reloads persisted state and discards volatile changes.
    keys = ('active_bank commit_bank prx_slot prx_tries img_validA img_validB '
            'prx_enable').split()
    args = dict(s.split('=', 1) for s in shell('fw_printenv '+' '.join(keys)).splitlines())
    trial = read('img_activate')
    args['img_activate'] = trial
    args['pending'] = 'yes' if trial else 'no'
    actual = shell(mock, **args).splitlines()[-1]
    assert not read('img_activate')
    assert actual == read('active_bank') == expected, (args, actual, expected)
    assert read('prx_tries') == str(count), (args, count)


update(active_bank='A', commit_bank='A', bootcmd='run custom', img_validA='true', img_validB='true')
confirm('A')
assert read('bootcmd') == 'run custom'
update(bootcmd='run flash_flash')
confirm('A')
assert read('bootcmd') == cmd
for key, value in macros.items():
    assert read(key) == value, key
for bank, other in [('A', 'B'), ('B', 'A')]:
    cycle(bank, 1)
    confirm(bank, ready=False, ok=False)
    shell('boot', BANK=bank, READY='ram', ok=False)
    confirm(other, ok=False)
    cycle(bank, 2)
    confirm(bank)
    assert read('prx_tries') == '0'
    for n in (1, 2, 3):
        cycle(bank, n)
    cycle(other, 0)
    assert read('commit_bank') == bank
    cycle(bank, 0)  # alternate also failed, return to last confirmed slot
    for n in (1, 2, 3):
        cycle(bank, n)
    cycle(other, 0)
    confirm(other)
    assert read('commit_bank') == read('prx_slot') == other
    print(f'{bank} -> {other}: threshold, failed trial, healthy commit OK')

shell('prx126_invalidate_target A B')
assert read('img_validB') == 'false'
for n in (1, 2, 3, 3):
    cycle('A', n)
confirm('A')
update(prx_tries='3')
shell('prx126_arm_trial A B ""')
assert read('prx_tries') == '0' and read('img_activate') == 'B'
confirm('A', ok=False)
shell('prx126_invalidate_target A B', ok=False)
cycle('B', 0)
cycle('A', 0)
update(prx_enable='0')
cycle('A', 0)
print('Invalid alternate, sysupgrade, disabled guard OK')
