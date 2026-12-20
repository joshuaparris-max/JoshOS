#ifndef JOSHOS_HANDLE_H
#define JOSHOS_HANDLE_H
#include <stdint.h>
#define HANDLE_CAPACITY 8u
#define HANDLE_READ 1u
#define HANDLE_WRITE 2u
#define HANDLE_QUERY 4u
#define HANDLE_EXEC 8u

/* Initial real static kernel objects. File objects will require an explicit
 * retained-reference and destructor contract before being added. */
typedef enum { HANDLE_NONE = 0, HANDLE_CONSOLE, HANDLE_INPUT, HANDLE_PCI_INVENTORY,
    HANDLE_WORKSPACE, HANDLE_PROGRAM, HANDLE_FILE, HANDLE_DISPLAY } handle_kind_t;
typedef struct {
    uint64_t token;
    handle_kind_t kind;
    uint32_t rights;
    uint32_t object;
} handle_entry_t;
typedef struct { handle_entry_t entries[HANDLE_CAPACITY]; } handle_table_t;

void handle_reset(handle_table_t *table);
uint64_t handle_grant_object(handle_table_t *table, handle_kind_t kind,
                             uint32_t rights, uint32_t object);
int handle_lookup(const handle_table_t *table, uint64_t token, handle_entry_t *out);
uint64_t handle_find(const handle_table_t *table, handle_kind_t kind, uint32_t rights);
uint64_t handle_grant(handle_table_t *table, handle_kind_t kind, uint32_t rights);
int handle_allows(const handle_table_t *table, uint64_t token,
                  handle_kind_t kind, uint32_t rights);
int handle_has_right(const handle_table_t *table, handle_kind_t kind, uint32_t rights);
uint64_t handle_attenuate(handle_table_t *table, uint64_t source, uint32_t rights);
int handle_close(handle_table_t *table, uint64_t token);
#endif
