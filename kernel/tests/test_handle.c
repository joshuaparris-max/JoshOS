#include <assert.h>
#include <stdio.h>
#include "handle.h"
int main(void) {
    handle_table_t a = {0}, b = {0};
    assert(!handle_grant(&a, HANDLE_CONSOLE, HANDLE_READ));
    assert(!handle_grant(&a, HANDLE_INPUT, 0));
    uint64_t token = handle_grant(&a, HANDLE_INPUT, HANDLE_READ | HANDLE_QUERY);
    uint64_t other = handle_grant(&b, HANDLE_INPUT, HANDLE_READ);
    assert(token && other && token != other);
    assert(handle_allows(&a, token, HANDLE_INPUT, HANDLE_READ));
    assert(!handle_allows(&b, token, HANDLE_INPUT, HANDLE_READ));
    assert(!handle_allows(&a, token, HANDLE_CONSOLE, HANDLE_READ));
    uint64_t child = handle_attenuate(&a, token, HANDLE_READ);
    assert(child && handle_allows(&a, child, HANDLE_INPUT, HANDLE_READ));
    assert(!handle_attenuate(&a, child, HANDLE_QUERY));
    assert(handle_close(&a, token) && !handle_close(&a, token));
    assert(!handle_allows(&a, token, HANDLE_INPUT, HANDLE_READ));
    assert(handle_has_right(&a, HANDLE_INPUT, HANDLE_READ));
    assert(!handle_has_right(&a, HANDLE_INPUT, HANDLE_QUERY));
    handle_reset(&a);
    assert(!handle_allows(&a, child, HANDLE_INPUT, HANDLE_READ));
    assert(!handle_grant(&a, HANDLE_PCI_INVENTORY, HANDLE_WRITE));
    uint64_t inventory = handle_grant(&a, HANDLE_PCI_INVENTORY, HANDLE_QUERY);
    assert(inventory && handle_has_right(&a, HANDLE_PCI_INVENTORY, HANDLE_QUERY));
    assert(!handle_has_right(&b, HANDLE_PCI_INVENTORY, HANDLE_QUERY));
    assert(handle_close(&a, inventory));
    for (unsigned i = 0; i < HANDLE_CAPACITY; ++i) {
        uint64_t next = handle_grant(&a, HANDLE_CONSOLE, HANDLE_WRITE);
        assert(next && next != child && next != token);
    }
    assert(!handle_grant(&a, HANDLE_CONSOLE, HANDLE_WRITE));
    handle_reset(&a);
    assert(!handle_has_right(&a, HANDLE_CONSOLE, HANDLE_WRITE));
    puts("Process handle isolation, attenuation, revocation and exhaustion passed");
    return 0;
}
