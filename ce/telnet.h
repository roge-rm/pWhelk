#ifndef PWHELK_TELNET_H
#define PWHELK_TELNET_H

typedef struct Telnet {
    int state;
    unsigned char verb;
    unsigned char option;
    unsigned char sub_first;
    unsigned char sub_size;
    unsigned char local_options;
    unsigned char remote_options;
    unsigned char after_cr;
    unsigned short columns, rows;
} Telnet;

typedef int (*TelnetReply)(void *context, const unsigned char *bytes, int count);

void telnet_reset(Telnet *telnet);
int telnet_size(Telnet *telnet, unsigned short columns, unsigned short rows,
                TelnetReply send_reply, void *context);
int telnet_remote_echo(const Telnet *telnet);

/* Compacts display data in place. Returns -1 if the reply could not be queued. */
int telnet_receive(Telnet *telnet, unsigned char *bytes, int count,
                   TelnetReply send_reply, void *context);

/* Encodes a complete write into a separate wire buffer. */
int telnet_encode(unsigned char *dest, int capacity,
                  const unsigned char *bytes, int count);

#endif
