"""Exercise the host watchdog and persistence ordering without a real VM."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SMOKE = Path(__file__).resolve().parents[1] / 'scripts/smoke-wayland.sh'
QEMU = r'''#!/usr/bin/env python3
import os, pathlib, sys, time
args = sys.argv[1:]
logs = [args[i+1].removeprefix('file:') for i,a in enumerate(args) if a == '-serial']
assert len(logs) == 2
mode = 'uefi' if any('if=pflash' in a for a in args) else 'bios'
home = next(a.split(',')[0][5:] for a in args if a.startswith('file=') and 'if=virtio' in a)
with open('vm-invocations', 'a') as f:
    f.write(mode + ' ' + home + ' ' + args[args.index('-accel')+1] + '\n')
scenario = os.environ['MOCK_SCENARIO']
log = pathlib.Path(logs[1])
if scenario == 'kvm-denied' and mode == 'uefi' and args[args.index('-accel')+1] == 'kvm':
    print('Could not access KVM kernel module: Permission denied', file=sys.stderr)
    sys.exit(1)
if scenario == 'failure':
    log.write_text('JOSHOS_FAIL stage=wayland-output status=1\n')
elif scenario == 'stall':
    log.write_text('JOSHOS_SESSION_STARTED\nJOSHOS_STAGE wayland-output\n')
    for _ in range(20):
        time.sleep(0.2)
        with log.open('a') as f:
            f.write('JOSHOS_SESSION_STARTED\nJOSHOS_STAGE wayland-output\n')
else:
    result = 'FRESH' if mode == 'bios' or scenario == 'wrong-restore' else 'RESTORED'
    offline = 'JOSHOS_OFFLINE_APPS_PRIMED' if mode == 'bios' else 'JOSHOS_OFFLINE_APPS_RESTORED'
    if scenario == 'wrong-offline-restore' and mode == 'uefi':
        offline = 'JOSHOS_OFFLINE_APPS_PRIMED'
    log.write_text('JOSHOS_WAYLAND_TERMINAL_READY\nJOSHOS_HTTPS_READY\nJOSHOS_FIREFOX_'+result+'\n'+offline+'\n')
time.sleep(30)
'''


class SmokeTests(unittest.TestCase):
    def run_scenario(self, scenario):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            mock = root / 'bin'
            mock.mkdir()
            for name, body in {
                'qemu-system-x86_64': QEMU,
                'mkfs.ext4': '#!/bin/sh\nexit 0\n',
                'cp': '#!/bin/sh\ncase "$1" in */OVMF_VARS_4M.fd) touch "$2";; *) /bin/cp "$@";; esac\n',
            }.items():
                p = mock / name
                p.write_text(body)
                p.chmod(0o755)
            (root / 'test.iso').touch()
            env = dict(os.environ, PATH=f'{mock}:{os.environ["PATH"]}',
                       MOCK_SCENARIO=scenario, JOSH_BOOT_ACCEL='kvm' if scenario == 'kvm-denied' else 'tcg',
                       JOSH_BOOT_STARTUP_TIMEOUT='3',
                       JOSH_BOOT_STAGE_TIMEOUT='2', JOSH_BOOT_MAX_TIMEOUT='5')
            p = subprocess.run(['bash', str(SMOKE), 'test.iso'], cwd=root,
                               env=env, capture_output=True, text=True, timeout=20)
            return p, (root / 'vm-invocations').read_text().splitlines()

    def test_both_modes_reuse_same_persistent_disk(self):
        p, calls = self.run_scenario('success')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual([c.split()[0] for c in calls], ['bios', 'uefi'])
        self.assertEqual(calls[0].split()[1], calls[1].split()[1])

    def test_uefi_kvm_permission_failure_retries_same_disk(self):
        p, calls = self.run_scenario('kvm-denied')
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual([(c.split()[0], c.split()[2]) for c in calls],
                         [('bios', 'kvm'), ('uefi', 'kvm'), ('uefi', 'tcg')])
        self.assertEqual(len({c.split()[1] for c in calls}), 1)
        self.assertIn('KVM initialization failed; retrying with TCG', p.stdout)

    def test_guest_failure_never_passes(self):
        p, calls = self.run_scenario('failure')
        self.assertNotEqual(p.returncode, 0)
        self.assertIn('guest-failure', p.stdout)
        self.assertEqual(len(calls), 1)

    def test_repeated_messages_do_not_extend_stall(self):
        p, calls = self.run_scenario('stall')
        self.assertNotEqual(p.returncode, 0)
        self.assertIn('stalled-wayland-output', p.stdout)
        self.assertEqual(len(calls), 1)

    def test_uefi_requires_restored_browser_state(self):
        p, calls = self.run_scenario('wrong-restore')
        self.assertNotEqual(p.returncode, 0)
        self.assertEqual(len(calls), 2)

    def test_uefi_requires_restored_offline_app_state(self):
        p, calls = self.run_scenario('wrong-offline-restore')
        self.assertNotEqual(p.returncode, 0)
        self.assertIn('missing JOSHOS_OFFLINE_APPS_RESTORED on uefi', p.stdout + p.stderr)
        self.assertEqual(len(calls), 2)


if __name__ == '__main__':
    unittest.main()
