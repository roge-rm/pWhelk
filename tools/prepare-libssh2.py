#!/usr/bin/env python3

import pathlib
import sys

source = pathlib.Path(sys.argv[1])
text = source.read_text()
text = text.replace('static mbedtls_entropy_context  _libssh2_mbedtls_entropy;\n', '')
text = text.replace('    mbedtls_entropy_init(&_libssh2_mbedtls_entropy);\n', '')
initialise = '    mbedtls_ctr_drbg_init(&_libssh2_mbedtls_ctr_drbg);\n'
if text.count(initialise) != 1:
    sys.exit('unexpected libssh2 CTR_DRBG initialization')
text = text.replace(initialise, initialise +
                    '    /* One-use host entropy, with a finite per-process request limit. */\n'
                    '    mbedtls_ctr_drbg_set_reseed_interval(&_libssh2_mbedtls_ctr_drbg, 1048576);\n')
text = text.replace('mbedtls_entropy_func,\n                                &_libssh2_mbedtls_entropy, NULL, 0);', 'ssh_ce_entropy, NULL, NULL, 0);\n    ssh_ce_seeded = ret == 0;')
text = text.replace('    mbedtls_entropy_free(&_libssh2_mbedtls_entropy);\n', '')
if 'ssh_ce_seeded = ret == 0' not in text or '_libssh2_mbedtls_entropy' in text:
    sys.exit('unexpected libssh2 Mbed TLS source')
pathlib.Path(sys.argv[2]).write_text(text)

# Forwarded channels, a jump host's included, wait with at most this much unread
# data. Shell and SFTP channels keep their own windows.
def forward_window(name, function, count):
    path = source.with_name(name)
    text = path.read_text()
    start = text.index('\n' + function)
    end = text.index('\n}\n', start)
    body = text[start:end]
    if body.count('LIBSSH2_CHANNEL_WINDOW_DEFAULT') != count:
        sys.exit(f'unexpected libssh2 forward window in {name}')
    path.write_text(text[:start] + body.replace('LIBSSH2_CHANNEL_WINDOW_DEFAULT', '65536') + text[end:])


forward_window('channel.c', 'channel_direct_tcpip(LIBSSH2_SESSION', 1)
forward_window('packet.c', 'packet_queue_listener(LIBSSH2_SESSION', 2)

source = source.with_name('misc.c')
text = source.read_text()
boundary = '    if(!session) {\n'
offset = text.index(boundary, text.index('int _libssh2_error_flags'))
text = text[:offset] + '    ssh_ce_error_trace(errcode, errmsg);\n' + text[offset:]
source.write_text(text)

source = source.with_name('session.c')
text = source.read_text()
text += '''
/* pWhelk has closed the underlying socket and replaced both I/O callbacks.
 * Discard an unfinished transport write before freeing channels and listeners. */
void ssh_ce_drop_pending(LIBSSH2_SESSION *session)
{
    LIBSSH2_CHANNEL *channel = _libssh2_list_first(&session->channels);

    session->packet.olen = 0;
    session->packet.readidx = session->packet.writeidx = 0;
    session->state &= ~(LIBSSH2_STATE_EXCHANGING_KEYS | LIBSSH2_STATE_KEX_ACTIVE);
    while(channel) {
        channel->write_state = libssh2_NB_state_idle;
        channel = _libssh2_list_next(&channel->node);
    }
}
'''
source.write_text(text)
