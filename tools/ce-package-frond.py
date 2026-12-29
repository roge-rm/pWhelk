#!/usr/bin/env python3
"""Check pWhelk's CAB in a private copy of the Frond 360LX fixture."""

import argparse
import pathlib
import shutil
import tempfile
import time

import frond_ce as runner


def check_install(frond, session, work, card):
    emu = runner.CeEmu(frond, session, work)
    dark = runner.ce_dark
    workspace = lambda im: (im.size == (640, 240) and dark(im, (0, 0, 275, 22)) > 350
                            and dark(im, (390, 5, 450, 20)) < 60
                            and im.getpixel((112, 140)) < 64 and im.getpixel((113, 140)) > 191)
    row_box = (115, 46, 290, 64)

    def wait_for_app(test, label):
        # Wake the 360LX without typing into the connection list.
        next_key = time.monotonic() + 8

        def ready(im):
            nonlocal next_key
            if test(im):
                return True
            if time.monotonic() >= next_key:
                emu.keys('shift')
                next_key = time.monotonic() + 8
            return False

        return emu.until(ready, label, 100)

    def start():
        emu.tap(22, 228)
        emu.until(lambda im: dark(im, (0, 120, 120, 212)) !=
                  dark(desktop, (0, 120, 120, 212)), 'Start menu', 20)

    def run(command):
        start()
        emu.keys('r')
        before = emu.until(lambda im: dark(im, (150, 26, 640, 210)) > 8000, 'Run dialog', 20)
        emu.keys(*runner.ce_typed(command), 'enter')
        return runner.ce_changed(emu, before, 'Run result')

    def programs():
        start()
        emu.keys('p')
        return runner.ce_quiet(emu, lambda im: dark(im, (150, 52, 480, 60)) > 300,
                               'Programs menu', 30)

    def dismiss_programs():
        emu.keys('esc', 'esc')
        emu.until(runner.ce_desktop, 'desktop', 30)

    def installed(im):
        return (dark(im, (172, 120, 468, 140)) > 4500 and dark(im, (165, 86, 475, 102)) < 20
                and dark(im, (165, 60, 475, 76)) > 300)

    def install(cab, reinstall=False):
        current = run(f'wceload "\\Storage Card\\{cab}"')
        if reinstall and not installed(current):
            emu.shot('cab-upgrade-prompt.png')
            # The existing-app prompt appears before the folder picker.
            if dark(current, (183, 69, 452, 89)) > 2500:
                emu.keys('enter')
                current = runner.ce_changed(emu, current, 'upgrade folder or completion')
        if not installed(current):
            emu.keys('enter')
        emu.until(installed, 'Setup Complete', 90)
        emu.shot('cab-upgraded.png' if reinstall else 'cab-installed.png')
        emu.keys('enter')
        emu.until(runner.ce_desktop, 'desktop after Setup', 30)

    try:
        desktop = emu.until(runner.ce_desktop, 'desktop', 90)
        emu.must('cf-insert', str(card))
        time.sleep(2)
        baseline = runner.ce_menu_sig(programs())
        dismiss_programs()

        install('setup.cab')
        if runner.ce_menu_sig(programs()) == baseline:
            raise RuntimeError('The CAB did not add a Programs shortcut')
        emu.keys('up', 'up', 'up')
        emu.shot('cab-shortcut.png')
        emu.keys('enter')
        empty = wait_for_app(workspace, 'pWhelk from Programs')
        emu.shot('cab-workspace.png')
        print('CAB installed and pWhelk opened from the keyboard.', flush=True)

        emu.keys('ctrl+n')
        emu.until(lambda im: not workspace(im) and dark(im, (158, 5, 470, 22)) > 3000,
                  'New Connection dialog', 30)
        emu.type('cab upgrade')
        emu.keys('tab', 'tab')
        emu.type('127.0.0.1')
        emu.keys('enter')
        emu.until(lambda im: workspace(im) and dark(im, row_box) > dark(empty, row_box) + 60,
                  'saved connection', 30)
        emu.tap(*runner.CE_X)
        emu.until(runner.ce_desktop, 'desktop before upgrade', 30)
        install('upgrade.cab', reinstall=True)
        run('"\\Program Files\\pWhelk\\pWhelk.exe"')
        wait_for_app(lambda im: workspace(im) and dark(im, row_box) > dark(empty, row_box) + 60,
                     'retained connection after upgrade')
        emu.shot('cab-retained-profile.png')
        emu.keys('enter')
        emu.until(lambda im: dark(im, (0, 55, 640, 180)) > 70000,
                  'terminal from the retained profile', 30)
        emu.shot('cab-terminal.png')
        emu.tap(25, 12)
        emu.keys('c')
        emu.until(workspace, 'workspace after returning from the terminal', 30)
        emu.tap(*runner.CE_X)
        emu.until(runner.ce_desktop, 'desktop before removal', 30)
        print('Reinstall retained the saved connection.', flush=True)

        start()
        emu.keys('s', 'c')
        runner.ce_quiet(emu, lambda im: dark(im, (0, 120, 80, 185)) > 300 and
                                       dark(im, (165, 118, 205, 150)) > 150 and
                                       dark(im, (240, 50, 290, 85)) > 150, 'Control Panel', 60)
        emu.tap(37, 135)
        emu.keys('enter')
        listed = runner.ce_quiet(emu, lambda im: dark(im, (92, 14, 548, 28)) > 3000,
                                 'Remove Programs', 60)
        emu.tap(400, 100)
        emu.tap(217, 183)
        runner.ce_quiet(emu, lambda im: dark(im, (150, 52, 480, 60)) > 1500,
                        'Remove confirmation', 30)
        emu.keys('y')
        runner.ce_quiet(emu, lambda im: dark(im, (150, 52, 480, 60)) < 100 and
                                       dark(im, (318, 92, 538, 192)) < dark(listed, (318, 92, 538, 192)),
                        'removed package', 60)
        emu.shot('cab-removed.png')
        emu.tap(538, 20)
        time.sleep(1)
        emu.tap(*runner.CE_X)
        emu.until(runner.ce_desktop, 'desktop after Control Panel', 30)
        if runner.ce_menu_sig(programs()) != baseline:
            raise RuntimeError('The Programs menu still differs after uninstall')
        dismiss_programs()
        if not runner.ce_cant_find(run('"\\Program Files\\pWhelk\\pWhelk.exe"')):
            raise RuntimeError('The executable is still installed')
        print('Uninstall removed the Programs shortcut and installed executable.', flush=True)
    finally:
        emu.quit()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    runner.add_frond_options(parser)
    parser.add_argument('--cab', type=pathlib.Path, default=pathlib.Path('build/ce/pWhelk-ce-sh3.cab'))
    args = parser.parse_args()
    frond, session = runner.frond_inputs(parser, args)
    cab = args.cab.resolve()
    output = cab.parent
    with tempfile.TemporaryDirectory(prefix='cab-test-', dir=output) as directory:
        work = pathlib.Path(directory)
        first, second = work / 'setup.cab', work / 'upgrade.cab'
        for destination in (first, second):
            shutil.copyfile(cab, destination)
        card = work / 'card.img'
        runner.ce_card(card, [first, second])
        try:
            check_install(frond, session, work, card)
        finally:
            for name in ('cab-*.png', 'ce-fail.png'):
                for shot in work.glob(name):
                    shutil.copyfile(shot, output / shot.name)


if __name__ == '__main__':
    main()
