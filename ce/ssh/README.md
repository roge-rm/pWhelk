# SH3 SSH handshake probe

Build with `heavy build make ssh-probe`. The probe uses libssh2 1.11.1 and the Mbed TLS 3.6.8 SH3 library from pMail. It uses pMail's C89 converter and its existing SH3 C and arithmetic runtime objects. Set `PMAIL` to point at a different pMail checkout that has a CE build. The make target checks the upstream libssh2 archive's SHA-256 before preparing it.

```sh
python3 tools/check-ce-pe.py build/ssh/ssh-probe.exe ce/coredll.def ce/winsock.def
python3 tools/ssh-probe-frond.py
```

The Frond test needs pMail's booted 360LX fixture, Frond and its modem support, OpenSSH server, ssh-keygen and mtools. It starts a private loopback listener with a disposable ECDSA key. The executable compares the SHA-256 of the verified server key to the public key supplied by the host fixture and ends before login. The script leaves the summary and emulator and server logs in `build/ssh` and deletes the test's card image, seed and host key.

The probe prompts for no credentials and uses no persistent SSH state. Its input record begins with the IPv4 address and port in network order, then a 32-byte SHA-256 host-key fingerprint and 64 random bytes from the harness OS. The final byte controls the Frond modem hookup. The device deletes the record before seeding CTR_DRBG and clears its copy of the seed. The harness creates a fresh record for every run. Keep this test harness separate from the application build. The application has its own one-use seed file. See the [SSH setup](../../README.md#ssh) for provisioning and backups. CE's timer and its undocumented Random export are excluded from the entropy pool.

The probe's key-file stubs fail closed. The application reads supported encrypted ECDSA keys into memory and uses libssh2’s memory-backed login. CE and Mbed TLS allocator shims in the probe report the peak blocks they allocate during the handshake. The figure excludes the stack, executable, TCP/IP, RAS and other system allocation.

The DRBG allows at most 1,048,576 generate requests from the single seed per launch. Mbed TLS asks for fresh entropy at the bound, and pWhelk closes SSH sessions and asks for a restart with a fresh seed. The bound is below the AES CTR_DRBG request maximum in Table 3. [NIST SP 800-90A Rev. 1](https://nvlpubs.nist.gov/nistpubs/SpecialPublications/NIST.SP.800-90Ar1.pdf#page=58) [Mbed TLS CTR_DRBG API](https://mbed-tls.readthedocs.io/projects/api/en/v3.6.6/api/file/ctr__drbg_8h/)

libssh2 1.11.1 is available under its BSD licence; the archive contains COPYING. [libssh2 release](https://github.com/libssh2/libssh2/releases/tag/libssh2-1.11.1)

## Frond result

The probe completed an SSH handshake and matched the pinned host key against OpenSSH 10.0p2 with its default algorithm policy. The 360LX guest reported 7,736 ms from handshake start to return and 86,164 bytes of peak tracked heap. This is an emulator result. The real palmtop timing still needs measurement.

The server negotiated `ecdh-sha2-nistp256`, `ecdsa-sha2-nistp256` and `chacha20-poly1305@openssh.com` in both directions, with the cipher's implicit MAC. The probe selected libssh2's ChaCha20-Poly1305 implementation. pWhelk also rebuilds the AES cipher objects from pMail’s pinned Mbed TLS source with CTR enabled for encrypted OpenSSH key files. An ECDSA P-256 host key works with this configuration. Servers that offer only Ed25519 remain outside this probe's coverage.

## Application transport test

Build with `heavy build make ce-network-test`. Run `python3 tools/ssh-client-frond.py` for the encrypted ECDSA login and shell test, or add `--changed` to check that a different host key ends the connection before authentication. Both use disposable keys, a fresh seed and OpenSSH on loopback. Summaries are in `build/ssh/client-result.txt` and `build/ssh/client-changed.txt`.
