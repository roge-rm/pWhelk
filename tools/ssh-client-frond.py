#!/usr/bin/env python3
"""Exercise pWhelk's real SSH transport against an isolated local OpenSSH."""

import argparse
import hashlib
import os
import pathlib
import secrets
import select
import shlex
import socket
import socketserver
import threading
import struct
import subprocess
import tempfile
import time

import frond_ce as runner


def serve_ready(daemon, port):
    for _ in range(50):
        if daemon.poll() is not None:
            raise RuntimeError('OpenSSH exited before listening')
        try:
            with socket.create_connection(('127.0.0.1', port), timeout=0.1):
                return
        except ConnectionRefusedError:
            time.sleep(0.1)
    raise RuntimeError('OpenSSH did not listen on the test port')


def launch_guest(frond, session, run, card, timed):
    emu = runner.CeEmu(frond, session, run, extra=['--serial', 'modem'])
    try:
        if timed:
            emu.must('speed', 'original')
        desktop = emu.until(runner.ce_desktop, 'desktop', 90)
        emu.must('cf-insert', str(card))
        time.sleep(2)
        emu.tap(22, 228)
        emu.until(lambda im: runner.ce_dark(im, (0, 120, 120, 212)) !=
                  runner.ce_dark(desktop, (0, 120, 120, 212)), 'Start menu', 20)
        emu.keys('r')
        emu.until(lambda im: runner.ce_dark(im, (150, 26, 640, 210)) > 8000, 'Run dialog', 20)
        emu.type('"\\storage card\\ce-network-test.exe"')
        emu.keys('enter')
        return emu
    except BaseException:
        emu.quit()
        raise


class Echo(socketserver.BaseRequestHandler):
    def handle(self):
        while chunk := self.request.recv(1024):
            self.request.sendall(chunk)


def receive_all(stream, length):
    output = bytearray()
    while len(output) < length:
        part = stream.recv(length - len(output))
        if not part:
            raise EOFError('Proxy requester disconnected')
        output.extend(part)
    return bytes(output)


class PrivateProxy(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(30)
        port = self.server.target_port
        if self.server.kind == 'http':
            request = bytearray()
            while not request.endswith(b'\r\n\r\n') and len(request) < 4096:
                request.extend(receive_all(self.request, 1))
            assert request.split(b'\r\n')[0] == f'CONNECT 127.0.0.1:{port} HTTP/1.1'.encode()
        else:
            assert receive_all(self.request, 3) == bytes([5, 1, 0])
            self.request.sendall(bytes([5, 0]))
            assert receive_all(self.request, 4) == bytes([5, 1, 0, 3])
            assert receive_all(self.request, receive_all(self.request, 1)[0]) == b'127.0.0.1'
            assert receive_all(self.request, 2) == struct.pack('!H', port)
        with socket.create_connection(('127.0.0.1', port), timeout=10) as target:
            self.request.sendall(b'HTTP/1.1 200 OK\r\n\r\n' if self.server.kind == 'http'
                                 else bytes([5, 0, 0, 1, 127, 0, 0, 1, 0, 0]))
            while True:
                readable, _, _ = select.select([self.request, target], [], [], 120)
                if not readable:
                    break
                for source in readable:
                    data = source.recv(8192)
                    if not data:
                        return
                    (target if source is self.request else self.request).sendall(data)


def sign_in(emu, password, rounds):
    emu.keys('left', 'enter')
    time.sleep(3)
    emu.shot('identity-dialog.png')
    emu.type('\\storage card\\client.key')
    emu.keys('enter')
    if rounds > 32:
        return
    time.sleep(3)
    emu.shot('passphrase-dialog.png')
    emu.type(password)
    emu.keys('enter')


def reverse_echo(port, verdict, stop):
    payload = b'remote loopback payload'
    while not stop.is_set():
        try:
            with socket.create_connection(('127.0.0.1', port), timeout=0.5) as connection:
                connection.settimeout(10)
                connection.sendall(payload)
                result = bytearray()
                while len(result) < len(payload):
                    part = connection.recv(len(payload) - len(result))
                    if not part:
                        break
                    result.extend(part)
                verdict.append(result == payload)
                return
        except ConnectionRefusedError:
            stop.wait(0.2)
        except OSError:
            verdict.append(False)
            return


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    runner.add_frond_options(parser)
    cases = parser.add_mutually_exclusive_group()
    cases.add_argument('--changed', action='store_true')
    cases.add_argument('--tools', action='store_true')
    cases.add_argument('--route', choices=('http', 'socks', 'jump'))
    cases.add_argument('--rounds', type=int, choices=(4, 24, 32, 100), default=4)
    parser.add_argument('--binary', type=pathlib.Path, default=pathlib.Path('build/ce/ce-network-test.exe'))
    parser.add_argument('--output', type=pathlib.Path, default=pathlib.Path('build/ssh'))
    args = parser.parse_args()
    frond, session = runner.frond_inputs(parser, args)
    out = args.output.resolve()
    binary = args.binary.resolve()
    with tempfile.TemporaryDirectory(prefix='client-', dir=out) as folder:
        run = pathlib.Path(folder)
        key = run / 'host_key'
        subprocess.run(['ssh-keygen', '-q', '-t', 'ecdsa', '-b', '256', '-N', '', '-f', key], check=True)
        identity = run / 'client.key'
        password = 'pw' + secrets.token_hex(6)
        subprocess.run(['ssh-keygen', '-q', '-t', 'ecdsa', '-b', '256', '-a', str(args.rounds),
                        '-N', password, '-f', identity], check=True)
        with socket.socket() as reserved:
            reserved.bind(('127.0.0.1', 0))
            port = reserved.getsockname()[1]

        echo = proxy = None
        echo_port = remote_port = 0
        reverse_result = []
        reverse_stop = threading.Event()
        if args.tools:
            echo = socketserver.ThreadingTCPServer(('127.0.0.1', 0), Echo)
            echo.daemon_threads = True
            echo_port = echo.server_address[1]
            with socket.socket() as reserved:
                reserved.bind(('127.0.0.1', 0))
                remote_port = reserved.getsockname()[1]
            threading.Thread(target=reverse_echo, args=(remote_port, reverse_result, reverse_stop),
                             daemon=True).start()
            threading.Thread(target=echo.serve_forever, daemon=True).start()
        if args.route in ('http', 'socks'):
            proxy = socketserver.ThreadingTCPServer(('127.0.0.1', 0), PrivateProxy)
            proxy.daemon_threads = True
            proxy.target_port, proxy.kind = port, args.route
            echo_port = proxy.server_address[1]
            threading.Thread(target=proxy.serve_forever, daemon=True).start()
        elif args.route == 'jump':
            echo_port = port
        config = run / 'sshd_config'
        marker = shlex.quote(str(run / 'shell-stage.txt'))
        stages = f'echo started > {marker}; printf WHELK-READY; echo greeting >> {marker}; '
        command = stages + f'read line; echo input >> {marker}; sleep 1; stty size; '
        command += 'test "$line" = whe-loop && printf WHELK-PTY-OK'
        config.write_text(
            f'ListenAddress 127.0.0.1\nPort {port}\nHostKey {key}\nPidFile {run / "pid"}\n'
            f'AuthorizedKeysFile {identity}.pub\nStrictModes no\n'
            'PasswordAuthentication no\nKbdInteractiveAuthentication no\nUsePAM no\n'
            'PermitRootLogin no\nLogLevel DEBUG2\n'
            + ('Subsystem sftp internal-sftp\n' if args.tools else f'ForceCommand {command}\n')
        )
        mode = {'http': 6, 'socks': 7, 'jump': 8}.get(args.route, 5 if args.tools else 4 if args.changed else 3)
        (run / 'network.cfg').write_bytes(struct.pack('!2HB', port, echo_port, mode))
        (run / 'seed.bin').write_bytes(secrets.token_bytes(64))
        user = os.environ['USER'].encode('utf-16le')
        (run / 'user.bin').write_bytes(user.ljust(128, b'\0'))
        card = run / 'card.img'
        files = [binary, run / 'network.cfg', run / 'seed.bin', run / 'user.bin',
                 identity, identity.with_suffix('.key.pub')]
        sample = b'pWhelk private SFTP fixture\r\n'
        upload = run / 'uploaded.bin'
        if args.tools:
            (run / 'sample.bin').write_bytes(sample)
            routes = b''.join(str(path).encode('utf-16le').ljust(512, b'\0')
                              for path in (run, run / 'sample.bin', upload))
            (run / 'tools.bin').write_bytes(routes + struct.pack('<H', remote_port))
            files.extend([run / 'sample.bin', run / 'tools.bin'])
        if args.changed:
            stem = hashlib.sha256(b'10.0.2.2' + struct.pack('!H', port)).hexdigest()
            (run / 'pin-path.bin').write_bytes(f'\\pWhelk\\host-{stem}'.encode('utf-16le').ljust(160, b'\0'))
            (run / 'pin.bin').write_bytes(secrets.token_bytes(32))
            files.extend([run / 'pin-path.bin', run / 'pin.bin'])
        runner.ce_card(card, files)

        with (out / 'client-sshd.log').open('w') as log:
            daemon = subprocess.Popen(['/usr/sbin/sshd', '-D', '-e', '-f', config], stderr=log)
            try:
                serve_ready(daemon, port)
                emu = launch_guest(frond, session, run, card, args.rounds in (24, 32))
                try:
                    for _ in range(180):
                        if 'remote software version libssh2' in (out / 'client-sshd.log').read_text():
                            break
                        time.sleep(0.5)
                    else:
                        raise RuntimeError('Guest SSH client did not reach loopback OpenSSH')
                    emu.until(lambda im: runner.ce_dark(im, (155, 22, 625, 210)) > 3500, 'SSH trust dialogue', 65)
                    emu.shot('host-key.png')
                    if args.changed:
                        emu.keys('enter')
                    else:
                        sign_in(emu, password, args.rounds)
                        submitted = time.monotonic()
                        if args.route == 'jump':
                            from PIL import Image

                            for _ in range(180):
                                if (out / 'client-sshd.log').read_text().count('KEX done [preauth]') >= 2:
                                    break
                                time.sleep(0.5)
                            else:
                                raise RuntimeError('Jump target did not finish key exchange')

                            def match_picture(name, box, title):
                                with Image.open(run / name) as reference:
                                    expected_pixels = reference.convert('L').crop(box).tobytes()
                                emu.settle(lambda im: im.crop(box).tobytes() == expected_pixels,
                                           title, 30, lambda im: im.crop(box).tobytes())

                            # The line above names the jump host or the target.
                            question_line = (126, 71, 294, 87)
                            match_picture('host-key.png', (112, 32, 215, 56), 'jump target trust dialogue')
                            emu.shot('jump-target.png')
                            emu.tap(286, 160)
                            match_picture('identity-dialog.png', question_line, 'jump target key dialogue')
                            emu.type('\\storage card\\client.key')
                            emu.keys('enter')
                            match_picture('passphrase-dialog.png', question_line, 'jump target passphrase dialogue')
                            emu.type(password)
                            emu.keys('enter')
                    emu.until(lambda im: 3800 < runner.ce_dark(im, (150, 26, 640, 210)) < 8000,
                              'SSH client result', 150)
                    if not args.changed and args.rounds in (24, 32):
                        print(f'{args.rounds} rounds, passphrase submission to result: '
                              f'{time.monotonic() - submitted:.1f} s wall time')
                    emu.shot('result-dialog.png')
                finally:
                    for name in ('host-key.png', 'identity-dialog.png', 'passphrase-dialog.png', 'jump-target.png', 'result-dialog.png', 'ce-fail.png'):
                        shot = run / name
                        if shot.exists():
                            (out / name).write_bytes(shot.read_bytes())
                    emu.must('cf-eject')
                    after = run / 'after.img'
                    emu.must('cf-export', str(after))
                    got = subprocess.run(['mtype', '-i', f'{after}@@1M', '::/netcheck.txt'],
                                         capture_output=True, text=True)
                    output = got.stdout if got.returncode == 0 else got.stderr
                    result_name = f'client-{args.route}.txt' if args.route else (
                        'client-tools.txt' if args.tools else 'client-changed.txt' if args.changed else 'client-result.txt')
                    (out / result_name).write_text(output)
                    if (run / 'shell-stage.txt').exists():
                        (out / 'shell-stage.txt').write_bytes((run / 'shell-stage.txt').read_bytes())
                    print(output, end='')
                    emu.quit()
                expected = ('Changed host key rejected before SSH login.' if args.changed
                            else 'SSH login, shell I/O and PTY resize passed.')
                if args.rounds > 32:
                    expected = 'Key has too many rounds'
                    if 'Accepted publickey' in (out / 'client-sshd.log').read_text():
                        raise RuntimeError('Guest authenticated with an over-limit key')
                if args.tools:
                    expected = 'Network test passed.'
                    if reverse_result != [True]:
                        raise RuntimeError('Remote forward did not echo its fixture')
                    if not upload.is_file() or upload.read_bytes() != sample:
                        raise RuntimeError('SFTP upload did not match the fixture')
                if args.changed and 'userauth-request' in (out / 'client-sshd.log').read_text():
                    raise RuntimeError('Guest started authentication after a changed host key')
                if expected not in output:
                    raise RuntimeError('SSH transport did not finish the shell test')
                if args.rounds > 32:
                    print('Over-limit key rejected before login.')
            finally:
                daemon.terminate()
                daemon.wait(timeout=5)
                reverse_stop.set()
                if proxy:
                    proxy.shutdown()
                    proxy.server_close()
                if echo:
                    echo.shutdown()
                    echo.server_close()


if __name__ == '__main__':
    main()
