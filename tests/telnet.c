#include <assert.h>
#include <string.h>

#include "telnet.h"

typedef struct {
    unsigned char bytes[80];
    int count;
} Buffer;

static int capture_reply(void *context, const unsigned char *bytes, int count)
{
    Buffer *reply = context;
    if (count > (int)sizeof(reply->bytes) - reply->count)
        return 0;
    memcpy(reply->bytes + reply->count, bytes, count);
    reply->count += count;
    return 1;
}

static void receive_fragment(Telnet *telnet, Buffer *display, Buffer *reply,
                             const unsigned char *wire, int size)
{
    unsigned char fragment[80];
    int count;

    assert(size <= (int)sizeof(fragment));
    memcpy(fragment, wire, size);
    count = telnet_receive(telnet, fragment, size, capture_reply, reply);
    assert(count >= 0);
    assert(capture_reply(display, fragment, count));
}

static void fragmented_receive(void)
{
    static const unsigned char wire[] = {
        'A', '\r', 255, 251, 1, 0,          /* WILL ECHO between CR and NUL */
        255, 251, 1, 255, 252, 1,           /* Duplicate WILL, then WONT */
        255, 251, 3, 255, 253, 3,           /* WILL and DO SGA */
        255, 253, 31, 255, 251, 0,          /* DO NAWS, WILL BINARY */
        255, 250, 24, 1, 255, 240,         /* TTYPE SEND before DO TTYPE */
        255, 253, 24,                      /* DO TTYPE */
        255, 250, 24, 1, 255, 255, 255, 240, /* TTYPE with extra data */
        255, 250, 24, 1, 255, 240,         /* TTYPE SEND */
        255, 254, 24,                      /* DONT TTYPE */
        255, 250, 24, 1, 255, 240,         /* TTYPE SEND after DONT */
        255, 241, 'B', 255, 255, '\r', '\n' /* NOP and escaped IAC */
    };
    static const unsigned char expected_display[] = {
        'A', '\r', 'B', 255, '\r', '\n'
    };
    static const unsigned char expected_reply[] = {
        255, 253, 1, 255, 254, 1,
        255, 253, 3, 255, 251, 3,
        255, 251, 31, 255, 250, 31, 0, 80, 0, 24, 255, 240, 255, 254, 0,
        255, 251, 24,
        255, 250, 24, 0, 'V', 'T', '1', '0', '0', 255, 240,
        255, 252, 24
    };
    Telnet telnet;
    Buffer display, reply;
    int chunk, position, remaining, length;

    for (chunk = 1; chunk <= (int)sizeof(wire); ++chunk) {
        telnet_reset(&telnet);
        display.count = reply.count = 0;
        for (position = 0; position < (int)sizeof(wire); position += length) {
            remaining = (int)sizeof(wire) - position;
            length = remaining < chunk ? remaining : chunk;
            receive_fragment(&telnet, &display, &reply, wire + position, length);
        }
        assert(display.count == sizeof(expected_display));
        assert(reply.count == sizeof(expected_reply));
        assert(memcmp(display.bytes, expected_display, sizeof(expected_display)) == 0);
        assert(memcmp(reply.bytes, expected_reply, sizeof(expected_reply)) == 0);
    }
}

static void terminal_size(void)
{
    static const unsigned char enable[] = {255, 253, 31};
    static const unsigned char disable[] = {255, 254, 31};
    static const unsigned char echo_on[] = {255, 251, 1};
    static const unsigned char echo_off[] = {255, 252, 1};
    static const unsigned char initial[] = {255, 251, 31, 255, 250, 31, 0, 91, 0, 16, 255, 240};
    static const unsigned char escaped[] = {255, 250, 31, 255, 255, 255, 255, 0, 255, 255, 255, 240};
    Telnet telnet;
    Buffer display, reply;

    telnet_reset(&telnet);
    display.count = reply.count = 0;
    assert(!telnet_remote_echo(&telnet));
    assert(telnet_size(&telnet, 91, 16, capture_reply, &reply));
    assert(reply.count == 0);
    receive_fragment(&telnet, &display, &reply, enable, sizeof enable);
    assert(reply.count == sizeof(initial));
    assert(!memcmp(reply.bytes, initial, sizeof(initial)));
    receive_fragment(&telnet, &display, &reply, enable, sizeof enable);
    assert(reply.count == sizeof(initial));
    reply.count = sizeof(reply.bytes);
    assert(!telnet_size(&telnet, 65535, 255, capture_reply, &reply));
    reply.count = 0;
    assert(telnet_size(&telnet, 65535, 255, capture_reply, &reply));
    assert(reply.count == sizeof(escaped));
    assert(!memcmp(reply.bytes, escaped, sizeof(escaped)));
    receive_fragment(&telnet, &display, &reply, disable, sizeof disable);
    reply.count = 0;
    assert(telnet_size(&telnet, 80, 24, capture_reply, &reply));
    assert(reply.count == 0);
    receive_fragment(&telnet, &display, &reply, echo_on, sizeof echo_on);
    assert(telnet_remote_echo(&telnet));
    receive_fragment(&telnet, &display, &reply, echo_off, sizeof echo_off);
    assert(!telnet_remote_echo(&telnet));
}

static void full_reply_queue(void)
{
    Telnet telnet;
    Buffer reply;
    unsigned char wire[] = {255, 251, 1};

    telnet_reset(&telnet);
    reply.count = sizeof(reply.bytes) - 2;
    assert(telnet_receive(&telnet, wire, sizeof(wire), capture_reply, &reply) == -1);
}

static void encode(void)
{
    static const unsigned char input[] = {'\r', 'A', 255, '\r', '\n', '\r'};
    static const unsigned char expected[] = {'\r', 0, 'A', 255, 255, '\r', '\n', '\r', 0};
    unsigned char wire[sizeof(expected)];

    assert(telnet_encode(wire, sizeof(wire) - 1, input, sizeof(input)) == -1);
    assert(telnet_encode(wire, sizeof(wire), input, sizeof(input)) == sizeof(expected));
    assert(memcmp(wire, expected, sizeof(expected)) == 0);
}

int main(void)
{
    fragmented_receive();
    terminal_size();
    full_reply_queue();
    encode();
    return 0;
}
