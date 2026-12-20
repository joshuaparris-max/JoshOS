#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/net.h"
#include "../src/net_proto.h"
#include "../src/net_stack.h"

#define CAPTURE_FRAMES 32u

static const uint8_t our_mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
static const uint8_t gateway_mac[6] = {0x52, 0x55, 0x0a, 0x00, 0x02, 0x02};
static const uint8_t our_ip[4] = {10, 0, 2, 15};
static const uint8_t gateway_ip[4] = {10, 0, 2, 2};
static const uint8_t netmask[4] = {255, 255, 255, 0};
static const uint8_t zero_mac[6] = {0};
static const uint8_t broadcast_mac[6] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff
};

typedef struct {
    unsigned calls;
    uint8_t frame[CAPTURE_FRAMES][JOSH_NET_MAX_FRAME];
    size_t length[CAPTURE_FRAMES];
} capture_t;

static capture_t capture;
static uint32_t device_id;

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

static void setup_stack(const uint8_t gateway[4]) {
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
    assert(net_stack_configure(
        device_id, our_mac, our_ip, netmask, gateway) == NET_STACK_OK);
}

static size_t build_arp_frame(uint8_t *frame, size_t capacity,
                              uint16_t operation,
                              const uint8_t eth_source[6],
                              const uint8_t eth_destination[6],
                              const uint8_t sender_mac[6],
                              const uint8_t sender_ip[4],
                              const uint8_t target_mac[6],
                              const uint8_t target_ip[4]) {
    uint8_t payload[28];
    size_t payload_length = josh_arp_build_ethernet_ipv4(
        payload, sizeof(payload), operation, sender_mac, sender_ip,
        target_mac, target_ip);
    assert(payload_length == sizeof(payload));

    size_t frame_length = josh_eth_build(
        frame, capacity, eth_destination, eth_source,
        JOSH_NET_ETHERTYPE_ARP, payload, payload_length);
    assert(frame_length != 0);
    return frame_length;
}

static void put16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static size_t build_icmp_frame(uint8_t *frame, size_t capacity,
                               uint8_t type, uint16_t identifier,
                               uint16_t sequence,
                               const uint8_t eth_source[6],
                               const uint8_t eth_destination[6],
                               const uint8_t source_ip[4],
                               const uint8_t destination_ip[4]) {
    const char payload[] = "ping";
    size_t icmp_length = 8u + sizeof(payload) - 1u;
    uint8_t icmp[32];
    memset(icmp, 0, sizeof(icmp));
    icmp[0] = type;
    put16(icmp + 4, identifier);
    put16(icmp + 6, sequence);
    memcpy(icmp + 8, payload, sizeof(payload) - 1u);
    put16(icmp + 2, josh_net_checksum(icmp, icmp_length));

    uint8_t packet[64];
    size_t packet_length = josh_ipv4_build(
        packet, sizeof(packet), JOSH_NET_IP_ICMP, 64, 0x2222,
        source_ip, destination_ip, icmp, icmp_length);
    assert(packet_length != 0);

    size_t frame_length = josh_eth_build(
        frame, capacity, eth_destination, eth_source,
        JOSH_NET_ETHERTYPE_IPV4, packet, packet_length);
    assert(frame_length != 0);
    return frame_length;
}

static void assert_arp_request(const uint8_t *frame, size_t length,
                               const uint8_t target_ip[4]) {
    josh_eth_frame_t ethernet;
    assert(josh_eth_parse(frame, length, &ethernet) == JOSH_NET_OK);
    assert(ethernet.ethertype == JOSH_NET_ETHERTYPE_ARP);
    assert(memcmp(ethernet.destination, broadcast_mac, 6) == 0);
    assert(memcmp(ethernet.source, our_mac, 6) == 0);

    josh_arp_packet_t arp;
    assert(josh_arp_parse(
        ethernet.payload, ethernet.payload_length, &arp) == JOSH_NET_OK);
    assert(arp.operation == 1);
    assert(memcmp(arp.sender_mac, our_mac, 6) == 0);
    assert(memcmp(arp.sender_ip, our_ip, 4) == 0);
    assert(memcmp(arp.target_mac, zero_mac, 6) == 0);
    assert(memcmp(arp.target_ip, target_ip, 4) == 0);
}

static void assert_icmp_echo_request(const uint8_t *frame, size_t length) {
    josh_eth_frame_t ethernet;
    assert(josh_eth_parse(frame, length, &ethernet) == JOSH_NET_OK);
    assert(ethernet.ethertype == JOSH_NET_ETHERTYPE_IPV4);
    assert(memcmp(ethernet.destination, gateway_mac, 6) == 0);
    assert(memcmp(ethernet.source, our_mac, 6) == 0);

    josh_ipv4_packet_t packet;
    assert(josh_ipv4_parse(
        ethernet.payload, ethernet.payload_length, &packet) == JOSH_NET_OK);
    assert(packet.protocol == JOSH_NET_IP_ICMP);
    assert(memcmp(packet.source, our_ip, 4) == 0);
    assert(memcmp(packet.destination, gateway_ip, 4) == 0);
    assert(packet.payload_length == 12);

    assert(packet.payload[0] == 8);
    assert(packet.payload[1] == 0);
    assert(packet.payload[4] == 0x12);
    assert(packet.payload[5] == 0x34);
    assert(packet.payload[6] == 0);
    assert(packet.payload[7] == 7);
    assert(josh_net_checksum(packet.payload, packet.payload_length) == 0);
    assert(memcmp(packet.payload + 8, "ping", 4) == 0);
}

static void inject_gateway_arp_reply(void) {
    uint8_t frame[JOSH_NET_MAX_FRAME];
    size_t length = build_arp_frame(
        frame, sizeof(frame), 2, gateway_mac, our_mac,
        gateway_mac, gateway_ip, our_mac, our_ip);
    assert(net_receive(device_id, frame, length) == NET_OK);
}

static void test_configuration_and_route(void) {
    net_init();
    uint8_t next_hop[4];
    uint8_t mac[6];
    assert(net_stack_route(gateway_ip, next_hop) == NET_STACK_NOT_CONFIGURED);
    assert(net_stack_arp_lookup(gateway_ip, mac) == NET_STACK_NOT_CONFIGURED);
    assert(net_stack_arp_request(gateway_ip) == NET_STACK_NOT_CONFIGURED);
    assert(net_stack_icmp_echo(
        gateway_ip, 1, 1, "x", 1) == NET_STACK_NOT_CONFIGURED);
    assert(net_stack_interface() == 0);

    setup_stack(gateway_ip);
    const net_interface_t *interface = net_stack_interface();
    assert(interface != 0);
    assert(interface->configured);
    assert(interface->device_id == device_id);
    assert(memcmp(interface->ip, our_ip, 4) == 0);
    assert(memcmp(interface->netmask, netmask, 4) == 0);
    assert(memcmp(interface->gateway, gateway_ip, 4) == 0);

    assert(net_stack_route(gateway_ip, next_hop) == NET_STACK_OK);
    assert(memcmp(next_hop, gateway_ip, 4) == 0);

    const uint8_t on_link[4] = {10, 0, 2, 99};
    assert(net_stack_route(on_link, next_hop) == NET_STACK_OK);
    assert(memcmp(next_hop, on_link, 4) == 0);

    const uint8_t off_link[4] = {8, 8, 8, 8};
    assert(net_stack_route(off_link, next_hop) == NET_STACK_OK);
    assert(memcmp(next_hop, gateway_ip, 4) == 0);

    const uint8_t no_gateway[4] = {0, 0, 0, 0};
    setup_stack(no_gateway);
    assert(net_stack_route(off_link, next_hop) == NET_STACK_UNREACHABLE);
    assert(net_stack_route(on_link, next_hop) == NET_STACK_OK);
    assert(memcmp(next_hop, on_link, 4) == 0);
}

static void test_arp_request_and_reply(void) {
    setup_stack(gateway_ip);
    uint8_t mac[6];
    assert(net_stack_arp_lookup(gateway_ip, mac) == NET_STACK_NOT_FOUND);

    assert(net_stack_arp_request(gateway_ip) == NET_STACK_OK);
    assert(capture.calls == 1);
    assert_arp_request(capture.frame[0], capture.length[0], gateway_ip);
    assert(net_stack_arp_lookup(gateway_ip, mac) == NET_STACK_ARP_PENDING);
    assert(net_stack_arp_request(our_ip) == NET_STACK_BAD_ARGUMENT);

    inject_gateway_arp_reply();
    assert(net_stack_arp_lookup(gateway_ip, mac) == NET_STACK_OK);
    assert(memcmp(mac, gateway_mac, 6) == 0);
    assert(capture.calls == 1);

    assert(net_stack_arp_request(gateway_ip) == NET_STACK_OK);
    assert(net_stack_arp_lookup(gateway_ip, mac) == NET_STACK_OK);
    assert(memcmp(mac, gateway_mac, 6) == 0);
}

static void test_arp_request_response(void) {
    setup_stack(gateway_ip);
    uint8_t frame[JOSH_NET_MAX_FRAME];
    size_t length = build_arp_frame(
        frame, sizeof(frame), 1, gateway_mac, broadcast_mac,
        gateway_mac, gateway_ip, zero_mac, our_ip);
    assert(net_receive(device_id, frame, length) == NET_OK);

    assert(capture.calls == 1);
    josh_eth_frame_t ethernet;
    assert(josh_eth_parse(
        capture.frame[0], capture.length[0], &ethernet) == JOSH_NET_OK);
    assert(ethernet.ethertype == JOSH_NET_ETHERTYPE_ARP);
    assert(memcmp(ethernet.destination, gateway_mac, 6) == 0);
    assert(memcmp(ethernet.source, our_mac, 6) == 0);

    josh_arp_packet_t arp;
    assert(josh_arp_parse(
        ethernet.payload, ethernet.payload_length, &arp) == JOSH_NET_OK);
    assert(arp.operation == 2);
    assert(memcmp(arp.sender_mac, our_mac, 6) == 0);
    assert(memcmp(arp.sender_ip, our_ip, 4) == 0);
    assert(memcmp(arp.target_mac, gateway_mac, 6) == 0);
    assert(memcmp(arp.target_ip, gateway_ip, 4) == 0);

    uint8_t mac[6];
    assert(net_stack_arp_lookup(gateway_ip, mac) == NET_STACK_OK);
    assert(memcmp(mac, gateway_mac, 6) == 0);
}

static void test_arp_cache_capacity(void) {
    setup_stack(gateway_ip);
    for (uint32_t i = 0; i < JOSH_NET_ARP_CACHE_SIZE; ++i) {
        const uint8_t ip[4] = {10, 0, 2, (uint8_t)(100u + i)};
        assert(net_stack_arp_request(ip) == NET_STACK_OK);
    }
    const uint8_t overflow[4] = {10, 0, 2, 200};
    assert(net_stack_arp_request(overflow) == NET_STACK_NO_CAPACITY);

    const uint8_t existing[4] = {10, 0, 2, 100};
    assert(net_stack_arp_request(existing) == NET_STACK_OK);
}

static void test_icmp_echo_over_arp(void) {
    setup_stack(gateway_ip);
    assert(net_stack_icmp_echo(
        gateway_ip, 0x1234, 7, "ping", 4) == NET_STACK_ARP_PENDING);
    assert(capture.calls == 1);
    assert_arp_request(capture.frame[0], capture.length[0], gateway_ip);

    inject_gateway_arp_reply();

    memset(&capture, 0, sizeof(capture));
    assert(net_stack_icmp_echo(
        gateway_ip, 0x1234, 7, "ping", 4) == NET_STACK_OK);
    assert(capture.calls == 1);
    assert_icmp_echo_request(capture.frame[0], capture.length[0]);
    assert(net_stack_icmp_reply_received() == 0);

    uint8_t frame[JOSH_NET_MAX_FRAME];
    size_t length = build_icmp_frame(
        frame, sizeof(frame), 0, 0x1234, 8,
        gateway_mac, our_mac, gateway_ip, our_ip);
    assert(net_receive(device_id, frame, length) == NET_OK);
    assert(net_stack_icmp_reply_received() == 0);

    length = build_icmp_frame(
        frame, sizeof(frame), 0, 0x1234, 7,
        gateway_mac, our_mac, gateway_ip, our_ip);
    assert(net_receive(device_id, frame, length) == NET_OK);
    assert(net_stack_icmp_reply_received() == 1);
}

static void test_icmp_echo_reply_to_request(void) {
    setup_stack(gateway_ip);
    uint8_t frame[JOSH_NET_MAX_FRAME];
    size_t length = build_icmp_frame(
        frame, sizeof(frame), 8, 0x4321, 3,
        gateway_mac, our_mac, gateway_ip, our_ip);
    assert(net_receive(device_id, frame, length) == NET_OK);

    assert(capture.calls == 1);
    josh_eth_frame_t ethernet;
    assert(josh_eth_parse(
        capture.frame[0], capture.length[0], &ethernet) == JOSH_NET_OK);
    assert(ethernet.ethertype == JOSH_NET_ETHERTYPE_IPV4);
    assert(memcmp(ethernet.destination, gateway_mac, 6) == 0);
    assert(memcmp(ethernet.source, our_mac, 6) == 0);

    josh_ipv4_packet_t packet;
    assert(josh_ipv4_parse(
        ethernet.payload, ethernet.payload_length, &packet) == JOSH_NET_OK);
    assert(packet.protocol == JOSH_NET_IP_ICMP);
    assert(memcmp(packet.source, our_ip, 4) == 0);
    assert(memcmp(packet.destination, gateway_ip, 4) == 0);
    assert(packet.payload_length == 12);
    assert(packet.payload[0] == 0);
    assert(packet.payload[1] == 0);
    assert(josh_net_checksum(packet.payload, packet.payload_length) == 0);
    assert(packet.payload[4] == 0x43);
    assert(packet.payload[5] == 0x21);
    assert(packet.payload[6] == 0);
    assert(packet.payload[7] == 3);
    assert(memcmp(packet.payload + 8, "ping", 4) == 0);
}

int main(void) {
    test_configuration_and_route();
    test_arp_request_and_reply();
    test_arp_request_response();
    test_arp_cache_capacity();
    test_icmp_echo_over_arp();
    test_icmp_echo_reply_to_request();

    for (int status = NET_STACK_OK;
         status <= NET_STACK_SEND_FAILED; ++status) {
        assert(net_stack_status_string((net_stack_status_t)status) != 0);
    }
    assert(net_stack_status_string((net_stack_status_t)999) != 0);
    puts("network stack state tests passed");
    return 0;
}
