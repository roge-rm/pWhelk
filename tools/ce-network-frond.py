#!/usr/bin/env python3
"""Run the focused Telnet, Raw TCP and Remote Networking test in Frond."""

import argparse
import pathlib
import socket
import shutil
import struct
import subprocess
import tempfile
import threading
import time
from contextlib import ExitStack

import frond_ce as runner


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


def card_log(emu, work):
    after = work / 'after.img'
    emu.must('cf-eject')
    emu.must('cf-export', str(after))
    return subprocess.check_output(['mtype', '-i', f'{after}@@1M', '::/netcheck.txt'], text=True)


def jornada_run(emu, command):
    # Jornada scan codes differ from the 360LX. Windows+R opens the Run dialog.
    keys = dict(zip('abcdefghijklmnopqrstuvwxyz',
                    (134, 150, 148, 136, 123, 137, 138, 139, 128, 140, 141, 142, 152,
                     151, 129, 130, 121, 124, 135, 125, 127, 149, 122, 147, 126, 146)))
    keys.update({'\\': 131, ' ': 161, '.': 154, '-': 117})
    emu.replay(['0 key-down 158', '60 key-down 124', '140 key-up 124', '200 key-up 158'])
    time.sleep(3)
    events = []
    for char in command:
        chord = [145, 144] if char == '"' else [keys[char]]
        for key in chord:
            events.append(f'{len(events)*80} key-down {key}')
        for key in reversed(chord):
            events.append(f'{len(events)*80} key-up {key}')
    emu.replay(events)
    time.sleep(1)
    emu.replay(['0 key-down 132', '120 key-up 132'])


def jornada_guest(frond, session, work, card):
    emu = runner.CeEmu(frond, session, work, extra=['--serial', 'modem', '--emulated-time'],
                       uncapped=False)
    try:
        time.sleep(4)
        # Turn up the display brightness in this copy of the session.
        jornada_run(emu, 'setting.exe')
        time.sleep(3)
        emu.tap(122, 114)
        time.sleep(1)
        emu.tap(516, 17)
        time.sleep(2)
        emu.must('cf-insert', str(card))
        time.sleep(4)
        jornada_run(emu, r'"\storage card\ce-network-test.exe"')
        # Keep the idle desktop awake while the test runs in a hidden window.
        deadline = time.monotonic() + 150
        while time.monotonic() < deadline:
            time.sleep(4)
            im = emu.frame()
            if (runner.ce_dark(im, (245, 72, 344, 90)) > 950 and
                    sum(im.crop((246, 95, 392, 140)).histogram()[170:235]) > 4000):
                break
            emu.replay(['0 key-down 145', '120 key-up 145'])
        return card_log(emu, work)
    finally:
        emu.quit()


def guest(frond, session, binary, work, ports, mode, mobile, jornada):
    config = work / 'network.cfg'
    config.write_bytes(struct.pack('!2HB', ports[0], ports[-1], mode))
    if mobile:
        # Device Emulator mounts this folder as the storage card at boot.
        card = work / 'card'
        (card / '2577').mkdir(parents=True)
        shutil.copyfile(binary, card / '2577/autorun.exe')
        config.rename(card / config.name)
        log = card / 'netcheck.txt'
        emu = runner.CeEmu(frond, session, work, extra=[
            '--mde-folder', str(card), '--mde-network', 'ne2000'])
        try:
            deadline = time.monotonic() + 120
            while time.monotonic() < deadline:
                if log.exists():
                    result = log.read_text()
                    if 'Network test' in result:
                        return result
                time.sleep(0.5)
            raise TimeoutError('Windows Mobile network test did not finish')
        finally:
            emu.quit()

    card = work / 'card.img'
    if jornada:
        local = work / 'ce-network-test.exe'
        shutil.copyfile(binary, local)
        runner.ce_card(card, [local, config])
        return jornada_guest(frond, session, work, card)
    runner.ce_card(card, [binary, config])
    emu = runner.CeEmu(frond, session, work, extra=['--serial', 'modem'])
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
            result = card_log(emu, work)
        return result
    finally:
        emu.quit()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    runner.add_frond_options(parser)
    parser.add_argument('--case', choices=('raw', 'telnet', 'simultaneous', 'serial'), default='raw')
    parser.add_argument('--binary', type=pathlib.Path)
    platform = parser.add_mutually_exclusive_group()
    platform.add_argument('--jornada', action='store_true', help='use a Jornada 720 desktop session')
    platform.add_argument('--mobile', action='store_true', help='use a Windows Mobile Device Emulator session')
    args = parser.parse_args()
    frond, session = runner.frond_inputs(parser, args)
    mode = 9 if args.case == 'serial' else ('raw', 'telnet', 'simultaneous').index(args.case)
    if (args.mobile or args.jornada) and mode == 9:
        parser.error('the serial fixture needs the 360LX modem')
    target = 'mobile' if args.mobile else 'hpcarm' if args.jornada else 'ce'
    binary = (args.binary or pathlib.Path('build', target, 'ce-network-test.exe')).resolve()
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
            result = guest(frond, session, binary, run, ports or [0], mode, args.mobile, args.jornada)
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
