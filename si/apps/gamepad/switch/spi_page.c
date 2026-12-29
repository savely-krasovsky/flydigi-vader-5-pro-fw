#include "apps/gamepad/switch/spi_page.h"
#include "apps/gamepad/switch/acknowledge.h"
#include "apps/gamepad/switch/reply.h"
#include "apps/gamepad/switch/session.h"
#include "apps/gamepad/state/flags.h"
#include <stdbool.h>

/* The controller has no such flash. Two of its pages are kept in RAM. */
enum {
    USER_PAGE = 0x8000,
    FACTORY_PAGE = 0x6000,
    FACTORY_READ_LAST = 0x60a8,
    FACTORY_WRITE_LAST = 0x60bf,
};

enum { FACTORY_DIRTY = 1u << 18 };

/* A request samples the transport once, before it saves the absolute
 * address and the byte count. */
typedef struct {
    bool usb;
    uint16_t address;
    uint8_t length;
    const uint8_t *frame;
} PageRequest;

enum {
    PAGE_LOW = offsetof(SwitchOutput, page.header.low),
    PAGE_HIGH = offsetof(SwitchOutput, page.header.high),
    PAGE_COUNT = offsetof(SwitchOutput, page.header.length),
    PAGE_VALUES = offsetof(SwitchOutput, page.values)
};

static PageRequest page_request(SwitchSession *session, const uint8_t *frame)
{
    bool usb = session->usb;
    unsigned prefix = usb ? 0 : SWITCH_ACL_PREFIX;

    /* The mailbox can be replaced between the low and high byte reads,
     * and again after the address is published but before the length. */
    const volatile uint8_t *bytes = frame + prefix;
    uint8_t low = bytes[PAGE_LOW];
    uint8_t high = bytes[PAGE_HIGH];
    uint16_t address = (uint16_t)(low | (high << 8));
    session->page.address = address;
    uint8_t length = bytes[PAGE_COUNT];
    session->page.length = length;
    return (PageRequest){usb, address, length, frame};
}

static const uint8_t *page_values(const PageRequest *page)
{
    return page->frame + PAGE_VALUES + (page->usb ? 0 : SWITCH_ACL_PREFIX);
}

static bool is_user_page(uint16_t address)
{
    return address >= USER_PAGE && address < USER_PAGE + sizeof(SwitchUser);
}

static bool is_factory_page(uint16_t address, uint16_t last)
{
    return address >= FACTORY_PAGE && address <= last;
}

static void page_header(SwitchSession *session, SwitchReplyPacket *packet, const PageRequest *page,
                        uint8_t operation)
{
    switch_reply_prepare(session, packet, &command_reply);
    SwitchReply *reply = &packet->reply;
    reply->ack = ACK_SPI;
    reply->command = operation;
    reply->page.header.low = (uint8_t)page->address;
    reply->page.header.high = (uint8_t)(page->address >> 8);
    reply->page.header.length = page->length;
}

static void page_reply(SwitchSession *session, SwitchReplyPacket *packet, const PageRequest *page)
{
    if (page->usb)
        switch_reply_usb(session, &packet->reply);
    else
        switch_reply_acl(packet);
}

static void read_page(SwitchSession *session, SwitchReplyPacket *packet, const PageRequest *page,
                      const void *base)
{
    page_header(session, packet, page, READ_SPI);
    const uint8_t *src = (const uint8_t *)base + (uint8_t)page->address;
    switch_copy_payload(packet->reply.page.values, src, page->length);
    switch_reply_sample(packet);
    page_reply(session, packet, page);
}

/* SI clears each reply byte immediately after writing its user value. */
static void save_user(uint8_t *dest, const uint8_t *bytes, uint8_t *reply, unsigned length)
{
    for (unsigned i = 0; i < length; i++) {
        dest[i] = bytes[i];
        reply[i] = 0;
    }
}

static void write_user(SwitchSession *session, SwitchReplyPacket *packet, const PageRequest *page)
{
    switch_reply_prepare(session, packet, &command_reply);
    SwitchReply *reply = &packet->reply;
    reply->ack = ACK_PLAIN;
    reply->command = WRITE_SPI;
    reply->page.header.low = 0;
    reply->page.header.high = 0;
    reply->page.header.length = 0;
    switch_reply_sample(packet);
    save_user((uint8_t *)&session->user + (uint8_t)page->address, page_values(page),
              reply->page.values, page->length);
    page_reply(session, packet, page);
}

static void write_factory(SwitchSession *session, SwitchReplyPacket *packet,
                          const PageRequest *page)
{
    page_header(session, packet, page, WRITE_SPI);
    switch_reply_sample(packet);
    switch_copy_payload((uint8_t *)&session->factory + (uint8_t)page->address, page_values(page),
                        page->length);
    page_reply(session, packet, page);
    link_flags_set(FACTORY_DIRTY);
}

void switch_read_page(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame)
{
    PageRequest page = page_request(session, frame);
    if (is_user_page(page.address))
        read_page(session, packet, &page, &session->user);
    else if (is_factory_page(page.address, FACTORY_READ_LAST))
        read_page(session, packet, &page, &session->factory);
    else
        switch_acknowledge(session);
}

void switch_write_page(SwitchSession *session, SwitchReplyPacket *packet, const uint8_t *frame)
{
    PageRequest page = page_request(session, frame);
    if (is_user_page(page.address))
        write_user(session, packet, &page);
    else if (is_factory_page(page.address, FACTORY_WRITE_LAST))
        write_factory(session, packet, &page);
    else
        switch_acknowledge(session);
}
