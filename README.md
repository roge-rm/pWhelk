# pWhelk

pWhelk is a port of [Whelk](https://github.com/roge-rm/Whelk) for Windows CE, Windows Mobile and Palm OS 5. It connects over SSH, Telnet and Raw TCP. The Windows builds also support serial consoles.

<img src="screenshots/connections.png" alt="Connection list and command bar in pWhelk" width="640">

[Quick start](#quick-start) · [Supported devices](#supported-devices) · [Install](#install) · [Connect](#connect) · [SSH](#ssh) · [Connection tools](#connection-tools) · [Passphrase](#passphrase) · [Screenshots](#screenshots) · [Build from source](#build-from-source)

## Quick start

1. Download the package for your device from the [PDA downloads page](https://hunke.ws/pda/#pwhelk) or [GitHub Releases](https://github.com/roge-rm/pWhelk/releases/latest).
2. [Install](#install) the Windows CAB or Palm PRC. The ZIPs include the tools to set up SSH.
3. On Windows, [save a connection](#connect), select it and press Enter. For SSH, [make a seed](#ssh) first. On Palm, follow the [Palm setup](#palm-os-5).

## Supported devices

| Platform | Device |
| --- | --- |
| Windows CE 2.0 (SH3) | HP 360LX |
| Handheld PC ARM | HP Jornada 720 and 728 (CE 3.0), 820 (CE 2.11) |
| Windows Mobile ARM | Pocket PC 2003 to Windows Mobile 6.5 with a touch screen |
| Palm OS 5 ARM | Palm T\|X |

I’ve run pWhelk in Frond on the 360LX, Jornada 720, 728 and 820, Windows Mobile 6 and 6.1 and Palm T|X. SSH login passed on the 360LX, Jornada 720, Windows Mobile 6 and Palm T|X. On the 728 and 820 I checked launching the app and saving connections. Other Windows Mobile versions still need testing.

## Install

### Palm OS 5

Install `pWhelk-os5.prc` with HotSync. For SSH, run `python3 palm-seed.py pWhelkSeed.pdb` from the extracted ZIP or `python3 tools/palm-seed.py pWhelkSeed.pdb` from the source on a trusted computer. Install that database once on one Palm and remove the transfer copy. Keep it out of backups. pWhelk updates the seed before connecting. After a restore, replace the database with a freshly generated one.

Choose SSH, Telnet or TCP, enter the host and port and tap Connect. For SSH, enter your username first. Compare the fingerprint with the one from the server administrator every time. Tap Accept if it matches, enter your password and tap Enter. Tap Close to disconnect.

Palm runs one session at a time. It supports SSH passwords of up to 95 ASCII characters. Saved profiles, the vault, key login, forwards, file transfers and serial connections are available on Windows only.

### Windows CE and Windows Mobile

Use the `sh3` CAB for the 360LX, `hpcarm` for the Jornadas and `mobile` for Pocket PC. The connection and file tools below are for the Windows builds.

Copy the CAB to the palmtop or its storage card and open it from Explorer. Accept the default installation folder, then launch pWhelk from Start > Programs. For an upgrade, close pWhelk before opening the new CAB. Windows Mobile may warn that the CAB was made for an older version.

If Remove Programs lists `pWhelk pWhelk` from an older CAB, remove that entry before installing the new CAB. Your saved connections stay in `\pWhelk`.

To run from a card, extract the ZIP on your computer and copy `pWhelk.exe` to the card. Open it from Explorer. The ZIP also has the SSH seed tool for your computer.

To remove the CAB installation, choose rmrf pWhelk in Control Panel > Remove Programs. Keep or remove `\pWhelk` separately. It contains your connection settings, saved SSH host keys and identity paths.

## Connect

Choose File > New Connection (Ctrl+N) to save a profile. File > Quick Connect (Ctrl+L) opens a one-off session. Select a saved connection and press Enter or double-tap it.

Connections and settings live in `\pWhelk`. The app keeps two generations of the profile file so it can load the previous one if a write is interrupted.

The current build opens up to four SSH, Telnet or Raw TCP sessions using hostnames or IPv4 addresses. Use Session > Connections to leave a session open and return to the connection list. Use the Sessions menu or Ctrl+Tab to switch between sessions. Session > Disconnect cancels a pending connection or closes an open one. Choose Session > Reconnect to open it again.

Windows Mobile uses Connection Manager. Tap the keyboard icon to type. The terminal has buttons for Ctrl, Esc, Tab and the arrow keys. Tap Ctrl before the key you want to send.

On a Handheld PC, if you already have a network connection, leave Dial entry blank. To dial from pWhelk, make the entry in Remote Networking and type its name under Options in the saved connection. pWhelk shares a dialled link between its sessions and hangs it up when the last one disconnects. A link already connected by Remote Networking stays up.

The terminal sends keys as you type. Telnet offers VT100 and reports the window size when requested. Set the Enter key's line ending under Options in the saved connection. Shift+Page Up and Shift+Page Down move through scrollback. Drag to select text, then use Edit > Copy or Ctrl+Shift+C. Paste up to 16,384 characters with Ctrl+Shift+V. Disconnecting cancels the rest of a paste.

## SSH

Create a fresh seed on a trusted computer with `python3 ssh-seed.py` from the portable ZIP, or `python3 tools/ssh-seed.py` from the source checkout. Copy `ssh-seed.bin` to `\pWhelk` on the palmtop, then remove the copy on your transfer media. pWhelk consumes and deletes the seed before starting its first SSH session each time it launches. Keep the seed out of backups and never restore or reuse one. If pWhelk reports that the seed is exhausted, close the app, copy a fresh seed and restart it.

Choose SSH and enter a username in the connection properties, or leave it blank to be prompted. Compare the SHA-256 fingerprint with the server's when pWhelk asks whether to trust a new host key. If the key changes, pWhelk will show both fingerprints and stop before login. Confirm the change separately, then remove the exact host record shown in the dialogue and reconnect to accept the replacement key.

Login supports passwords, keyboard-interactive prompts and passphrase-protected OpenSSH ECDSA P-256 keys. Generate a key with:

```sh
ssh-keygen -t ecdsa -b 256 -Z aes256-ctr
```

Set a passphrase. Copy the encrypted key and its corresponding `.pub` file to the palmtop, then enter the private key's path when prompted. Keys with more than 32 bcrypt rounds are refused, as unlocking one would take the palmtop over a minute. `ssh-keygen` uses 24 unless you pass `-a`. After a successful key login, pWhelk remembers the path for that username. Passwords, passphrases and key material are kept out of connection records.

The server needs ECDH P-256 and an ECDSA P-256 or RSA SHA-2 host key. The client offers ChaCha20-Poly1305 and AES-CTR with SHA-2 MACs.

## Connection tools

- **Edit > Find** searches the active terminal and retained scrollback one row at a time. **Find Previous** continues towards older matches. **Session > Start Log** writes incoming terminal bytes to a new file, including escape sequences. **Stop Log** closes it.
- Use **Edit > Save Snippet** to save a command by name. Write a placeholder as `{{name}}`. **Type Snippet** asks for a value once per placeholder and sends the result as text. Press Enter when it is ready to run. Use **Delete Snippet** to remove a saved snippet by name.
- Use the **Forwarding** menu in an SSH session to start one local or remote port forward or a SOCKS5 listener. Listeners request a loopback bind and handle one stream at a time. A remote forward takes a numeric IPv4 target on the palmtop's network. SOCKS5 supports unauthenticated IPv4 and hostname requests. The SSH server's forwarding policy still applies.
- Select a saved SSH connection and use **Connection > SSH Route** to set a single SSH jump host, SOCKS5 proxy or HTTP CONNECT proxy. Proxy settings use no authentication. pWhelk checks both SSH host keys when using a jump host. If you change the saved connection's name, host, username or port, set its route again.
- **Session > SSH Files** opens the SFTP window after login. Enter a folder path and choose **Open**. Double-tap a folder to open it. Select a file, choose **Download** and enter a new local file path. **Upload** asks for both paths. Transfers refuse to overwrite an existing file. Closing the window cancels a transfer. After a dropped connection, check the server for an incomplete upload before retrying.
- **File > Export Connection** writes the selected profile. The file contains its name, group, protocol, host, port and line ending. Usernames, dial entries, keys, passwords, SSH routes and host trust stay on the palmtop. **Import Connection** opens the profile editor for confirmation before saving a new connection.
- Choose **Serial**, enter the adapter's CE device name such as `COM1:` and set the baud rate, up to 115200. Serial uses 8N1 without hardware or software flow control. The adapter needs a CE 2.0 SH3 driver that exposes a COM port.

## Passphrase

Choose File > Passphrase... to protect your saved connections, SSH routes, host keys, identity paths and snippets. Setting or changing a passphrase needs a fresh SSH seed for this launch. You can unlock pWhelk without a seed.

Use a long passphrase you can keep somewhere safe. pWhelk asks for it each time you open the app. Close pWhelk to lock it again. Use File > Passphrase... to change it.

Back up the whole `\pWhelk` folder with pWhelk closed. Keep seed files out of the backup. You'll need the passphrase that was in use when the backup was made. Setting a passphrase deletes the old copies after encrypting them. It can't erase remnants in free space or copies in older backups.

Connection exports, session logs and files you download through SFTP are ordinary files. Keep SSH private key files encrypted with their own passphrases.

## Screenshots

| Jornada 720 | HP 360LX |
| --- | --- |
| <img src="screenshots/jornada.png" alt="New SSH connection on the Jornada 720" width="640"> | <img src="screenshots/360lx.png" alt="SSH profile on the 360LX" width="640"> |

| Jornada 728 | Jornada 820 |
| --- | --- |
| <img src="screenshots/jornada728.png" alt="New connection on a Jornada 728" width="640"> | <img src="screenshots/jornada820.png" alt="Saved profile on a Jornada 820" width="640"> |

| Windows Mobile 6 | Telnet and touch keys | Windows Mobile 6.1 |
| --- | --- | --- |
| <img src="screenshots/mobile.png" alt="Saved SSH connection" width="240"> | <img src="screenshots/mobile-terminal.png" alt="Telnet session with touch keys" width="240"> | <img src="screenshots/mobile-vga.png" alt="File menu on a VGA screen" width="240"> |

| Palm T&#124;X | Palm SSH session |
| --- | --- |
| <img src="screenshots/palm.png" alt="Connection settings" width="240"> | <img src="screenshots/palm-ssh.png" alt="Local SSH test in Frond" width="240"> |

| File menu | A Telnet session in Frond |
| --- | --- |
| <img src="screenshots/file-menu.png" alt="File menu in pWhelk" width="640"> | <img src="screenshots/telnet.png" alt="A Telnet session in Frond" width="640"> |

| An SSH session in Frond | The SFTP file list in Frond |
| --- | --- |
| <img src="screenshots/ssh.png" alt="An SSH session in Frond" width="640"> | <img src="screenshots/sftp.png" alt="The SFTP file list in Frond" width="640"> |

## Build from source

On Linux, install Wine with 32-bit support, GNU Make, GCC, Python 3, curl and 7-Zip. Set up the SH3 and ARM compilers and SDKs once.

### Build for Windows CE and Windows Mobile

```sh
heavy build make ce-toolchain
heavy build make
```

If your machine doesn't have `heavy`, run the commands from `make` onward. The setup downloads and checks the two eMbedded Visual Tools 3.0 disc images. It extracts the tools into pWhelk's Wine prefix. Set `CE_ISO_DIR` if you already have the images. The default cache is `~/.cache/pWhelk`, or `pWhelk` under `XDG_CACHE_HOME` when it's set. Set `CE_CACHE` to move the cache or `CE_PREFIX` to use an existing prefix with the same layout.

The build produces `build/ce/pWhelk.exe`. Copy it to the palmtop or its storage card and open it from Explorer.

The linker enters at `WinMain` in `ce/pwhelk.c`. The build downloads the pinned libssh2 and Mbed TLS source archives and verifies their SHA-256 hashes. It builds the CE runtime and both libraries from source. The import libraries use the HP 360LX ROM ordinals in `ce/coredll.def`, `ce/winsock.def` and `ce/commctrl.def`.

### Make the CAB and ZIP

```sh
heavy build make packages
```

This makes the CAB and portable ZIP in `build/ce`. The CAB uses CabWiz from the H/PC 2000 SDK.

For the ARM builds, add `CE_TARGET=hpcarm` or `CE_TARGET=mobile` to the make command. The packages go in `build/hpcarm` and `build/mobile`. Both ARM builds import functions by name.

### Build for Palm OS 5

Install prc-tools for 68k and ARM, PilRC and the Palm OS 4 SDK headers. Set `PALMOS` to the SDK include directory.

```sh
heavy build make -f palm.mk PALMOS=/path/to/sdk-4/include portable
```

The PRC in `build/os5` includes the 68k forms and an ARM module for the terminal, Telnet and SSH.

### Check and test

Run the PE header and import checks with `heavy build make check-ce`. The focused host targets are `test-telnet`, `test-profiles`, `test-terminal`, `test-advanced-tools` and `test-vault-crypto`.

For the Frond tests, save a 360LX session after the Windows CE setup wizard. Pass the `.frond` file with `--session` or set `PWHELK_FROND_SESSION`. If Frond isn't on your path, pass the executable with `--frond` or set `PWHELK_FROND`. The scripts use Pillow and mtools. The SSH fixtures also use OpenSSH server and `ssh-keygen`.

Build the networking test with `heavy build make ce-network-test`. Run `python3 tools/ce-network-frond.py --case raw` or use `--case telnet`. The tests use Frond's modem and loopback peers. The `--case simultaneous` option exercises two sockets on the same PPP link. Use `--case serial` for the emulated COM1 modem.

For the Jornada 720, build the test with `heavy build make CE_TARGET=hpcarm ce-network-test`. Run `python3 tools/ce-network-frond.py --jornada --case raw --session PATH` with a session saved at the desktop.

For Windows Mobile, build the test with `heavy build make CE_TARGET=mobile ce-network-test`. Run `python3 tools/ce-network-frond.py --mobile --case simultaneous --session PATH` with a Windows Mobile session set up for Wi-Fi.

Use `python3 tools/ssh-client-frond.py --tools` for SSH forwarding and SFTP, or `--route http`, `--route socks` and `--route jump` for the SSH route fixtures. Pass the same Frond and session options to these scripts.

For the 360LX key login checks, run `python3 tools/ssh-client-frond.py --rounds 24` or use `--rounds 32`. The test reports elapsed time in Frond from sending the passphrase to the result. Use `--rounds 100` to check the app refuses the key.
