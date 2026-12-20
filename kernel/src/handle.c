#include "handle.h"

/* Tokens never repeat, including after table reset or process-slot reuse.
 * They are identifiers, not secrets: only lookup in the owning table grants
 * authority. Tables remain single-owner; global token issuance is atomic. */
static uint64_t next_token = 1;
static uint64_t issue_token(void) {
    uint64_t n = __atomic_load_n(&next_token, __ATOMIC_RELAXED);
    for (;;) {
        if (!n || n == UINT64_MAX) return 0;
        if (__atomic_compare_exchange_n(&next_token, &n, n + 1u, 0,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return n;
    }
}
static uint32_t allowed_rights(handle_kind_t kind) {
    if (kind == HANDLE_CONSOLE) return HANDLE_WRITE;
    if (kind == HANDLE_INPUT) return HANDLE_READ | HANDLE_QUERY;
    if (kind == HANDLE_PCI_INVENTORY) return HANDLE_QUERY;
    if (kind == HANDLE_WORKSPACE || kind == HANDLE_FILE) return HANDLE_READ | HANDLE_WRITE;
    if (kind == HANDLE_PROGRAM) return HANDLE_EXEC;
    if (kind == HANDLE_DISPLAY) return HANDLE_WRITE | HANDLE_QUERY;
    return 0;
}
void handle_reset(handle_table_t *table) {
    if (!table) return;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i)
        table->entries[i] = (handle_entry_t){0};
}
uint64_t handle_grant_object(handle_table_t *table, handle_kind_t kind, uint32_t rights, uint32_t object) {
    if (!table || !rights || (rights & ~allowed_rights(kind))) return 0;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        if (table->entries[i].token) continue;
        uint64_t token = issue_token();
        if (!token) return 0;
        table->entries[i] = (handle_entry_t){token, kind, rights, object};
        return token;
    }
    return 0;
}
uint64_t handle_grant(handle_table_t *table, handle_kind_t kind, uint32_t rights) {
    if (kind == HANDLE_FILE) return 0;
    return handle_grant_object(table, kind, rights, 0);
}
int handle_lookup(const handle_table_t *table, uint64_t token, handle_entry_t *out) {
    if (!table || !token || !out) return 0;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        if (table->entries[i].token != token) continue;
        *out = table->entries[i];
        return 1;
    }
    return 0;
}
uint64_t handle_find(const handle_table_t *table, handle_kind_t kind, uint32_t rights) {
    if (!table || !rights || kind == HANDLE_FILE) return 0;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        const handle_entry_t *e = &table->entries[i];
        if (e->token && e->kind == kind && (e->rights & rights) == rights) return e->token;
    }
    return 0;
}
int handle_allows(const handle_table_t *table, uint64_t token,
                  handle_kind_t kind, uint32_t rights) {
    if (!table || !token || !rights) return 0;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        const handle_entry_t *entry = &table->entries[i];
        if (entry->token == token)
            return entry->kind == kind && (entry->rights & rights) == rights;
    }
    return 0;
}
int handle_has_right(const handle_table_t *table, handle_kind_t kind, uint32_t rights) {
    if (!table || !rights) return 0;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        const handle_entry_t *entry = &table->entries[i];
        if (entry->token && entry->kind == kind && (entry->rights & rights) == rights)
            return 1;
    }
    return 0;
}
uint64_t handle_attenuate(handle_table_t *table, uint64_t source, uint32_t rights) {
    if (!table || !source || !rights) return 0;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        handle_entry_t *entry = &table->entries[i];
        if (entry->token == source && (entry->rights & rights) == rights)
            return handle_grant_object(table, entry->kind, rights, entry->object);
    }
    return 0;
}
int handle_close(handle_table_t *table, uint64_t token) {
    if (!table || !token) return 0;
    for (uint32_t i = 0; i < HANDLE_CAPACITY; ++i) {
        if (table->entries[i].token != token) continue;
        table->entries[i] = (handle_entry_t){0};
        return 1;
    }
    return 0;
}
