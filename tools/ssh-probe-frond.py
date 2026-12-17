#!/usr/bin/env python3
"""Run the one-use SSH handshake probe against a local OpenSSH server."""

import argparse
import base64
import hashlib
import importlib.util
import pathlib
import secrets
import socket
import struct
import subprocess
import tempfile
import time


def load_runner(pmail, run):
    source = pmail / 'tools' / 'frond-run.py'
    spec = importlib.util.spec_from_file_location('pMail_frond_runner', source)
    runner = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(runner)
    runner.BUILD = run
    runner.SESSIONS = run / 'sessions'
    runner.SESSIONS.mkdir()
    runner.SHOTS = run
    ce_dir = run / 'ce'
    ce_dir.mkdir()
    (ce_dir / 'frond').symlink_to(pathlib.Path(runner.CE_FROND).resolve())
    return runner


def test(runner, binary, session, run, state):
    key = state / 'host_key'
    subprocess.run(['ssh-keygen', '-q', '-t', 'ecdsa', '-b', '256', '-N', '', '-f', key], check=True)
    public_key = key.with_suffix('.pub').read_text().split()[1]
    fingerprint = hashlib.sha256(base64.b64decode(public_key)).digest()

    with socket.socket() as reserved:
        reserved.bind(('127.0.0.1', 0))
        port = reserved.getsockname()[1]

    conf = state / 'sshd_config'
    conf.write_text(
        f'ListenAddress 127.0.0.1\nPort {port}\nHostKey {key}\nPidFile {state / "pid"}\n'
        'PasswordAuthentication no\nKbdInteractiveAuthentication no\nUsePAM no\n'
        'PermitRootLogin no\nLogLevel DEBUG2\n'
    )
    config = state / 'sshprobe.dat'
    config.write_bytes(struct.pack('!4BH', 10, 0, 2, 2, port) + fingerprint + secrets.token_bytes(64) + b'\1')
    card = state / 'card.img'
    runner.ce_card(card, [binary, config])
    config.unlink()

    with (run / 'sshd.log').open('w') as server_log:
        daemon = subprocess.Popen(['/usr/sbin/sshd', '-D', '-e', '-f', conf], stderr=server_log)
        try:
            for _ in range(50):
                if daemon.poll() is not None:
                    raise RuntimeError((run / 'sshd.log').read_text())
                try:
                    with socket.create_connection(('127.0.0.1', port), timeout=0.1):
                        break
                except ConnectionRefusedError:
                    time.sleep(0.1)
            else:
                raise RuntimeError('OpenSSH did not listen on the test port')
            emu = runner.CeEmu(session=session, extra=['--serial', 'modem'])
            try:
                desktop = emu.until(runner.ce_desktop, 'desktop', 90)
                emu.must('cf-insert', str(card))
                time.sleep(2)
                emu.tap(22, 228)
                emu.until(
                    lambda im: runner.ce_dark(im, (0, 120, 120, 212)) != runner.ce_dark(desktop, (0, 120, 120, 212)),
                    'Start menu', 20,
                )
                emu.keys('r')
                emu.until(lambda im: runner.ce_dark(im, (150, 26, 640, 210)) > 8000, 'Run dialog', 20)
                emu.type(f'"\\storage card\\{binary.name.lower()}"')
                emu.keys('enter')
                try:
                    emu.until(
                        lambda im: runner.ce_dark(im, (150, 26, 640, 210)) > 3800
                        and runner.ce_dark(im, (150, 26, 640, 210)) < 8000,
                        'probe result', 70,
                    )
                except SystemExit:
                    emu.shot('ssh-probe-fail.png')
                emu.must('cf-eject')
                disk = state / 'after.img'
                emu.must('cf-export', str(disk))
                got = subprocess.run(
                    ['mtype', '-i', f'{disk}@@1M', '::/sshprobe.txt'],
                    capture_output=True, text=True,
                )
                output = got.stdout if got.returncode == 0 else got.stderr
                (run / 'result.txt').write_text(output)
                print(output, end='')
                if 'Host key matched.' not in output:
                    emu.shot('ssh-probe-fail.png')
                    raise RuntimeError('SH3 SSH handshake or host-key verification failed')
            finally:
                emu.quit()
        finally:
            daemon.terminate()
            daemon.wait(timeout=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pmail', type=pathlib.Path, default=pathlib.Path('../pMail'))
    parser.add_argument('--session', type=pathlib.Path, default=pathlib.Path('/mnt/scratch/pMail/sessions/hp360lx/hp360lx.frond'))
    parser.add_argument('--binary', type=pathlib.Path, default=pathlib.Path('build/ssh/ssh-probe.exe'))
    parser.add_argument('--output', type=pathlib.Path, default=pathlib.Path('build/ssh'))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='frond-', dir=args.output.resolve()) as folder:
        run = pathlib.Path(folder)
        runner = load_runner(args.pmail, run)
        with tempfile.TemporaryDirectory(prefix='ssh-probe-', dir=run) as scratch:
            try:
                test(runner, args.binary.resolve(), args.session.resolve(), run, pathlib.Path(scratch))
            finally:
                for name in ('result.txt', 'sshd.log', 'ssh-probe-fail.png', 'ce/frond.log'):
                    log = run / name
                    if log.is_file():
                        (run.parent / pathlib.Path(name).name).write_bytes(log.read_bytes())


if __name__ == '__main__':
    main()
