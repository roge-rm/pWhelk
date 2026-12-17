#include "telnet.h"

enum {
    DATA, COMMAND, NEGOTIATE, SUB_OPTION, SUB_DATA, SUB_COMMAND
};

enum {
    SGA_ENABLED = 1, TTYPE_ENABLED = 2, ECHO_ENABLED = 4, NAWS_ENABLED = 8
};

enum {
    IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251,
    SB = 250, SE = 240,
    ECHO = 1, SGA = 3, TTYPE = 24, NAWS = 31,
    TTYPE_IS = 0, TTYPE_SEND = 1
};

void telnet_reset(Telnet *telnet)
{
    telnet->state = DATA;
    telnet->verb = 0;
    telnet->option = 0;
    telnet->sub_first = 0;
    telnet->sub_size = 0;
    telnet->local_options = 0;
    telnet->remote_options = 0;
    telnet->after_cr = 0;
    telnet->columns = 80;
    telnet->rows = 24;
}

static int send_size(unsigned short columns, unsigned short rows,
                     TelnetReply send_reply, void *context)
{
    unsigned char size[4], wire[13];
    int index, count = 3;

    size[0] = (unsigned char)(columns >> 8);
    size[1] = (unsigned char)columns;
    size[2] = (unsigned char)(rows >> 8);
    size[3] = (unsigned char)rows;
    wire[0] = IAC;
    wire[1] = SB;
    wire[2] = NAWS;
    for (index = 0; index < 4; ++index) {
        wire[count++] = size[index];
        if (size[index] == IAC)
            wire[count++] = IAC;
    }
    wire[count++] = IAC;
    wire[count++] = SE;
    return send_reply(context, wire, count);
}

int telnet_size(Telnet *telnet, unsigned short columns, unsigned short rows,
                TelnetReply send_reply, void *context)
{
    if (telnet->columns == columns && telnet->rows == rows)
        return 1;
    if ((telnet->local_options & NAWS_ENABLED) &&
        !send_size(columns, rows, send_reply, context))
        return 0;
    telnet->columns = columns;
    telnet->rows = rows;
    return 1;
}

int telnet_remote_echo(const Telnet *telnet)
{
    return (telnet->remote_options & ECHO_ENABLED) != 0;
}

static int negotiate(Telnet *telnet, unsigned char option,
                     TelnetReply send_reply, void *context)
{
    unsigned char *options;
    unsigned char mask = 0;
    unsigned char reply[3];
    int local = telnet->verb == DO || telnet->verb == DONT;
    int enable = telnet->verb == DO || telnet->verb == WILL;

    options = local ? &telnet->local_options : &telnet->remote_options;
    if (option == SGA)
        mask = SGA_ENABLED;
    else if (local && option == TTYPE)
        mask = TTYPE_ENABLED;
    else if (local && option == NAWS)
        mask = NAWS_ENABLED;
    else if (!local && option == ECHO)
        mask = ECHO_ENABLED;

    if (enable && mask && (*options & mask))
        return 1;
    if (!enable && !(*options & mask))
        return 1;

    reply[0] = IAC;
    reply[2] = option;
    if (enable && mask) {
        *options |= mask;
        reply[1] = local ? WILL : DO;
    } else {
        *options &= (unsigned char)~mask;
        reply[1] = local ? WONT : DONT;
    }
    if (!send_reply(context, reply, sizeof(reply)))
        return 0;
    return !(enable && local && option == NAWS) ||
        send_size(telnet->columns, telnet->rows, send_reply, context);
}

static void sub_byte(Telnet *telnet, unsigned char byte)
{
    if (!telnet->sub_size)
        telnet->sub_first = byte;
    if (telnet->sub_size < 2)
        ++telnet->sub_size;
}

static void display_byte(Telnet *telnet, unsigned char *bytes, int *used,
                         unsigned char byte)
{
    if (!telnet->after_cr || byte != 0)
        bytes[(*used)++] = byte;
    telnet->after_cr = byte == '\r';
}

int telnet_receive(Telnet *telnet, unsigned char *bytes, int count,
                   TelnetReply send_reply, void *context)
{
    static const unsigned char terminal_type[] = {
        IAC, SB, TTYPE, TTYPE_IS, 'V', 'T', '1', '0', '0', IAC, SE
    };
    int read;
    int used = 0;

    for (read = 0; read < count; ++read) {
        unsigned char byte = bytes[read];
        switch (telnet->state) {
        case DATA:
            if (byte == IAC)
                telnet->state = COMMAND;
            else
                display_byte(telnet, bytes, &used, byte);
            break;
        case COMMAND:
            telnet->state = DATA;
            if (byte == IAC) {
                display_byte(telnet, bytes, &used, byte);
            } else if (byte >= WILL && byte <= DONT) {
                telnet->verb = byte;
                telnet->state = NEGOTIATE;
            } else if (byte == SB) {
                telnet->state = SUB_OPTION;
            }
            break;
        case NEGOTIATE:
            telnet->state = DATA;
            if (!negotiate(telnet, byte, send_reply, context))
                return -1;
            break;
        case SUB_OPTION:
            telnet->option = byte;
            telnet->sub_size = 0;
            telnet->state = SUB_DATA;
            break;
        case SUB_DATA:
            if (byte == IAC)
                telnet->state = SUB_COMMAND;
            else
                sub_byte(telnet, byte);
            break;
        case SUB_COMMAND:
            telnet->state = SUB_DATA;
            if (byte == SE) {
                telnet->state = DATA;
                if (telnet->option == TTYPE && (telnet->local_options & TTYPE_ENABLED) &&
                    telnet->sub_size == 1 && telnet->sub_first == TTYPE_SEND &&
                    !send_reply(context, terminal_type, sizeof(terminal_type)))
                    return -1;
            } else if (byte == IAC)
                sub_byte(telnet, byte);
            else
                telnet->sub_size = 2;
            break;
        }
    }
    return used;
}

int telnet_encode(unsigned char *dest, int capacity,
                  const unsigned char *bytes, int count)
{
    int read;
    int used = 0;

    for (read = 0; read < count; ++read) {
        unsigned char byte = bytes[read];
        int bare_cr = byte == '\r' && (read + 1 == count || bytes[read + 1] != '\n');
        int escape = byte == IAC || bare_cr;
        if (capacity - used < 1 + escape)
            return -1;
        dest[used++] = byte;
        if (escape)
            dest[used++] = bare_cr ? 0 : IAC;
    }
    return used;
}
