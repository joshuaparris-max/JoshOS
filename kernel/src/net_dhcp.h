#ifndef JOSHOS_NET_DHCP_H
#define JOSHOS_NET_DHCP_H

#include <stdint.h>

#include "net_stack.h"

typedef enum {
    NET_DHCP_IDLE = 0,
    NET_DHCP_SELECTING,
    NET_DHCP_REQUESTING,
    NET_DHCP_BOUND,
    NET_DHCP_RENEWING,
    NET_DHCP_REBINDING,
    NET_DHCP_FAILED
} net_dhcp_state_t;

typedef struct {
    uint8_t address[4];
    uint8_t netmask[4];
    uint8_t gateway[4];
    uint8_t server[4];
    uint32_t lease_seconds;
} net_dhcp_lease_t;

void net_dhcp_init(void);
net_stack_status_t net_dhcp_start(
    uint32_t device_id,
    const uint8_t mac[6],
    uint64_t now_ms);
void net_dhcp_poll(uint64_t now_ms);
net_dhcp_state_t net_dhcp_state(void);
const net_dhcp_lease_t *net_dhcp_lease(void);
const char *net_dhcp_state_string(net_dhcp_state_t state);

#endif
