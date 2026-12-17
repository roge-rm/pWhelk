#!/usr/bin/env python3
"""Run the focused Telnet, Raw TCP and Remote Networking test in Frond."""

import argparse
import importlib.util
import pathlib
import socket
import struct
import subprocess
import tempfile
import threading
import time
from contextlib import ExitStack


def load_support():
    source = pathlib.Path(__file__).with_name('ssh-probe-frond.py')
    spec = importlib.util.spec_from_file_location('ssh_probe_frond', source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def serve(listeners, telnet_peer, result, stop):
    connections = []
    packet = bytearray()
    try:
        for listener in listeners:
            listener.settimeout(0.5)
            while not stop.is_set():
                try:
                    connection, _ = listener.accept()
                except TimeoutError:
                    continue
                break
            else:
                return
            connections.append(connection)
            print(f'Loopback peer {len(connections)} accepted a connection.', flush=True)
            connection.settimeout(30)
            if len(connections) == telnet_peer:
                connection.sendall(b'\xff')
                time.sleep(0.05)
                connection.sendall(b'\xfd\x1f\xff\xfd\x18\xff\xfa\x18\x01\xff\xf0')
                connection.sendall(b'Ready')
            packet = bytearray()
            while b'Pong\r\n' not in packet:
                block = connection.recv(64)
                if not block:
                    raise RuntimeError('guest disconnected before sending its test line')
                packet.extend(block)
            if len(connections) == telnet_peer:
                expected = (
                    b'\xff\xfb\x1f\xff\xfa\x1f\x00\x5b\x00\x10\xff\xf0'
                    b'\xff\xfb\x18\xff\xfa\x18\x00VT100\xff\xf0'
                )
                if not packet.startswith(expected):
                    raise RuntimeError(f'Unexpected Telnet negotiation: {packet!r}')
            connection.sendall(b'Done')
        result.append('Loopback exchange checked.')
        while not stop.wait(0.1):
            pass
    except (OSError, RuntimeError) as error:
        result.append(f'Peer {len(connections)} received {bytes(packet)!r}: {error}')
    finally:
        for connection in connections:
            connection.close()


def guest(runner, session, binary, work, ports, mode):
    config = work / 'network.cfg'
    config.write_bytes(struct.pack('!2HB', ports[0], ports[-1], mode))
    card = work / 'card.img'
    runner.ce_card(card, [binary, config])
    emu = runner.CeEmu(session=session, extra=['--serial', 'modem'])
    try:
        desktop = emu.until(runner.ce_desktop, 'desktop', 90)
        if mode == 2:
            emu.must('speed', 'original')
        emu.must('cf-insert', str(card))
        time.sleep(2)
        emu.tap(22, 228)
        emu.until(lambda im: runner.ce_dark(im, (0, 120, 120, 212)) !=
                  runner.ce_dark(desktop, (0, 120, 120, 212)), 'Start menu', 20)
        emu.keys('r')
        emu.until(lambda im: runner.ce_dark(im, (150, 26, 640, 210)) > 8000, 'Run dialog', 20)
        emu.type(f'"\\storage card\\{binary.name.lower()}"')
        emu.keys('enter')
        try:
            emu.until(lambda im: 3800 < runner.ce_dark(im, (150, 26, 640, 210)) < 8000,
                      'network result', 120)
        finally:
            after = work / 'after.img'
            emu.must('cf-eject')
            emu.must('cf-export', str(after))
            got = subprocess.run(['mtype', '-i', f'{after}@@1M', '::/netcheck.txt'],
                                 capture_output=True, text=True, check=True)
        return got.stdout
    finally:
        emu.quit()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--case', choices=('raw', 'telnet', 'simultaneous', 'serial'), default='raw')
    parser.add_argument('--binary', type=pathlib.Path, default=pathlib.Path('build/ce/ce-network-test.exe'))
    args = parser.parse_args()
    mode = 9 if args.case == 'serial' else ('raw', 'telnet', 'simultaneous').index(args.case)
    support = load_support()
    binary = args.binary.resolve()
    session = pathlib.Path('/mnt/scratch/pMail/sessions/hp360lx/hp360lx.frond')
    output = binary.parent
    peer_result = []
    stop = threading.Event()
    with tempfile.TemporaryDirectory(prefix='network-', dir=output) as folder, ExitStack() as peers:
        run = pathlib.Path(folder)
        listeners = [peers.enter_context(socket.socket()) for _ in range(0 if mode == 9 else 2 if mode == 2 else 1)]
        for listener in listeners:
            listener.bind(('127.0.0.1', 0))
            listener.listen(1)
        ports = [listener.getsockname()[1] for listener in listeners]
        server = threading.Thread(target=serve, args=(listeners, mode, peer_result, stop)) if listeners else None
        if server:
            server.start()
        try:
            runner = support.load_runner(pathlib.Path('../pMail'), run)
            result = guest(runner, session, binary, run, ports or [0], mode)
            (output / f'network-{args.case}.txt').write_text(result)
            print(result, end='')
        finally:
            stop.set()
            if server:
                server.join(timeout=31)
            log = run / 'ce/frond.log'
            if log.is_file():
                (output / 'network-frond.log').write_bytes(log.read_bytes())
    print(*peer_result, sep='\n')
    if 'Network test passed.' not in result or (mode != 9 and peer_result != ['Loopback exchange checked.']):
        raise SystemExit('CE network check failed')


if __name__ == '__main__':
    main()
