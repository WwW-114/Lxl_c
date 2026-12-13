#ifndef PEER_BUFFER_H
#define PEER_BUFFER_H

#include <stddef.h>

/*
 * 三种后端互斥选择：
 *   PEER_BUFFER_ORIGINAL : peer 原有的 recv_buff + 动态 send_buff
 *   PEER_BUFFER_RING     : 连续环形缓冲区
 *   PEER_BUFFER_CHAIN    : 分块链式缓冲区
 *
 * 宏必须在 CMake target 级定义，不能让某个 .c 自己 #define，
 * 否则 peer_t 在不同编译单元里的布局会不一致。
 */

#if (defined(PEER_BUFFER_ORIGINAL) + \
     defined(PEER_BUFFER_RING) +     \
     defined(PEER_BUFFER_CHAIN)) != 1
#error "select exactly one of PEER_BUFFER_ORIGINAL / PEER_BUFFER_RING / PEER_BUFFER_CHAIN"
#endif

#if defined(PEER_BUFFER_RING)

typedef struct peer_buffer {
  char *data;
  size_t cap;
  size_t read_pos;
  size_t size;
  size_t min_cap;
  size_t max_cap;
  size_t prepared;
  size_t grow_count;
  size_t shrink_count;
  size_t bytes_moved;
} peer_buffer_t;

#elif defined(PEER_BUFFER_CHAIN)

typedef struct peer_block peer_block_t;

struct peer_block {
  peer_block_t *next;
  char *data;
  size_t cap;
  size_t begin;
  size_t end;
};

typedef struct peer_buffer {
  peer_block_t *head;
  peer_block_t *tail;
  size_t size;
  size_t cap;
  size_t block_count;
  size_t initial_chunk;
  size_t next_block_size;
  size_t max_chunk;
  size_t min_cap;
  size_t max_cap;
  size_t prepared;
  size_t grow_count;
  size_t shrink_count;
  size_t bytes_moved;
} peer_buffer_t;

#else /* PEER_BUFFER_ORIGINAL */

typedef struct peer_buffer {
  char *data;
  size_t cap;
  size_t len;
  size_t sent;
  size_t max_cap;
  size_t prepared;
  size_t initial_cap;
  int fixed;
  int owns;
  size_t grow_count;
  size_t bytes_moved;
} peer_buffer_t;

#endif

int peer_buffer_init_recv(peer_buffer_t *buf, char *fixed_storage,
                          size_t fixed_size, size_t initial_cap,
                          size_t max_cap);
int peer_buffer_init_send(peer_buffer_t *buf, size_t initial_cap,
                          size_t max_cap);
void peer_buffer_destroy(peer_buffer_t *buf);

size_t peer_buffer_readable(const peer_buffer_t *buf);
size_t peer_buffer_capacity(const peer_buffer_t *buf);
size_t peer_buffer_max_capacity(const peer_buffer_t *buf);
int peer_buffer_empty(const peer_buffer_t *buf);

char *peer_buffer_writable(peer_buffer_t *buf, size_t *space);
int peer_buffer_commit(peer_buffer_t *buf, size_t n);
int peer_buffer_append(peer_buffer_t *buf, const char *data, size_t len);
int peer_buffer_can_accept(const peer_buffer_t *buf, size_t len);

const char *peer_buffer_readable_span(const peer_buffer_t *buf, size_t *len);
size_t peer_buffer_peek(const peer_buffer_t *buf, size_t offset,
                        char *out, size_t max_len);
int peer_buffer_consume(peer_buffer_t *buf, size_t n);
size_t peer_buffer_read(peer_buffer_t *buf, char *out, size_t max_len);
size_t peer_buffer_find(const peer_buffer_t *buf, char ch);

void peer_buffer_clear(peer_buffer_t *buf);
void peer_buffer_maybe_shrink(peer_buffer_t *buf);

size_t peer_buffer_block_count(const peer_buffer_t *buf);
size_t peer_buffer_grow_count(const peer_buffer_t *buf);
size_t peer_buffer_shrink_count(const peer_buffer_t *buf);
size_t peer_buffer_bytes_moved(const peer_buffer_t *buf);
const char *peer_buffer_kind(void);

#endif
