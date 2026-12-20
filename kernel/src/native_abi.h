#ifndef JOSH_NATIVE_ABI_H
#define JOSH_NATIVE_ABI_H
/* ABI 0.5: new calls return nonnegative results, or the negative codes
 * below. Legacy calls 1–5 retain their ABI 0.2 UINT64_MAX error sentinel. */
#define JOSH_SYS_ABI 8
#define JOSH_SYS_HANDLE_GET 9
#define JOSH_SYS_HANDLE_DUP 10
#define JOSH_SYS_HANDLE_CLOSE 11
#define JOSH_SYS_INPUT_WAIT 12
#define JOSH_SYS_FILE_OPEN 13
#define JOSH_SYS_FILE_READ 14
#define JOSH_SYS_FILE_WRITE 15
#define JOSH_SYS_SPAWN 16
#define JOSH_SYS_WAIT 17
#define JOSH_SYS_CONSOLE_WRITE 18
#define JOSH_SYS_PARENT 19
#define JOSH_SYS_IPC_SEND 20
#define JOSH_SYS_IPC_RECV 21
#define JOSH_SYS_DISPLAY_INFO 22
#define JOSH_SYS_DISPLAY_RECT 23
#define JOSH_SYS_DISPLAY_TILE 24
#define JOSH_ERR_DENIED (-2L)
#define JOSH_ERR_INVALID (-3L)
#define JOSH_ERR_RESOURCE (-4L)
#define JOSH_ERR_IO (-5L)
#define JOSH_ERR_NOT_FOUND (-6L)
#define JOSH_RIGHT_READ 1
#define JOSH_RIGHT_WRITE 2
#define JOSH_RIGHT_QUERY 4
#define JOSH_RIGHT_EXEC 8
#define JOSH_KIND_CONSOLE 1
#define JOSH_KIND_INPUT 2
#define JOSH_KIND_WORKSPACE 4
#define JOSH_KIND_PROGRAM 5
#define JOSH_KIND_DISPLAY 7
#define JOSH_OPEN_READ 1
#define JOSH_OPEN_WRITE 2
#define JOSH_OPEN_CREATE 4
#define JOSH_OPEN_TRUNC 8
#define JOSH_PROGRAM_SHELL 1
#define JOSH_PROGRAM_HELLO 2
#define JOSH_PROGRAM_FAIL 3
#define JOSH_PROGRAM_TILE_A 4
#define JOSH_PROGRAM_TILE_B 5
#define JOSH_IO_MAX 512
#define JOSH_INPUT_MAX_TICKS 6000
#define JOSH_IPC_MAX 256
#include <stdint.h>
typedef struct {
    uint64_t sender;
    uint32_t length;
    uint32_t reserved;
    uint8_t bytes[JOSH_IPC_MAX];
} josh_ipc_packet_t;
typedef struct { uint32_t x, y, width, height, rgb; } josh_display_rect_t;
typedef struct { uint32_t x, y, scale; uint32_t pixels[64]; } josh_display_tile_t;
#endif
