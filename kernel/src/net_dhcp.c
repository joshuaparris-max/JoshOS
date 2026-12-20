#include "net_dhcp.h"
#include "net_proto.h"

#define DHCP_CLIENT_PORT 68u
#define DHCP_SERVER_PORT 67u
#define DHCP_RETRY_INTERVAL_MS 1000u
#define DHCP_MAX_RETRIES 3u
#define DHCP_PACKET_BUFFER 600u

static uint32_t device_id;
static uint8_t client_mac[6];
static uint32_t transaction_id;
static net_dhcp_state_t state;
static net_dhcp_lease_t offer;
static net_dhcp_lease_t lease;
static uint64_t now_ms;
static uint64_t lease_start_ms;
static uint64_t last_send_ms;
static uint32_t retries;
static uint8_t packet_buffer[DHCP_PACKET_BUFFER];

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

static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int ipv4_is_zero(const uint8_t ip[4]) {
    return ip[0] == 0 && ip[1] == 0 && ip[2] == 0 && ip[3] == 0;
}

static int ipv4_is_broadcast(const uint8_t ip[4]) {
    return ip[0] == 0xff && ip[1] == 0xff &&
           ip[2] == 0xff && ip[3] == 0xff;
}

static int ipv4_is_unicast(const uint8_t ip[4]) {
    return !ipv4_is_zero(ip) && !ipv4_is_broadcast(ip) && ip[0] < 224u;
}

static int netmask_valid(const uint8_t mask[4]) {
    uint32_t value = read_be32(mask);
    if (value == 0) return 0;
    uint32_t inverted = ~value;
    return (inverted & (inverted + 1u)) == 0;
}

static uint32_t next_transaction_id(uint64_t timestamp_ms) {
    uint32_t value = UINT32_C(0x4a4f5348);
    for (unsigned i = 0; i < 6; ++i) {
        value = (value * 33u) ^ client_mac[i];
    }
    value ^= (uint32_t)timestamp_ms * UINT32_C(2654435761);
    return value == 0 ? 1u : value;
}

static net_stack_status_t send_discover(void) {
    size_t length = josh_dhcp_build_discover(
        packet_buffer, sizeof(packet_buffer), transaction_id, client_mac);
    if (length == 0) return NET_STACK_BAD_ARGUMENT;

    static const uint8_t zero_ip[4] = {0, 0, 0, 0};
    return net_stack_send_udp_broadcast(
        zero_ip, DHCP_CLIENT_PORT, DHCP_SERVER_PORT,
        packet_buffer, length);
}

static net_stack_status_t send_request(
    const uint8_t requested_ip[4],
    const uint8_t server_id[4],
    const uint8_t source_ip[4],
    int broadcast) {
    size_t length = josh_dhcp_build_request(
        packet_buffer, sizeof(packet_buffer), transaction_id, client_mac,
        requested_ip, server_id);
    if (length == 0) return NET_STACK_BAD_ARGUMENT;

    if (broadcast) {
        return net_stack_send_udp_broadcast(
            source_ip, DHCP_CLIENT_PORT, DHCP_SERVER_PORT,
            packet_buffer, length);
    }
    return net_stack_send_udp(
        server_id, DHCP_CLIENT_PORT, DHCP_SERVER_PORT,
        packet_buffer, length);
}

static void enter_selecting(void) {
    (void)net_stack_clear_ipv4();
    zero_bytes(&offer, sizeof(offer));
    zero_bytes(&lease, sizeof(lease));
    transaction_id = next_transaction_id(now_ms);
    state = NET_DHCP_SELECTING;
    retries = 0;
    last_send_ms = now_ms;
    if (send_discover() != NET_STACK_OK) state = NET_DHCP_FAILED;
}

static void handle_dhcp_reply(const josh_dhcp_offer_t *reply) {
    if (reply->message_type == 2) {
        if (state != NET_DHCP_SELECTING ||
            !ipv4_is_unicast(reply->offered_ip) ||
            ipv4_is_zero(reply->server_id)) {
            return;
        }
        zero_bytes(&offer, sizeof(offer));
        copy_bytes(offer.address, reply->offered_ip, 4);
        copy_bytes(offer.netmask, reply->subnet_mask, 4);
        copy_bytes(offer.gateway, reply->router, 4);
        copy_bytes(offer.server, reply->server_id, 4);
        offer.lease_seconds = reply->lease_seconds;

        state = NET_DHCP_REQUESTING;
        retries = 0;
        last_send_ms = now_ms;
        static const uint8_t zero_ip[4] = {0, 0, 0, 0};
        if (send_request(offer.address, offer.server, zero_ip, 1) !=
            NET_STACK_OK) {
            state = NET_DHCP_FAILED;
        }
        return;
    }

    if (reply->message_type != 5) return;

    if (state == NET_DHCP_REQUESTING) {
        if (!bytes_equal(reply->offered_ip, offer.address, 4) ||
            (!ipv4_is_zero(reply->server_id) &&
             !bytes_equal(reply->server_id, offer.server, 4)) ||
            !netmask_valid(reply->subnet_mask) ||
            (!ipv4_is_zero(reply->router) &&
             !ipv4_is_unicast(reply->router)) ||
            reply->lease_seconds == 0) {
            return;
        }
    } else if (state == NET_DHCP_RENEWING ||
               state == NET_DHCP_REBINDING) {
        if (!bytes_equal(reply->offered_ip, lease.address, 4) ||
            !netmask_valid(reply->subnet_mask) ||
            (!ipv4_is_zero(reply->router) &&
             !ipv4_is_unicast(reply->router)) ||
            reply->lease_seconds == 0) {
            return;
        }
    } else {
        return;
    }

    net_dhcp_lease_t updated;
    zero_bytes(&updated, sizeof(updated));
    copy_bytes(updated.address, reply->offered_ip, 4);
    copy_bytes(updated.netmask, reply->subnet_mask, 4);
    copy_bytes(updated.gateway, reply->router, 4);
    if (!ipv4_is_zero(reply->server_id)) {
        copy_bytes(updated.server, reply->server_id, 4);
    } else if (state == NET_DHCP_REQUESTING) {
        copy_bytes(updated.server, offer.server, 4);
    } else {
        copy_bytes(updated.server, lease.server, 4);
    }
    updated.lease_seconds = reply->lease_seconds;

    if (net_stack_configure(
            device_id, client_mac, updated.address, updated.netmask,
            updated.gateway) != NET_STACK_OK) {
        return;
    }

    lease = updated;
    lease_start_ms = now_ms;
    last_send_ms = now_ms;
    retries = 0;
    state = NET_DHCP_BOUND;
}

static void dhcp_udp_receiver(
    const uint8_t source_ip[4],
    const uint8_t destination_ip[4],
    uint16_t source_port,
    uint16_t destination_port,
    const uint8_t *payload,
    size_t payload_length,
    void *context) {
    (void)source_ip;
    (void)destination_ip;
    (void)context;

    if (source_port != DHCP_SERVER_PORT ||
        destination_port != DHCP_CLIENT_PORT) {
        return;
    }
    if (!payload || payload_length == 0) return;

    josh_dhcp_offer_t reply;
    if (josh_dhcp_parse_reply(
            payload, payload_length, transaction_id, &reply) != JOSH_NET_OK) {
        return;
    }
    handle_dhcp_reply(&reply);
}

void net_dhcp_init(void) {
    zero_bytes(&client_mac, sizeof(client_mac));
    device_id = 0;
    transaction_id = 0;
    state = NET_DHCP_IDLE;
    zero_bytes(&offer, sizeof(offer));
    zero_bytes(&lease, sizeof(lease));
    now_ms = 0;
    lease_start_ms = 0;
    last_send_ms = 0;
    retries = 0;
    zero_bytes(packet_buffer, sizeof(packet_buffer));
    net_stack_set_udp_receiver(dhcp_udp_receiver, 0);
}

net_stack_status_t net_dhcp_start(uint32_t net_device_id,
                                  const uint8_t mac[6],
                                  uint64_t timestamp_ms) {
    if (!mac) return NET_STACK_BAD_ARGUMENT;

    zero_bytes(&offer, sizeof(offer));
    zero_bytes(&lease, sizeof(lease));
    device_id = net_device_id;
    copy_bytes(client_mac, mac, 6);
    now_ms = timestamp_ms;
    lease_start_ms = 0;
    retries = 0;
    transaction_id = next_transaction_id(now_ms);
    net_stack_set_udp_receiver(dhcp_udp_receiver, 0);

    net_stack_status_t status =
        net_stack_configure_link(device_id, client_mac);
    if (status != NET_STACK_OK) {
        state = NET_DHCP_IDLE;
        return status;
    }

    state = NET_DHCP_SELECTING;
    last_send_ms = now_ms;
    status = send_discover();
    if (status != NET_STACK_OK) state = NET_DHCP_FAILED;
    return status;
}

void net_dhcp_poll(uint64_t timestamp_ms) {
    now_ms = timestamp_ms;

    if (state == NET_DHCP_SELECTING) {
        if (now_ms - last_send_ms < DHCP_RETRY_INTERVAL_MS) return;
        if (retries >= DHCP_MAX_RETRIES) {
            state = NET_DHCP_FAILED;
            return;
        }
        retries++;
        last_send_ms = now_ms;
        if (send_discover() != NET_STACK_OK) state = NET_DHCP_FAILED;
        return;
    }

    if (state == NET_DHCP_REQUESTING) {
        if (now_ms - last_send_ms < DHCP_RETRY_INTERVAL_MS) return;
        if (retries >= DHCP_MAX_RETRIES) {
            state = NET_DHCP_FAILED;
            return;
        }
        retries++;
        last_send_ms = now_ms;
        static const uint8_t zero_ip[4] = {0, 0, 0, 0};
        if (send_request(offer.address, offer.server, zero_ip, 1) !=
            NET_STACK_OK) {
            state = NET_DHCP_FAILED;
        }
        return;
    }

    if (state != NET_DHCP_BOUND && state != NET_DHCP_RENEWING &&
        state != NET_DHCP_REBINDING) {
        return;
    }
    if (lease.lease_seconds == 0) {
        state = NET_DHCP_FAILED;
        return;
    }

    uint64_t lease_ms = (uint64_t)lease.lease_seconds * 1000u;
    uint64_t elapsed = now_ms - lease_start_ms;
    uint64_t t1 = lease_ms / 2u;
    uint64_t t2 = (lease_ms * 7u) / 8u;

    if (elapsed >= lease_ms) {
        enter_selecting();
        return;
    }

    if (state == NET_DHCP_BOUND) {
        if (elapsed >= t2) {
            state = NET_DHCP_REBINDING;
            last_send_ms = now_ms;
            (void)send_request(lease.address, lease.server, lease.address, 1);
        } else if (elapsed >= t1) {
            state = NET_DHCP_RENEWING;
            last_send_ms = now_ms;
            (void)send_request(lease.address, lease.server, lease.address, 0);
        }
        return;
    }

    if (state == NET_DHCP_RENEWING && elapsed >= t2) {
        state = NET_DHCP_REBINDING;
        last_send_ms = now_ms;
        (void)send_request(lease.address, lease.server, lease.address, 1);
        return;
    }

    if (now_ms - last_send_ms < DHCP_RETRY_INTERVAL_MS) return;
    last_send_ms = now_ms;

    if (state == NET_DHCP_RENEWING) {
        (void)send_request(lease.address, lease.server, lease.address, 0);
    } else {
        (void)send_request(lease.address, lease.server, lease.address, 1);
    }
}

net_dhcp_state_t net_dhcp_state(void) {
    return state;
}

const net_dhcp_lease_t *net_dhcp_lease(void) {
    if (state == NET_DHCP_BOUND || state == NET_DHCP_RENEWING ||
        state == NET_DHCP_REBINDING) {
        return &lease;
    }
    return 0;
}

const char *net_dhcp_state_string(net_dhcp_state_t current) {
    switch (current) {
        case NET_DHCP_IDLE: return "idle";
        case NET_DHCP_SELECTING: return "selecting";
        case NET_DHCP_REQUESTING: return "requesting";
        case NET_DHCP_BOUND: return "bound";
        case NET_DHCP_RENEWING: return "renewing";
        case NET_DHCP_REBINDING: return "rebinding";
        case NET_DHCP_FAILED: return "failed";
        default: return "unknown DHCP state";
    }
}
