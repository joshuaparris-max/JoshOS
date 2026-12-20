#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/net.h"
#include "../src/net_dhcp.h"
#include "../src/net_proto.h"
#include "../src/net_stack.h"

#define CAPTURE_FRAMES 64u
#define DHCP_HEADER_BYTES 240u

static const uint8_t our_mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
static const uint8_t server_mac[6] = {0x52, 0x55, 0x0a, 0x00, 0x02, 0x02};
static const uint8_t zero_ip[4] = {0, 0, 0, 0};
static const uint8_t broadcast_ip[4] = {255, 255, 255, 255};
static const uint8_t broadcast_mac[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static const uint8_t server_ip[4] = {10, 0, 2, 2};
static const uint8_t offered_ip[4] = {10, 0, 2, 50};
static const uint8_t netmask[4] = {255, 255, 255, 0};
static const uint8_t gateway[4] = {10, 0, 2, 2};

typedef struct {
    unsigned calls;
    uint8_t frame[CAPTURE_FRAMES][JOSH_NET_MAX_FRAME];
    size_t length[CAPTURE_FRAMES];
} capture_t;

static capture_t capture;
static uint32_t device_id;

typedef struct {
    uint8_t eth_destination[6];
    uint8_t eth_source[6];
    uint8_t ip_source[4];
    uint8_t ip_destination[4];
    uint16_t source_port;
    uint16_t destination_port;
    uint32_t xid;
    uint8_t message_type;
    uint8_t requested_ip[4];
    uint8_t server_id[4];
    int has_requested_ip;
    int has_server_id;
} dhcp_message_t;

static void put32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

static uint32_t read32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static net_status_t capture_transmit(void *context,
                                     const uint8_t *frame,
                                     size_t length) {
    capture_t *sink = context;
    unsigned index = sink->calls++;
    if (index < CAPTURE_FRAMES) {
        assert(length <= JOSH_NET_MAX_FRAME);
        memcpy(sink->frame[index], frame, length);
        sink->length[index] = length;
    }
    return NET_OK;
}

static int parse_dhcp_message(const uint8_t *frame,
                              size_t length,
                              dhcp_message_t *out) {
    josh_eth_frame_t ethernet;
    josh_ipv4_packet_t packet;
    josh_udp_packet_t udp;
    if (josh_eth_parse(frame, length, &ethernet) != JOSH_NET_OK) return 0;
    if (ethernet.ethertype != JOSH_NET_ETHERTYPE_IPV4) return 0;
    if (josh_ipv4_parse(
            ethernet.payload, ethernet.payload_length, &packet) != JOSH_NET_OK) {
        return 0;
    }
    if (packet.protocol != JOSH_NET_IP_UDP) return 0;
    if (josh_udp_parse(
            packet.payload, packet.payload_length, &udp) != JOSH_NET_OK) {
        return 0;
    }
    if (udp.payload_length < DHCP_HEADER_BYTES) return 0;

    const uint8_t *dhcp = udp.payload;
    if (dhcp[0] != 1 || read32(dhcp + 236) != UINT32_C(0x63825363)) return 0;

    memset(out, 0, sizeof(*out));
    memcpy(out->eth_destination, ethernet.destination, 6);
    memcpy(out->eth_source, ethernet.source, 6);
    memcpy(out->ip_source, packet.source, 4);
    memcpy(out->ip_destination, packet.destination, 4);
    out->source_port = udp.source_port;
    out->destination_port = udp.destination_port;
    out->xid = read32(dhcp + 4);

    size_t offset = DHCP_HEADER_BYTES;
    while (offset < udp.payload_length) {
        uint8_t code = dhcp[offset++];
        if (code == 0) continue;
        if (code == 255) break;
        if (offset >= udp.payload_length) return 0;
        uint8_t option_length = dhcp[offset++];
        if ((size_t)option_length > udp.payload_length - offset) return 0;
        const uint8_t *value = dhcp + offset;
        if (code == 53 && option_length == 1) {
            out->message_type = value[0];
        } else if (code == 50 && option_length == 4) {
            memcpy(out->requested_ip, value, 4);
            out->has_requested_ip = 1;
        } else if (code == 54 && option_length == 4) {
            memcpy(out->server_id, value, 4);
            out->has_server_id = 1;
        }
        offset += option_length;
    }
    return out->message_type != 0;
}

static size_t build_dhcp_server_frame(uint8_t *frame,
                                      size_t capacity,
                                      uint32_t xid,
                                      uint8_t message_type,
                                      const uint8_t offered[4],
                                      const uint8_t mask[4],
                                      const uint8_t router[4],
                                      uint32_t lease_seconds) {
    uint8_t dhcp[300];
    memset(dhcp, 0, sizeof(dhcp));
    dhcp[0] = 2;
    dhcp[1] = 1;
    dhcp[2] = 6;
    put32(dhcp + 4, xid);
    dhcp[10] = 0x80;
    memcpy(dhcp + 16, offered, 4);
    memcpy(dhcp + 28, our_mac, 6);
    put32(dhcp + 236, UINT32_C(0x63825363));

    size_t offset = DHCP_HEADER_BYTES;
    dhcp[offset++] = 53;
    dhcp[offset++] = 1;
    dhcp[offset++] = message_type;
    dhcp[offset++] = 54;
    dhcp[offset++] = 4;
    memcpy(dhcp + offset, server_ip, 4);
    offset += 4;
    dhcp[offset++] = 1;
    dhcp[offset++] = 4;
    memcpy(dhcp + offset, mask, 4);
    offset += 4;
    dhcp[offset++] = 3;
    dhcp[offset++] = 4;
    memcpy(dhcp + offset, router, 4);
    offset += 4;
    dhcp[offset++] = 51;
    dhcp[offset++] = 4;
    put32(dhcp + offset, lease_seconds);
    offset += 4;
    dhcp[offset++] = 255;

    uint8_t segment[400];
    size_t segment_length = josh_udp_build_ipv4(
        segment, sizeof(segment), server_ip, broadcast_ip,
        67, 68, dhcp, offset);
    assert(segment_length != 0);

    uint8_t packet[450];
    size_t packet_length = josh_ipv4_build(
        packet, sizeof(packet), JOSH_NET_IP_UDP, 64, 0x3333,
        server_ip, broadcast_ip, segment, segment_length);
    assert(packet_length != 0);

    size_t frame_length = josh_eth_build(
        frame, capacity, broadcast_mac, server_mac,
        JOSH_NET_ETHERTYPE_IPV4, packet, packet_length);
    assert(frame_length != 0);
    return frame_length;
}

static void inject_offer(uint32_t xid) {
    uint8_t frame[600];
    size_t length = build_dhcp_server_frame(
        frame, sizeof(frame), xid, 2, offered_ip, netmask, gateway, 8);
    assert(net_receive(device_id, frame, length) == NET_OK);
}

static void inject_ack(uint32_t xid, uint32_t lease_seconds) {
    uint8_t frame[600];
    size_t length = build_dhcp_server_frame(
        frame, sizeof(frame), xid, 5, offered_ip, netmask, gateway,
        lease_seconds);
    assert(net_receive(device_id, frame, length) == NET_OK);
}

static void inject_arp_reply(const uint8_t mac[6], const uint8_t ip[4]) {
    uint8_t arp[28];
    assert(josh_arp_build_ethernet_ipv4(
        arp, sizeof(arp), 2, mac, ip, our_mac, offered_ip) == sizeof(arp));

    uint8_t frame[64];
    size_t length = josh_eth_build(
        frame, sizeof(frame), our_mac, mac, JOSH_NET_ETHERTYPE_ARP,
        arp, sizeof(arp));
    assert(length != 0);
    assert(net_receive(device_id, frame, length) == NET_OK);
}

static uint32_t setup_dhcp(void) {
    net_init();
    memset(&capture, 0, sizeof(capture));

    net_device_config_t config;
    memset(&config, 0, sizeof(config));
    strcpy(config.name, "test0");
    memcpy(config.mac, our_mac, 6);
    config.mtu = 1500;
    config.context = &capture;
    config.transmit = capture_transmit;
    assert(net_register_device(&config, &device_id) == NET_OK);

    net_stack_init();
    net_dhcp_init();
    assert(net_dhcp_start(device_id, our_mac, 0) == NET_STACK_OK);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 1);

    dhcp_message_t discover;
    assert(parse_dhcp_message(capture.frame[0], capture.length[0], &discover));
    assert(discover.message_type == 1);
    assert(discover.source_port == 68);
    assert(discover.destination_port == 67);
    assert(memcmp(discover.ip_source, zero_ip, 4) == 0);
    assert(memcmp(discover.ip_destination, broadcast_ip, 4) == 0);
    return discover.xid;
}

static void test_dhcp_acquire(void) {
    uint32_t xid = setup_dhcp();

    inject_offer(xid);
    assert(net_dhcp_state() == NET_DHCP_REQUESTING);
    assert(capture.calls == 2);

    dhcp_message_t request;
    assert(parse_dhcp_message(capture.frame[1], capture.length[1], &request));
    assert(request.message_type == 3);
    assert(request.xid == xid);
    assert(request.source_port == 68);
    assert(request.destination_port == 67);
    assert(memcmp(request.ip_source, zero_ip, 4) == 0);
    assert(memcmp(request.ip_destination, broadcast_ip, 4) == 0);
    assert(request.has_requested_ip);
    assert(memcmp(request.requested_ip, offered_ip, 4) == 0);
    assert(request.has_server_id);
    assert(memcmp(request.server_id, server_ip, 4) == 0);

    uint8_t wrong_ack[600];
    size_t wrong_length = build_dhcp_server_frame(
        wrong_ack, sizeof(wrong_ack), xid, 5, gateway, netmask, gateway, 8);
    assert(net_receive(device_id, wrong_ack, wrong_length) == NET_OK);
    assert(net_dhcp_state() == NET_DHCP_REQUESTING);
    assert(net_dhcp_lease() == 0);

    inject_ack(xid, 8);
    assert(net_dhcp_state() == NET_DHCP_BOUND);
    const net_dhcp_lease_t *lease = net_dhcp_lease();
    assert(lease != 0);
    assert(memcmp(lease->address, offered_ip, 4) == 0);
    assert(memcmp(lease->netmask, netmask, 4) == 0);
    assert(memcmp(lease->gateway, gateway, 4) == 0);
    assert(memcmp(lease->server, server_ip, 4) == 0);
    assert(lease->lease_seconds == 8);

    const net_interface_t *interface = net_stack_interface();
    assert(interface != 0);
    assert(memcmp(interface->ip, offered_ip, 4) == 0);
    assert(memcmp(interface->netmask, netmask, 4) == 0);
    assert(memcmp(interface->gateway, gateway, 4) == 0);
}

static void test_dhcp_discover_timeout(void) {
    setup_dhcp();
    net_dhcp_poll(999);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 1);

    net_dhcp_poll(1000);
    net_dhcp_poll(2000);
    net_dhcp_poll(3000);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 4);

    net_dhcp_poll(4000);
    assert(net_dhcp_state() == NET_DHCP_FAILED);
    assert(capture.calls == 4);
    assert(net_dhcp_lease() == 0);
}

static void test_dhcp_request_timeout(void) {
    uint32_t xid = setup_dhcp();
    inject_offer(xid);
    assert(net_dhcp_state() == NET_DHCP_REQUESTING);
    assert(capture.calls == 2);

    net_dhcp_poll(1000);
    net_dhcp_poll(2000);
    net_dhcp_poll(3000);
    assert(net_dhcp_state() == NET_DHCP_REQUESTING);
    assert(capture.calls == 5);

    net_dhcp_poll(4000);
    assert(net_dhcp_state() == NET_DHCP_FAILED);
    assert(capture.calls == 5);
}

static void test_dhcp_rejects_malformed_replies(void) {
    uint32_t xid = setup_dhcp();
    uint8_t frame[600];

    size_t length = build_dhcp_server_frame(
        frame, sizeof(frame), xid, 2, offered_ip, netmask, gateway, 8);
    assert(net_receive(device_id, frame, 100) == NET_OK);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 1);

    length = build_dhcp_server_frame(
        frame, sizeof(frame), xid ^ 1u, 2, offered_ip, netmask, gateway, 8);
    assert(net_receive(device_id, frame, length) == NET_OK);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 1);

    length = build_dhcp_server_frame(
        frame, sizeof(frame), xid, 3, offered_ip, netmask, gateway, 8);
    assert(net_receive(device_id, frame, length) == NET_OK);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 1);

    length = build_dhcp_server_frame(
        frame, sizeof(frame), xid, 2, offered_ip, netmask, gateway, 8);
    frame[14 + 20 + 8 + 236] ^= 0xffu;
    assert(net_receive(device_id, frame, length) == NET_OK);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 1);

    inject_offer(xid);
    assert(net_dhcp_state() == NET_DHCP_REQUESTING);
    assert(capture.calls == 2);

    length = build_dhcp_server_frame(
        frame, sizeof(frame), xid, 5, offered_ip, zero_ip, gateway, 8);
    assert(net_receive(device_id, frame, length) == NET_OK);
    assert(net_dhcp_state() == NET_DHCP_REQUESTING);
    assert(net_dhcp_lease() == 0);
}

static void test_dhcp_lease_timers(void) {
    uint32_t xid = setup_dhcp();
    inject_offer(xid);
    inject_ack(xid, 8);
    assert(net_dhcp_state() == NET_DHCP_BOUND);

    inject_arp_reply(server_mac, server_ip);
    memset(&capture, 0, sizeof(capture));

    net_dhcp_poll(3999);
    assert(net_dhcp_state() == NET_DHCP_BOUND);
    assert(capture.calls == 0);

    net_dhcp_poll(4000);
    assert(net_dhcp_state() == NET_DHCP_RENEWING);
    assert(capture.calls == 1);

    dhcp_message_t renew;
    assert(parse_dhcp_message(capture.frame[0], capture.length[0], &renew));
    assert(renew.message_type == 3);
    assert(memcmp(renew.eth_destination, server_mac, 6) == 0);
    assert(memcmp(renew.ip_source, offered_ip, 4) == 0);
    assert(memcmp(renew.ip_destination, server_ip, 4) == 0);
    assert(renew.source_port == 68);
    assert(renew.destination_port == 67);

    net_dhcp_poll(7000);
    assert(net_dhcp_state() == NET_DHCP_REBINDING);
    assert(capture.calls == 2);

    dhcp_message_t rebind;
    assert(parse_dhcp_message(capture.frame[1], capture.length[1], &rebind));
    assert(rebind.message_type == 3);
    assert(memcmp(rebind.eth_destination, broadcast_mac, 6) == 0);
    assert(memcmp(rebind.ip_source, offered_ip, 4) == 0);
    assert(memcmp(rebind.ip_destination, broadcast_ip, 4) == 0);

    net_dhcp_poll(8000);
    assert(net_dhcp_state() == NET_DHCP_SELECTING);
    assert(capture.calls == 3);
    assert(net_dhcp_lease() == 0);
    assert(net_stack_interface() == 0);

    dhcp_message_t discover;
    assert(parse_dhcp_message(capture.frame[2], capture.length[2], &discover));
    assert(discover.message_type == 1);
    assert(memcmp(discover.ip_source, zero_ip, 4) == 0);
    assert(memcmp(discover.ip_destination, broadcast_ip, 4) == 0);
}

static void test_dhcp_renewal_ack_extends_lease(void) {
    uint32_t xid = setup_dhcp();
    inject_offer(xid);
    inject_ack(xid, 8);
    inject_arp_reply(server_mac, server_ip);
    memset(&capture, 0, sizeof(capture));

    net_dhcp_poll(4000);
    assert(net_dhcp_state() == NET_DHCP_RENEWING);

    inject_ack(xid, 16);
    assert(net_dhcp_state() == NET_DHCP_BOUND);
    const net_dhcp_lease_t *lease = net_dhcp_lease();
    assert(lease != 0);
    assert(lease->lease_seconds == 16);

    net_dhcp_poll(11999);
    assert(net_dhcp_state() == NET_DHCP_BOUND);
    net_dhcp_poll(12000);
    assert(net_dhcp_state() == NET_DHCP_RENEWING);
}

int main(void) {
    test_dhcp_acquire();
    test_dhcp_discover_timeout();
    test_dhcp_request_timeout();
    test_dhcp_rejects_malformed_replies();
    test_dhcp_lease_timers();
    test_dhcp_renewal_ack_extends_lease();

    for (int state = NET_DHCP_IDLE; state <= NET_DHCP_FAILED; ++state) {
        assert(net_dhcp_state_string((net_dhcp_state_t)state) != 0);
    }
    assert(net_dhcp_state_string((net_dhcp_state_t)999) != 0);
    puts("DHCP client state tests passed");
    return 0;
}
