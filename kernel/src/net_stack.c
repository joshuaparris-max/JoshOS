#include "net_stack.h"
#include "net.h"
#include "net_proto.h"

#define NET_STACK_IPV4_HEADER 20u
#define NET_STACK_ICMP_HEADER 8u
#define NET_STACK_MTU 1500u

typedef struct {
    uint8_t ip[4];
    uint8_t mac[6];
    net_arp_state_t state;
} arp_entry_t;

static net_interface_t interface;
static arp_entry_t arp_cache[JOSH_NET_ARP_CACHE_SIZE];
static uint8_t transmit_frame[JOSH_NET_MAX_FRAME];
static uint8_t icmp_send_buffer[JOSH_NET_MAX_FRAME];
static uint8_t icmp_reply_buffer[JOSH_NET_MAX_FRAME];
static uint8_t udp_send_buffer[JOSH_NET_MAX_FRAME];
static net_stack_udp_receiver_fn udp_receiver;
static void *udp_receiver_context;
static uint16_t ip_identification;
static int icmp_request_pending;
static int icmp_reply_seen;
static uint16_t icmp_request_id;
static uint16_t icmp_request_sequence;

static void zero_bytes(void *memory, size_t length) {
    uint8_t *p = (uint8_t *)memory;
    while (length--) *p++ = 0;
}

static void copy_bytes(void *destination, const void *source, size_t length) {
    uint8_t *d = (uint8_t *)destination;
    const uint8_t *s = (const uint8_t *)source;
    while (length--) *d++ = *s++;
}

static int bytes_equal(const void *left, const void *right, size_t length) {
    const uint8_t *a = (const uint8_t *)left;
    const uint8_t *b = (const uint8_t *)right;
    while (length--) {
        if (*a++ != *b++) return 0;
    }
    return 1;
}

static uint16_t read_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void write_be16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}

static int ipv4_is_zero(const uint8_t ip[4]) {
    return ip[0] == 0 && ip[1] == 0 && ip[2] == 0 && ip[3] == 0;
}

static int ipv4_is_broadcast(const uint8_t ip[4]) {
    return ip[0] == 0xff && ip[1] == 0xff &&
           ip[2] == 0xff && ip[3] == 0xff;
}

static int mac_valid(const uint8_t mac[6]) {
    unsigned nonzero = 0;
    unsigned all_ff = 1;
    for (unsigned i = 0; i < 6; ++i) {
        nonzero |= mac[i];
        if (mac[i] != 0xffu) all_ff = 0;
    }
    return nonzero != 0 && !all_ff && (mac[0] & 1u) == 0;
}

static arp_entry_t *arp_find(const uint8_t ip[4]) {
    for (uint32_t i = 0; i < JOSH_NET_ARP_CACHE_SIZE; ++i) {
        if (arp_cache[i].state != NET_ARP_FREE &&
            bytes_equal(arp_cache[i].ip, ip, 4)) {
            return &arp_cache[i];
        }
    }
    return 0;
}

static arp_entry_t *arp_free_entry(void) {
    for (uint32_t i = 0; i < JOSH_NET_ARP_CACHE_SIZE; ++i) {
        if (arp_cache[i].state == NET_ARP_FREE) return &arp_cache[i];
    }
    return 0;
}

static void arp_learn(const uint8_t ip[4], const uint8_t mac[6]) {
    if (ipv4_is_zero(ip) || ipv4_is_broadcast(ip) ||
        bytes_equal(ip, interface.ip, 4) || !mac_valid(mac)) {
        return;
    }

    arp_entry_t *entry = arp_find(ip);
    if (!entry) entry = arp_free_entry();
    if (!entry) return;

    copy_bytes(entry->ip, ip, 4);
    copy_bytes(entry->mac, mac, 6);
    entry->state = NET_ARP_RESOLVED;
}

static net_stack_status_t send_ethernet(const uint8_t destination[6],
                                        uint16_t ethertype,
                                        const void *payload,
                                        size_t length) {
    if (!interface.link_configured) return NET_STACK_NOT_CONFIGURED;
    if (!destination || (!payload && length != 0)) return NET_STACK_BAD_ARGUMENT;
    if (length > sizeof(transmit_frame) - 14u) return NET_STACK_BAD_ARGUMENT;

    size_t frame_length = josh_eth_build(
        transmit_frame, sizeof(transmit_frame), destination, interface.mac,
        ethertype, payload, length);
    if (frame_length == 0) return NET_STACK_BAD_ARGUMENT;

    if (net_send(interface.device_id, transmit_frame, frame_length) != NET_OK) {
        return NET_STACK_SEND_FAILED;
    }
    return NET_STACK_OK;
}

net_stack_status_t net_stack_route(const uint8_t destination[4],
                                   uint8_t next_hop[4]) {
    if (!destination || !next_hop) return NET_STACK_BAD_ARGUMENT;
    if (!interface.configured) return NET_STACK_NOT_CONFIGURED;

    int on_link = 1;
    for (unsigned i = 0; i < 4; ++i) {
        if ((destination[i] & interface.netmask[i]) !=
            (interface.ip[i] & interface.netmask[i])) {
            on_link = 0;
            break;
        }
    }

    if (on_link) {
        copy_bytes(next_hop, destination, 4);
        return NET_STACK_OK;
    }
    if (ipv4_is_zero(interface.gateway)) return NET_STACK_UNREACHABLE;
    copy_bytes(next_hop, interface.gateway, 4);
    return NET_STACK_OK;
}

net_stack_status_t net_stack_arp_request(const uint8_t ip[4]) {
    if (!ip) return NET_STACK_BAD_ARGUMENT;
    if (!interface.configured) return NET_STACK_NOT_CONFIGURED;
    if (ipv4_is_zero(ip) || ipv4_is_broadcast(ip) ||
        bytes_equal(ip, interface.ip, 4)) {
        return NET_STACK_BAD_ARGUMENT;
    }

    arp_entry_t *entry = arp_find(ip);
    arp_entry_t *slot = entry;
    if (!slot) slot = arp_free_entry();
    if (!slot) return NET_STACK_NO_CAPACITY;

    static const uint8_t broadcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    static const uint8_t zero_mac[6] = {0};
    uint8_t arp_payload[28];
    if (josh_arp_build_ethernet_ipv4(
            arp_payload, sizeof(arp_payload), 1, interface.mac, interface.ip,
            zero_mac, ip) != sizeof(arp_payload)) {
        return NET_STACK_BAD_ARGUMENT;
    }

    net_stack_status_t status =
        send_ethernet(broadcast, JOSH_NET_ETHERTYPE_ARP,
                      arp_payload, sizeof(arp_payload));
    if (status != NET_STACK_OK) return status;

    if (!entry) {
        entry = slot;
        zero_bytes(entry, sizeof(*entry));
        copy_bytes(entry->ip, ip, 4);
    }
    if (entry->state != NET_ARP_RESOLVED) {
        entry->state = NET_ARP_PENDING;
        zero_bytes(entry->mac, sizeof(entry->mac));
    }
    return NET_STACK_OK;
}

net_stack_status_t net_stack_arp_lookup(const uint8_t ip[4], uint8_t mac[6]) {
    if (!ip || !mac) return NET_STACK_BAD_ARGUMENT;
    if (!interface.configured) return NET_STACK_NOT_CONFIGURED;

    arp_entry_t *entry = arp_find(ip);
    if (!entry) return NET_STACK_NOT_FOUND;
    if (entry->state == NET_ARP_PENDING) return NET_STACK_ARP_PENDING;
    copy_bytes(mac, entry->mac, 6);
    return NET_STACK_OK;
}

static net_stack_status_t send_ipv4(const uint8_t destination[4],
                                    uint8_t protocol,
                                    const void *payload,
                                    size_t payload_length) {
    if (!interface.configured) return NET_STACK_NOT_CONFIGURED;
    if (!destination || (!payload && payload_length != 0)) {
        return NET_STACK_BAD_ARGUMENT;
    }
    if (payload_length > NET_STACK_MTU - NET_STACK_IPV4_HEADER) {
        return NET_STACK_BAD_ARGUMENT;
    }

    uint8_t next_hop[4];
    net_stack_status_t status = net_stack_route(destination, next_hop);
    if (status != NET_STACK_OK) return status;

    uint8_t destination_mac[6];
    status = net_stack_arp_lookup(next_hop, destination_mac);
    if (status == NET_STACK_NOT_FOUND) {
        status = net_stack_arp_request(next_hop);
        if (status != NET_STACK_OK) return status;
        return NET_STACK_ARP_PENDING;
    }
    if (status != NET_STACK_OK) return status;

    size_t packet_length = josh_ipv4_build(
        transmit_frame + 14u, sizeof(transmit_frame) - 14u,
        protocol, 64, ip_identification++, interface.ip, destination,
        payload, payload_length);
    if (packet_length == 0) return NET_STACK_BAD_ARGUMENT;

    return send_ethernet(destination_mac, JOSH_NET_ETHERTYPE_IPV4,
                         transmit_frame + 14u, packet_length);
}

net_stack_status_t net_stack_send_udp_broadcast(
    const uint8_t source_ip[4],
    uint16_t source_port,
    uint16_t destination_port,
    const void *payload,
    size_t length) {
    if (!source_ip || (!payload && length != 0)) {
        return NET_STACK_BAD_ARGUMENT;
    }
    if (!interface.link_configured) return NET_STACK_NOT_CONFIGURED;

    static const uint8_t broadcast_ip[4] = {255, 255, 255, 255};
    static const uint8_t broadcast_mac[6] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff
    };
    size_t segment_length = josh_udp_build_ipv4(
        udp_send_buffer, sizeof(udp_send_buffer), source_ip, broadcast_ip,
        source_port, destination_port, payload, length);
    if (segment_length == 0) return NET_STACK_BAD_ARGUMENT;

    size_t packet_length = josh_ipv4_build(
        transmit_frame + 14u, sizeof(transmit_frame) - 14u,
        JOSH_NET_IP_UDP, 64, ip_identification++, source_ip, broadcast_ip,
        udp_send_buffer, segment_length);
    if (packet_length == 0) return NET_STACK_BAD_ARGUMENT;

    return send_ethernet(broadcast_mac, JOSH_NET_ETHERTYPE_IPV4,
                         transmit_frame + 14u, packet_length);
}

net_stack_status_t net_stack_send_udp(
    const uint8_t destination_ip[4],
    uint16_t source_port,
    uint16_t destination_port,
    const void *payload,
    size_t length) {
    if (!destination_ip || (!payload && length != 0)) {
        return NET_STACK_BAD_ARGUMENT;
    }
    if (!interface.configured) return NET_STACK_NOT_CONFIGURED;

    size_t segment_length = josh_udp_build_ipv4(
        udp_send_buffer, sizeof(udp_send_buffer), interface.ip, destination_ip,
        source_port, destination_port, payload, length);
    if (segment_length == 0) return NET_STACK_BAD_ARGUMENT;

    return send_ipv4(destination_ip, JOSH_NET_IP_UDP,
                     udp_send_buffer, segment_length);
}

static void handle_arp(const josh_eth_frame_t *frame) {
    josh_arp_packet_t arp;
    if (josh_arp_parse(frame->payload, frame->payload_length, &arp) !=
        JOSH_NET_OK) {
        return;
    }
    if (!bytes_equal(arp.target_ip, interface.ip, 4)) return;

    arp_learn(arp.sender_ip, arp.sender_mac);
    if (arp.operation != 1 || !mac_valid(arp.sender_mac)) return;

    uint8_t reply[28];
    if (josh_arp_build_ethernet_ipv4(
            reply, sizeof(reply), 2, interface.mac, interface.ip,
            arp.sender_mac, arp.sender_ip) != sizeof(reply)) {
        return;
    }
    (void)send_ethernet(arp.sender_mac, JOSH_NET_ETHERTYPE_ARP,
                        reply, sizeof(reply));
}

static void handle_ipv4(const josh_eth_frame_t *frame) {
    josh_ipv4_packet_t packet;
    if (josh_ipv4_parse(frame->payload, frame->payload_length, &packet) !=
        JOSH_NET_OK) {
        return;
    }

    if (packet.protocol == JOSH_NET_IP_UDP) {
        josh_udp_packet_t udp;
        if (josh_udp_parse(packet.payload, packet.payload_length, &udp) !=
            JOSH_NET_OK) {
            return;
        }
        if (udp_receiver) {
            udp_receiver(
                packet.source, packet.destination,
                udp.source_port, udp.destination_port,
                udp.payload, udp.payload_length, udp_receiver_context);
        }
        return;
    }

    if (!interface.configured) return;
    if (!bytes_equal(packet.destination, interface.ip, 4)) return;
    if (mac_valid(frame->source)) arp_learn(packet.source, frame->source);
    if (packet.protocol != JOSH_NET_IP_ICMP ||
        packet.payload_length < NET_STACK_ICMP_HEADER) {
        return;
    }

    const uint8_t *icmp = packet.payload;
    if (icmp[0] == 8 && icmp[1] == 0) {
        size_t reply_length = 0;
        if (josh_icmp_echo_reply(
                icmp, packet.payload_length,
                icmp_reply_buffer, sizeof(icmp_reply_buffer),
                &reply_length) != JOSH_NET_OK) {
            return;
        }
        (void)send_ipv4(packet.source, JOSH_NET_IP_ICMP,
                        icmp_reply_buffer, reply_length);
        return;
    }

    if (icmp[0] == 0 && icmp[1] == 0 &&
        josh_net_checksum(icmp, packet.payload_length) == 0 &&
        icmp_request_pending &&
        read_be16(icmp + 4) == icmp_request_id &&
        read_be16(icmp + 6) == icmp_request_sequence) {
        icmp_reply_seen = 1;
    }
}

static void net_stack_receive(uint32_t device_id,
                              const uint8_t *frame,
                              size_t length,
                              void *context) {
    (void)context;
    if (!interface.link_configured || device_id != interface.device_id) return;

    josh_eth_frame_t ethernet;
    if (josh_eth_parse(frame, length, &ethernet) != JOSH_NET_OK) return;

    if (ethernet.ethertype == JOSH_NET_ETHERTYPE_ARP) {
        handle_arp(&ethernet);
    } else if (ethernet.ethertype == JOSH_NET_ETHERTYPE_IPV4) {
        handle_ipv4(&ethernet);
    }
}

void net_stack_init(void) {
    zero_bytes(&interface, sizeof(interface));
    zero_bytes(arp_cache, sizeof(arp_cache));
    zero_bytes(transmit_frame, sizeof(transmit_frame));
    zero_bytes(icmp_send_buffer, sizeof(icmp_send_buffer));
    zero_bytes(icmp_reply_buffer, sizeof(icmp_reply_buffer));
    zero_bytes(udp_send_buffer, sizeof(udp_send_buffer));
    ip_identification = 0;
    icmp_request_pending = 0;
    icmp_reply_seen = 0;
    icmp_request_id = 0;
    icmp_request_sequence = 0;
    udp_receiver = 0;
    udp_receiver_context = 0;
    net_set_receiver(0, 0);
}

net_stack_status_t net_stack_configure_link(
    uint32_t device_id,
    const uint8_t mac[6]) {
    if (!mac || !mac_valid(mac)) return NET_STACK_BAD_ARGUMENT;

    zero_bytes(&interface, sizeof(interface));
    zero_bytes(arp_cache, sizeof(arp_cache));
    copy_bytes(interface.mac, mac, 6);
    interface.device_id = device_id;
    interface.link_configured = 1;
    ip_identification = 0;
    icmp_request_pending = 0;
    icmp_reply_seen = 0;
    net_set_receiver(net_stack_receive, 0);
    return NET_STACK_OK;
}

net_stack_status_t net_stack_configure(
    uint32_t device_id,
    const uint8_t mac[6],
    const uint8_t ip[4],
    const uint8_t netmask[4],
    const uint8_t gateway[4]) {
    if (!mac || !ip || !netmask || !gateway) return NET_STACK_BAD_ARGUMENT;
    if (!mac_valid(mac) || ipv4_is_zero(ip) || ipv4_is_zero(netmask) ||
        ipv4_is_broadcast(ip) || ipv4_is_broadcast(netmask)) {
        return NET_STACK_BAD_ARGUMENT;
    }

    zero_bytes(&interface, sizeof(interface));
    zero_bytes(arp_cache, sizeof(arp_cache));
    copy_bytes(interface.mac, mac, 6);
    copy_bytes(interface.ip, ip, 4);
    copy_bytes(interface.netmask, netmask, 4);
    copy_bytes(interface.gateway, gateway, 4);
    interface.device_id = device_id;
    interface.configured = 1;
    interface.link_configured = 1;
    ip_identification = 0;
    icmp_request_pending = 0;
    icmp_reply_seen = 0;
    net_set_receiver(net_stack_receive, 0);
    return NET_STACK_OK;
}

net_stack_status_t net_stack_clear_ipv4(void) {
    if (!interface.link_configured) return NET_STACK_NOT_CONFIGURED;

    zero_bytes(interface.ip, sizeof(interface.ip));
    zero_bytes(interface.netmask, sizeof(interface.netmask));
    zero_bytes(interface.gateway, sizeof(interface.gateway));
    interface.configured = 0;
    zero_bytes(arp_cache, sizeof(arp_cache));
    icmp_request_pending = 0;
    icmp_reply_seen = 0;
    return NET_STACK_OK;
}

void net_stack_set_udp_receiver(net_stack_udp_receiver_fn receiver,
                                void *context) {
    udp_receiver = receiver;
    udp_receiver_context = context;
}

const net_interface_t *net_stack_interface(void) {
    return interface.configured ? &interface : 0;
}

net_stack_status_t net_stack_icmp_echo(
    const uint8_t destination[4],
    uint16_t identifier,
    uint16_t sequence,
    const void *payload,
    size_t length) {
    if (!destination || (!payload && length != 0)) {
        return NET_STACK_BAD_ARGUMENT;
    }
    if (!interface.configured) return NET_STACK_NOT_CONFIGURED;
    if (length > NET_STACK_MTU - NET_STACK_IPV4_HEADER - NET_STACK_ICMP_HEADER) {
        return NET_STACK_BAD_ARGUMENT;
    }

    size_t icmp_length = NET_STACK_ICMP_HEADER + length;
    zero_bytes(icmp_send_buffer, NET_STACK_ICMP_HEADER);
    icmp_send_buffer[0] = 8;
    write_be16(icmp_send_buffer + 4, identifier);
    write_be16(icmp_send_buffer + 6, sequence);
    if (length) copy_bytes(icmp_send_buffer + 8, payload, length);
    write_be16(icmp_send_buffer + 2,
               josh_net_checksum(icmp_send_buffer, icmp_length));

    net_stack_status_t status = send_ipv4(
        destination, JOSH_NET_IP_ICMP, icmp_send_buffer, icmp_length);
    if (status == NET_STACK_OK) {
        icmp_request_pending = 1;
        icmp_reply_seen = 0;
        icmp_request_id = identifier;
        icmp_request_sequence = sequence;
    }
    return status;
}

int net_stack_icmp_reply_received(void) {
    return icmp_request_pending && icmp_reply_seen;
}

const char *net_stack_status_string(net_stack_status_t status) {
    switch (status) {
        case NET_STACK_OK: return "ok";
        case NET_STACK_BAD_ARGUMENT: return "invalid argument";
        case NET_STACK_NOT_CONFIGURED: return "network interface not configured";
        case NET_STACK_NOT_FOUND: return "neighbour not found";
        case NET_STACK_NO_CAPACITY: return "ARP cache full";
        case NET_STACK_ARP_PENDING: return "ARP resolution pending";
        case NET_STACK_UNREACHABLE: return "no route";
        case NET_STACK_SEND_FAILED: return "frame send failed";
        default: return "unknown network stack error";
    }
}
