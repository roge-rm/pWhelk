#!/usr/bin/env python3
"""Check pWhelk's CAB in a private copy of the Frond 360LX fixture."""

import argparse
import importlib.util
import pathlib
import shutil
import tempfile
import time


def load_support():
    source = pathlib.Path(__file__).with_name('ssh-probe-frond.py')
    spec = importlib.util.spec_from_file_location('ssh_probe_frond', source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def check_install(runner, session, card):
    emu = runner.CeEmu(session=session)
    dark = runner.ce_dark
    workspace = lambda im: (im.size == (640, 240) and dark(im, (0, 0, 600, 22)) > 10000
                            and im.getpixel((113, 140)) < 64 and im.getpixel((112, 140)) > 191)
    row_box = (115, 70, 290, 87)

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
        empty = emu.until(workspace, 'pWhelk from Programs', 60)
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
        emu.until(lambda im: workspace(im) and dark(im, row_box) > dark(empty, row_box) + 60,
                  'retained connection after upgrade', 30)
        emu.shot('cab-retained-profile.png')
        emu.keys('enter')
        emu.until(lambda im: dark(im, (0, 55, 640, 180)) > 70000,
                  'terminal from the retained profile', 30)
        emu.shot('cab-terminal.png')
        emu.tap(25, 36)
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
    parser.add_argument('--cab', type=pathlib.Path, default=pathlib.Path('build/ce/pWhelk-ce-sh3.cab'))
    cab = parser.parse_args().cab.resolve()
    output = cab.parent
    session = pathlib.Path('/mnt/scratch/pMail/sessions/hp360lx/hp360lx.frond')
    with tempfile.TemporaryDirectory(prefix='cab-test-', dir=output) as directory:
        work = pathlib.Path(directory)
        runner = load_support().load_runner(pathlib.Path('../pMail'), work)
        first, second = work / 'setup.cab', work / 'upgrade.cab'
        for destination in (first, second):
            shutil.copyfile(cab, destination)
        card = work / 'card.img'
        runner.ce_card(card, [first, second])
        try:
            check_install(runner, session, card)
        finally:
            for name in ('cab-*.png', 'ce-fail.png'):
                for shot in work.glob(name):
                    shutil.copyfile(shot, output / shot.name)


if __name__ == '__main__':
    main()
