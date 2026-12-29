"""Drive a saved HP 360LX session in Frond for the pWhelk tests.

The CE replay and screen helpers are adapted from pMail's GPL-3.0
tools/frond-run.py (https://github.com/roge-rm/pMail).
"""

import os
import pathlib
import shutil
import signal
import socket
import struct
import subprocess
import sys
import time


def add_frond_options(parser):
    parser.add_argument('--frond', default=os.environ.get('PWHELK_FROND', 'frond'),
                        help='Frond executable (default: PWHELK_FROND or frond on PATH)')
    parser.add_argument('--session', type=pathlib.Path, default=os.environ.get('PWHELK_FROND_SESSION'),
                        help='saved Windows CE .frond session (default: PWHELK_FROND_SESSION)')


def frond_inputs(parser, args):
    if args.session is None or not args.session.is_file():
        parser.error('provide a saved Windows CE .frond file with --session or PWHELK_FROND_SESSION')
    executable = shutil.which(args.frond)
    if executable is None:
        parser.error('provide the Frond executable with --frond or PWHELK_FROND')
    return pathlib.Path(executable).resolve(), args.session.resolve()


class CeEmu:
    """A Windows CE guest in a private work folder, driven through its Frond control socket."""

    def __init__(self, frond, session, run, extra=(), uncapped=True):
        self.run = run
        self.dir = run / 'ce'
        self.dir.mkdir()
        work = self.dir / 'session'
        work.mkdir()
        sockpath = self.dir / 'ctl.sock'
        env = {**os.environ, 'SDL_VIDEODRIVER': 'dummy', 'SDL_AUDIODRIVER': 'dummy'}
        cmd = [str(frond), str(session), '--work-folder', str(work),
               '--window-hidden', '--no-sound', *(['--speed', 'uncapped'] if uncapped else []),
               '--desktop-socket', str(sockpath), *extra]
        if shutil.which('heavy'):
            cmd = ['heavy', 'emulator', *cmd]
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
            listener.bind(str(sockpath))
            listener.listen(1)
            listener.settimeout(1)
            with (self.dir / 'frond.log').open('w') as log:
                self.process = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=log,
                                                stderr=subprocess.STDOUT, env=env, start_new_session=True)
            try:
                deadline = time.monotonic() + 3600
                while time.monotonic() < deadline:
                    try:
                        self.socket, _ = listener.accept()
                        break
                    except TimeoutError:
                        if self.process.poll() is not None:
                            raise RuntimeError(f'Frond exited on startup, see {self.dir / "frond.log"}')
                else:
                    raise TimeoutError(f'Frond did not connect, see {self.dir / "frond.log"}')
            except BaseException:
                self.stop()
                raise
            finally:
                sockpath.unlink(missing_ok=True)
        self.buffer = b''
        self.request_id = 0

    def stop(self):
        if self.process.poll() is not None:
            return
        try:
            os.killpg(self.process.pid, signal.SIGTERM)
            self.process.wait(timeout=15)
        except ProcessLookupError:
            self.process.wait()
        except subprocess.TimeoutExpired:
            os.killpg(self.process.pid, signal.SIGKILL)
            self.process.wait()

    def quit(self):
        try:
            self.req('quit', timeout=15)
            self.process.wait(timeout=15)
        except (OSError, EOFError, subprocess.TimeoutExpired):
            self.stop()
        finally:
            self.socket.close()

    def line(self):
        while b'\n' not in self.buffer:
            block = self.socket.recv(65536)
            if not block:
                raise EOFError('Frond closed the control socket')
            self.buffer += block
        line, self.buffer = self.buffer.split(b'\n', 1)
        return line.decode().split('\t')

    def req(self, command, argument='', timeout=120):
        self.request_id += 1
        self.socket.settimeout(timeout)
        self.socket.sendall(f'{self.request_id}\t{command}\t{argument.encode().hex()}\n'.encode())
        while True:
            fields = self.line()
            if fields[0] == str(self.request_id):
                message = bytes.fromhex(fields[3]).decode(errors='replace') if len(fields) > 3 else ''
                return fields[1] == 'ok', fields[2], message

    def must(self, command, argument=''):
        for _ in range(60):
            ok, code, message = self.req(command, argument)
            if ok:
                return message
            if code not in ('not-ready', 'asleep', 'busy'):
                break
            time.sleep(2)
        sys.exit(f'{command} {argument}: {code} {message}')

    def snap(self, path):
        path.unlink(missing_ok=True)
        self.replay([f'0 snapshot "{path}"'])
        for _ in range(200):
            if path.is_file() and path.stat().st_size:
                time.sleep(0.2)
                return path
            time.sleep(0.05)
        sys.exit(f'no screenshot {path}')

    def shot(self, name):
        print('screenshot', self.snap(self.run / name))

    def replay(self, lines):
        """Loads a replay and waits for it to finish."""
        path = self.dir / 'ce.replay'
        path.write_text('\n'.join(lines) + '\n')
        self.must('input-replay', str(path))
        for _ in range(1200):
            ok, state, _ = self.req('replay-state')
            if state in ('finished', 'paused'):
                return
            time.sleep(0.05)
        sys.exit('ce: a replay never finished')

    def tap(self, x, y, hold=150):
        self.replay([f'0 pen-down {x} {y}', f'{hold} pen-up'])

    def keys(self, *chords):
        """Each chord is a key name, or names joined with + pressed together."""
        lines, at = [], 0
        for chord in chords:
            names = chord.split('+') if chord != '+' else [chord]
            for n in names:
                lines.append(f'{at} key-down {ce_key(n)}')
                at += 40
            at += 80
            for n in reversed(names):
                lines.append(f'{at} key-up {ce_key(n)}')
                at += 40
            at += 150
        self.replay(lines)

    def type(self, text):
        self.keys(*ce_typed(text))

    def frame(self):
        from PIL import Image
        return Image.open(self.snap(self.dir / 'frame.png')).convert('L')

    def until(self, test, what, timeout=240):
        """Snaps the screen until test(frame) holds; returns that frame."""
        end = time.monotonic() + timeout
        while True:
            im = self.frame()
            if test(im):
                return im
            if time.monotonic() > end:
                shutil.copy2(self.dir / 'frame.png', self.run / 'ce-fail.png')
                sys.exit(f'ce: no {what} after {timeout} s, see {self.run / "ce-fail.png"}')
            time.sleep(0.5)

    def settle(self, test, what, timeout, key):
        """Like until, but test must hold and key(frame) stay the same over three snaps
        in a row, so a page that's still drawing isn't taken."""
        seen = []

        def still(im):
            seen.append(key(im) if test(im) else None)
            return len(seen) >= 3 and seen[-1] is not None and seen[-1] == seen[-2] == seen[-3]
        return self.until(still, what, timeout)


CE_X = (627, 12)                 # the command bar's X


CE_KEYS = ['esc', '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', 'bksp', '`', 'q', 'w', 'e',
           'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\\', 'tab', 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k',
           'l', ';', "'", 'enter', 'shift', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 'up', 'rshift',
           'ctrl', 'win', 'alt', 'f10', 'space', 'ralt', 'del', 'left', 'down', 'right']


CE_SHIFTED = {'@': 'shift+2', '_': 'shift+-', '"': "shift+'", ':': 'shift+;', '!': 'shift+1', '+': 'shift+='}


def ce_key(name):
    i = CE_KEYS.index(name)
    return 17 + i if i < 50 else 78 + i - 50


def ce_typed(text):
    """Key chords for text on the 360LX keyboard."""
    out = []
    for c in text:
        if c in CE_SHIFTED:
            out.append(CE_SHIFTED[c])
        elif c == ' ':
            out.append('space')
        elif c.isupper():
            out.append('shift+' + c.lower())
        else:
            out.append(c)
    return out


def ce_dark(im, box):
    """Pixels under 64 in box (x0, y0, x1, y1) of a grey frame."""
    return sum(im.crop(box).histogram()[:64])


def ce_desktop(im):
    """The desktop: taskbar with Start, the Windows CE logo and icons, nothing open."""
    return (ce_dark(im, (0, 214, 56, 240)) > 200 and ce_dark(im, (0, 211, 640, 214)) < 100
            and 2500 < ce_dark(im, (150, 26, 640, 210)) < 3200)


def ce_card(path, files):
    """A 16 MiB CompactFlash image: an MBR and one FAT16 partition at 1 MiB holding files."""
    sectors = 16 << 11
    with open(path, 'wb') as f:
        f.truncate(sectors * 512)
        mbr = bytearray(512)
        mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\x00\x02\x00', 6, b'\xfe\xff\xff', 2048, sectors - 2048)
        mbr[510:512] = b'\x55\xaa'
        f.write(mbr)
    subprocess.run(['mformat', '-i', f'{path}@@1M', '-v', 'PWHELK', '::'], check=True)
    subprocess.run(['mcopy', '-i', f'{path}@@1M', *map(str, files), '::/'], check=True)


def ce_sig(im):
    """Dark pixels in eight bands down the screen, to see a screen change."""
    return tuple(ce_dark(im, (0, y, 640, y + 27)) for y in range(0, 216, 27))


def ce_quiet(emu, test, what, timeout=120):
    """Until test holds and the screen holds still over three snaps, but for a
    blinking caret or a ticking clock (under 60 pixels)."""
    seen = []

    def still(im):
        seen.append(ce_sig(im) if test(im) else None)
        last = seen[-3:]
        return (len(last) == 3 and None not in last
                and all(sum(abs(a - b) for a, b in zip(last[0], x)) < 60 for x in last[1:]))
    return emu.until(still, what, timeout)


def ce_changed(emu, before, what, timeout=60):
    """Until the screen differs from before and holds still."""
    sig = ce_sig(before)
    return ce_quiet(emu, lambda im: sum(abs(a - b) for a, b in zip(ce_sig(im), sig)) >= 60, what, timeout)


def ce_cant_find(im):
    """The shell's "Can't find" box over the Run dialog: its black caption mid-screen."""
    return ce_dark(im, (95, 70, 540, 80)) > 3000


def ce_menu_sig(im):
    """The Start menu and its Programs submenu, by rows."""
    return tuple(ce_dark(im, (0, y, 300, y + 4)) for y in range(0, 212, 4))
