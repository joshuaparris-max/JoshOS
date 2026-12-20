#ifndef JOSHOS_NET_STACK_H
#define JOSHOS_NET_STACK_H

#include <stddef.h>
#include <stdint.h>

#define JOSH_NET_ARP_CACHE_SIZE 8u

typedef enum {
    NET_STACK_OK = 0,
    NET_STACK_BAD_ARGUMENT,
    NET_STACK_NOT_CONFIGURED,
    NET_STACK_NOT_FOUND,
    NET_STACK_NO_CAPACITY,
    NET_STACK_ARP_PENDING,
    NET_STACK_UNREACHABLE,
    NET_STACK_SEND_FAILED
} net_stack_status_t;

typedef enum {
    NET_ARP_FREE = 0,
    NET_ARP_PENDING,
    NET_ARP_RESOLVED
} net_arp_state_t;

typedef struct {
    uint8_t ip[4];
    uint8_t netmask[4];
    uint8_t gateway[4];
    uint8_t mac[6];
    uint32_t device_id;
    uint8_t configured;
    uint8_t link_configured;
} net_interface_t;

typedef void (*net_stack_udp_receiver_fn)(
    const uint8_t source_ip[4],
    const uint8_t destination_ip[4],
    uint16_t source_port,
    uint16_t destination_port,
    const uint8_t *payload,
    size_t payload_length,
    void *context);

void net_stack_init(void);
net_stack_status_t net_stack_configure_link(
    uint32_t device_id,
    const uint8_t mac[6]);
net_stack_status_t net_stack_configure(
    uint32_t device_id,
    const uint8_t mac[6],
    const uint8_t ip[4],
    const uint8_t netmask[4],
    const uint8_t gateway[4]);
net_stack_status_t net_stack_clear_ipv4(void);
void net_stack_set_udp_receiver(
    net_stack_udp_receiver_fn receiver,
    void *context);
net_stack_status_t net_stack_send_udp_broadcast(
    const uint8_t source_ip[4],
    uint16_t source_port,
    uint16_t destination_port,
    const void *payload,
    size_t length);
net_stack_status_t net_stack_send_udp(
    const uint8_t destination_ip[4],
    uint16_t source_port,
    uint16_t destination_port,
    const void *payload,
    size_t length);
const net_interface_t *net_stack_interface(void);
net_stack_status_t net_stack_route(
    const uint8_t destination[4],
    uint8_t next_hop[4]);
net_stack_status_t net_stack_arp_request(const uint8_t ip[4]);
net_stack_status_t net_stack_arp_lookup(
    const uint8_t ip[4],
    uint8_t mac[6]);
net_stack_status_t net_stack_icmp_echo(
    const uint8_t destination[4],
    uint16_t identifier,
    uint16_t sequence,
    const void *payload,
    size_t length);
int net_stack_icmp_reply_received(void);
const char *net_stack_status_string(net_stack_status_t status);

#endif
