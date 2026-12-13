#include "unb/peer_buffer.h"

#include <stdlib.h>
#include <string.h>

/* ======================================================================
 * RingBuffer 后端
 * ====================================================================== */

#if defined(PEER_BUFFER_RING)

static int ring_rebuild(peer_buffer_t *b, size_t new_cap, int count_stats) {
  if (!b || new_cap == 0 || new_cap < b->size || new_cap < b->min_cap || new_cap > b->max_cap) {
    return -1;
  }

  char *new_data = (char*)malloc(new_cap);
  if (!new_data) return -1;

  if (b->size > 0) {
    size_t first = b->cap - b->read_pos;
    if (first > b->size) first = b->size;

    memcpy(new_data, b->data + b->read_pos, first);
    if(b->size > first) {
      memcpy(new_data + first, b->data, b->size - first);
    }
  }

  size_t old_cap = b->cap;
  free(b->data);
  b->data = new_data;
  b->cap = new_cap;
  b->read_pos = 0;
  b->bytes_moved += b->size;

  if (count_stats) {
    if (new_cap > old_cap) b->grow_count++;
    else if (new_cap < old_cap) b->shrink_count++;  
  }
  
  return 0;
}

static int ring_grow_to (peer_buffer_t *b, size_t required) {
  if (required <= b->cap) return 0;
  if (required > b->max_cap) return -1;

  size_t target = b->cap ? b->cap : b->min_cap;

  while (target < required) {
    size_t next = target * 2;
    if (next <= target) {
      target = required;
      break;
    }
    if (next > b->max_cap) next = b->max_cap;
    target = next;
  }

  if (target < required) target = required;
  if (target < b->min_cap) target = b->min_cap;
  if (target > b->max_cap) return -1;

  return ring_rebuild(b, target, 1);
}

static int ring_init(peer_buffer_t *b, size_t initial, size_t max) {
  if (!b || initial == 0 || max < initial) {
    return -1;
  }

  memset(b, 0, sizeof(*b));
  b->min_cap = initial;
  b->max_cap = max;
  b->data = (char*)malloc(initial);
  if(!b->data) return -1;
  b->cap = initial;

  return 0;
}

int peer_buffer_init_recv(peer_buffer_t *b, char *fixed_storage,
                          size_t fixed_size, size_t initial, size_t max) {
  (void)fixed_storage;
  (void)fixed_size;
  return ring_init(b, initial, max);
}

int peer_buffer_init_send(peer_buffer_t *b, size_t initial, size_t max) {
  return ring_init(b, initial, max);
}

void peer_buffer_destroy(peer_buffer_t *b) {
  if(!b) return;
  free(b->data);
  memset(b, 0, sizeof(*b));
}

char* peer_buffer_writable(peer_buffer_t *b, size_t *space) {
  if (!b || !space) {
    return NULL;
  }
  *space = 0;

  if (b->size >= b->max_cap) return NULL;

  size_t avail = b->max_cap - b->size;
  size_t want = avail < 512 ? avail : 512;
  if (want == 0) return NULL;

  if (b->cap - b->size < want) {
    (void)ring_grow_to(b, b->size + want);
  }

  size_t free_space = b->cap - b->size;
  if (free_space == 0) return NULL;

  size_t wpos = (b->read_pos + b->size) % b->cap;
  size_t tail = b->cap - wpos;
  
  if (tail < free_space && tail < want) {
    if (ring_rebuild(b, b->cap, 0) == 0) {
      wpos = (b->read_pos + b->size) % b->cap;
      tail = b->cap - wpos;
    }
  }

  if (tail > free_space) tail = free_space;

  b->prepared = tail;
  *space = tail;
  return b->data + wpos;
}

int peer_buffer_commit(peer_buffer_t *b, size_t n) {
  if (!b || n > b->prepared) return -1;
  if (n > b->max_cap - b->size) return -1;

  b->size += n;
  b->prepared = 0;
  return 0;
}

int peer_buffer_append(peer_buffer_t *b, const char *data, size_t len) {
  if (!b || (len > 0 && !data)) return -1;
  if (len > b->max_cap - b->size) return -1;
  if (ring_grow_to(b, b->size + len) < 0) return -1;

  size_t wpos = (b->read_pos + b->size) % b->cap;
  size_t first = b->cap - wpos;
  if (first > len) first = len;

  if (first > 0) memcpy(b->data + wpos, data, first);
  if (len > first) memcpy(b->data, data + first, len - first);

  b->size += len;
  b->prepared = 0;
  return 0; 
}

int peer_buffer_can_accept(const peer_buffer_t *b, size_t len) {
  if (!b) return 0;
  return b->size <= b->max_cap && len <= b->max_cap - b->size;
}

size_t peer_buffer_readable(const peer_buffer_t *b) {
  return b ? b->size : 0;
}

size_t peer_buffer_capacity(const peer_buffer_t *b) {
  return b ? b->cap : 0;
}

size_t peer_buffer_max_capacity(const peer_buffer_t *b) {
  return b ? b->max_cap : 0;
}

int peer_buffer_empty(const peer_buffer_t *b) {
  return !b || b->size == 0;
}

const char* peer_buffer_readable_span(const peer_buffer_t *b, size_t *len) {
  if (len) *len = 0;
  if (!b || b->size == 0) return NULL;

  size_t tail = b->cap - b->read_pos;
  size_t n = b->size < tail ? b->size : tail;
  if (len) *len = n;
  return b->data + b->read_pos;
}

size_t peer_buffer_peek(const peer_buffer_t *b, size_t offset, char *out, size_t max_len) {
  if (!b || !out || max_len == 0 || offset >= b->size) return 0;

  size_t n = b->size - offset;
  if (n > max_len) n = max_len;

  size_t start = (b->read_pos + offset) % b->cap;
  size_t first = b->cap - start;
  if (first > n) first = n;

  if (first > 0) memcpy(out, b->data + start, first);
  if (n > first) memcpy(out + first, b->data, n - first);

  return n; 
}

int peer_buffer_consume(peer_buffer_t *b, size_t n) {
  if (!b || n > b->size) return -1;

  b->read_pos = (b->read_pos + n) % b->cap;
  b->size -= n;
  b->prepared = 0;

  if (b->size == 0) {
    b->read_pos = 0;
  } else if (n > 0) {
    peer_buffer_maybe_shrink(b);
  }

  return 0;
}

size_t peer_buffer_read(peer_buffer_t *b, char *out, size_t max_len) {
  size_t n = peer_buffer_peek(b, 0, out, max_len);
  if (n > 0) (void)peer_buffer_consume(b, n);
  return n;
}

size_t peer_buffer_find(const peer_buffer_t *b, char ch) {
  if (!b || b->size == 0) return (size_t)-1;

  size_t first_len = b->cap - b->read_pos;
  if (first_len > b->size) first_len = b->size;

  const char *p = (const char*)memchr(b->data + b->read_pos, (unsigned char)ch, first_len);
  if (p) return (size_t)(p - (b->data + b->read_pos));

  if (b->size > first_len) { 
    p = (const char*)memchr(b->data, (unsigned char)ch, b->size - first_len);
    if (p) return first_len + (size_t)(p - b->data);
  }

  return (size_t)-1;
}

void peer_buffer_clear(peer_buffer_t *b) {
  if(!b) return;
  b->read_pos = 0;
  b->size = 0;
  b->prepared = 0;
}

void peer_buffer_maybe_shrink(peer_buffer_t *b) {
  if (!b || b->cap <= b->min_cap || b->size == 0) return;
  if (b->size > b->cap / 4) return;

  size_t target = b->size * 2;
  if (target < b->min_cap) target = b->min_cap;
  if (b->cap / 2 < target) return;

  (void)ring_rebuild(b, target, 1);
}

size_t peer_buffer_block_count(const peer_buffer_t *b) {
  (void)b;
  return 1;
}

size_t peer_buffer_grow_count(const peer_buffer_t *b) {
  return b ? b->grow_count : 0;
}

size_t peer_buffer_shrink_count(const peer_buffer_t *b) {
  return b ? b->shrink_count : 0;
}

size_t peer_buffer_bytes_moved(const peer_buffer_t *b) {
  return b ? b->bytes_moved : 0;
}

const char *peer_buffer_kind(void) {
  return "ring";
}

/* ======================================================================
 * ChainBuffer 后端
 * ====================================================================== */

#elif defined(PEER_BUFFER_CHAIN)

static peer_block_t* chain_new_block(size_t cap) {
  if (cap == 0) return NULL;

  peer_block_t *blk = (peer_block_t*)calloc(1, sizeof(*blk));
  if (!blk) return NULL;

  blk->data = (char*)malloc(cap);
  if (!blk->data) {
    free(blk);
    return NULL;
  }

  blk->cap = cap;
  return blk;
}

static void chain_free_all(peer_buffer_t *b) {
  peer_block_t *p = b->head;

  while (p) {
    peer_block_t *next = p->next;
    free(p->data);
    free(p);
    p = next;
  }

  b->head = NULL;
  b->tail = NULL;
  b->cap = 0;
  b->block_count = 0;
}

static int chain_init(peer_buffer_t *b, size_t initial, size_t max) {
  if (!b || initial == 0 || max < initial) return -1;

  memset(b, 0, sizeof(*b));
  b->min_cap = initial;
  b->initial_chunk = initial;
  b->max_cap = max;
  b->max_chunk = max < (64 * 1024) ? max : (64 * 1024);
  if (b->max_chunk < initial) b->max_chunk = initial;

  peer_block_t *blk = chain_new_block(initial);
  if (!blk) return -1;

  b->head = b->tail = blk;
  b->cap = initial;
  b->block_count = 1;
  
  return 0;
}

int peer_buffer_init_recv(peer_buffer_t *b, char *fixed_storage,
                          size_t fixed_size, size_t initial, size_t max) {
  (void)fixed_storage;
  (void)fixed_size;
  return chain_init(b, initial, max);
}

int peer_buffer_init_send(peer_buffer_t *b, size_t initial, size_t max) {
  return chain_init(b, initial, max);
}

static peer_block_t* chain_alloc_block(peer_buffer_t *b, size_t min_needed) {
  if (b->cap >= b->max_cap) return NULL;

  size_t cap = b->next_block_size;
  if (cap < b->initial_chunk) cap = b->initial_chunk;
  if (cap > b->max_chunk) cap = b->max_chunk;
  if (cap == 0) cap = 1;

  size_t room = b->max_cap - b->cap;
  if (cap > room) cap = room;
  if (cap == 0) return NULL;

  peer_block_t *blk = chain_new_block(cap);
  if (!blk) return NULL;

  if (b->tail) b->tail->next = blk;
  else b->head = blk;
  b->tail = blk;

  b->cap += cap;
  b->grow_count++;
  b->block_count++;

  size_t next = b->next_block_size * 2;
  if (next < b->initial_chunk) next = b->initial_chunk;
  if (next > b->max_chunk) next = b->max_chunk;
  b->next_block_size = next;

  return blk;
}

static int chain_reset_empty(peer_buffer_t *b) {
  size_t cap = b->initial_chunk;
  if(cap > b->max_cap) cap = b->max_cap;

  peer_block_t *blk = chain_new_block(cap);

  chain_free_all(b);
  b->size = 0;
  b->prepared = 0;
  b->next_block_size = b->initial_chunk;
  b->shrink_count++;

  if(!blk) return -1;

  b->head = b->tail = blk;
  b->cap = cap;
  b->block_count = 1;
  return 0;
}

void peer_buffer_destroy(peer_buffer_t *b) {
  if(!b) return;
  chain_free_all(b);
  memset(b, 0, sizeof(*b));
}

char* peer_buffer_writable(peer_buffer_t *b, size_t *space) {
  if (!b || !space) return NULL;
  *space = 0;

  if (b->size >= b->max_cap) return NULL;

  if (!b->tail || b->tail->end == b->tail->cap) {
    size_t want = b->max_cap - b->size;
    if (want > 512) want = 512;
    if (want == 0) return NULL;
    if (chain_alloc_block(b, want)) return NULL;
  }

  size_t n = b->tail->cap - b->tail->end;
  size_t room = b->max_cap - b->size;
  if (n > room) n = room;
  if (n == 0) return NULL;

  b->prepared = n;
  *space = n;
  return b->tail->data + b->tail->end;
}

int peer_buffer_commit(peer_buffer_t *b, size_t n) {
  if(!b || !b->tail || n > b->prepared) return -1;
  if(n > b->max_cap - b->size) return -1;

  b->tail->end += n;
  b->size += n;
  b->prepared = 0;
  return 0;
}

int peer_buffer_append(peer_buffer_t *b, const char *data, size_t len) {
  if (!b || (len > 0 && !data)) return -1;
  if (len > b->max_cap - b->size) return -1;

  while (len > 0) {
    if (!b->tail || b->tail->end == b->tail->cap) {
      if (!chain_alloc_block(b, len)) return -1;
    }

    size_t take = b->tail->cap - b->tail->end;
    if (take > len) take = len;

    memcpy(b->tail->data + b->tail->end, data, take);
    b->tail->end += take;
    b->size += take;
    
    data += take;
    len -= take;
  }

  b->prepared = 0;
  return 0;
}

int peer_buffer_can_accept(const peer_buffer_t *b, size_t len) {
  if(!b) return 0;
  return b->size <= b->max_cap && len <= b->max_cap - b->size;
}

size_t peer_buffer_readable(const peer_buffer_t *b) {
  return b ? b->size : 0;
}

size_t peer_buffer_capacity(const peer_buffer_t *b) {
  return b ? b->cap : 0;
}

size_t peer_buffer_max_capacity(const peer_buffer_t *b) {
  return b ? b->max_cap : 0;
}

int peer_buffer_empty(const peer_buffer_t *b) {
  return !b || b->size == 0;
}

const char* peer_buffer_readable_span(const peer_buffer_t *b, size_t *len) {
  if (len) *len = 0;
  if (!b || !b->head || b->size == 0) return NULL;

  size_t n = b->head->end - b->head->begin;
  if (n == 0) return NULL;

  if (len) *len = n;
  return b->head->data + b->head->begin;
}

size_t peer_buffer_peek(const peer_buffer_t *b, size_t offset, char *out, size_t max_len) {
  if (!b || !out || offset >= b->size) return 0;

  size_t copied = 0;

  for(peer_block_t *p = b->head; p && copied < max_len; p = p->next) {
    size_t avail = p->end - p->begin;
    if (offset >= avail) {
      offset -= avail;
      continue;
    }

    size_t take = avail - offset;
    if (take > max_len - copied) take = max_len - copied;

    memcpy(out + copied, p->data + p->begin + offset, take);
    copied += take;
    offset = 0;
  }

  return copied;
}

int peer_buffer_consume(peer_buffer_t *b, size_t n) {
  if (!b || n > b->size) return -1;

  while (n > 0) {
    if (!b->head) return -1;

    size_t avail = b->head->end - b->head->begin;

    if (avail == 0) {
      peer_block_t *dead = b->head;
      b->head = b->head->next;
      if (!b->head) b->tail = NULL;
      b->cap -= dead->cap;
      b->block_count--;
      free(dead->data);
      free(dead);
      continue;
    }

    size_t take = avail < n ? avail : n;
    b->head->begin += take;
    b->size -= take;
    n -= take;
    
    if (b->head->begin == b->head->end) {
      if (b->head->next) {
        peer_block_t *dead = b->head;
        b->head = dead->next;
        b->cap -= dead->cap;
        b->block_count--;
        b->shrink_count++;
        free(dead->data);
        free(dead);
      } else {
        b->head->begin = 0;
        b->head->end = 0;
      }
    }
  }

  b->prepared = 0;

  if (b->size == 0) {
    b->next_block_size = b->initial_chunk;
    if (b->cap > b->min_cap) {
      (void)chain_reset_empty(b);
    } else {
      peer_buffer_maybe_shrink(b);
    }
  }

  return 0;
}

size_t peer_buffer_read(peer_buffer_t *b, char *out, size_t max_len) {
  size_t n = peer_buffer_peek(b, 0, out, max_len);
  if (n > 0) (void)peer_buffer_consume(b, n);
  return n;
} 

size_t peer_buffer_find(const peer_buffer_t *b, char ch) {
  if (!b || b->size == 0) return (size_t)-1;

  size_t base = 0;

  for(peer_block_t *p = b->head; p; p = p->next) {
    size_t avail = p->end - p->begin;
    if (avail == 0) continue;

    const char *hit = (const char*)memchr(p->data + p->begin, (unsigned char)ch, avail);

    if (hit != NULL) {
      return base + (size_t)(hit - (p->data + p->begin));
    }

    base += avail;
  }
  
  return (size_t)-1;
}

void peer_buffer_clear(peer_buffer_t *b) {
  if (!b) return;

  b->prepared = 0;
  
  if (b->cap > b->min_cap) {
    (void)chain_reset_empty(b);
    return;
  }

  b->size = 0;
  
  if (b->head) {
    peer_block_t *extra = b->head->next;
    b->head->next = NULL;
    b->head->begin = b->head->end = 0;
    b->tail = b->head;

    while (extra) {
      peer_block_t *nxt = extra->next;
      b->cap -= extra->cap;
      b->block_count--;
      free(extra->data);
      free(extra);
      extra = nxt;
    } 
  }
}

static void chain_compact(peer_buffer_t *b) {
  if (!b || b->size == 0) return;

  size_t total = b->size;
  char *tmp = (char*)malloc(total);
  if (!tmp) return;

  if (peer_buffer_peek(b, 0, tmp, total) != total) {
    free(tmp);
    return;
  }

  peer_buffer_t nb;
  if (chain_init(&nb, b->min_cap, b->max_cap) < 0) {
    free(tmp);
    return;
  }

  if (peer_buffer_append(&nb, tmp, total) < 0) {
    peer_buffer_destroy(&nb);
    free(tmp);
    return;
  }

  size_t nb_grow = nb.grow_count;

  chain_free_all(b);
  b->head = nb.head;
  b->tail = nb.tail;
  b->size = nb.size;
  b->cap = nb.cap;
  b->block_count = nb.block_count;
  b->next_block_size = nb.next_block_size;
  b->prepared = 0;
  b->grow_count += nb_grow;
  b->shrink_count += 1;
  b->bytes_moved += total;

  memset(&nb, 0, sizeof(nb));
  free(tmp);
}

void peer_buffer_maybe_shrink(peer_buffer_t *b) {
  if (!b) return;

  if (b->size == 0) {
    if (b->cap > b->min_cap) {
      (void)chain_reset_empty(b);
    }
    return;
  }

  if (b->cap <= b->min_cap * 2) return;
  if (b->size > b->cap / 4) return;

  chain_compact(b);
}

size_t peer_buffer_block_count(const peer_buffer_t *b) {
  return b ? b->block_count : 0;
}

size_t peer_buffer_grow_count(const peer_buffer_t *b) {
  return b ? b->grow_count : 0;
}

size_t peer_buffer_shrink_count(const peer_buffer_t *b) {
  return b ? b->shrink_count : 0;
}

size_t peer_buffer_bytes_moved(const peer_buffer_t *b) {
  return b ? b->bytes_moved : 0;
}

const char *peer_buffer_kind(void) {
  return "chain";
}

/* ======================================================================
 * 原有缓冲区后端
 * ====================================================================== */

#else /* PEER_BUFFER_ORIGINAL */

int peer_buffer_init_recv(peer_buffer_t *b, char *fixed_storage,
                          size_t fixed_size, size_t initial, size_t max) {
  (void)initial;

  if (!b || !fixed_storage || fixed_size < 2) return -1;

  memset(b, 0, sizeof(*b));
  b->data = fixed_storage;
  b->cap = fixed_size;
  b->max_cap = max < fixed_size ? max : fixed_size;
  b->fixed = 1;
  b->owns = 0;
  b->data[0] = '\0';

  return 0;
}

int peer_buffer_init_send(peer_buffer_t *b, size_t initial, size_t max) {
  if (!b || initial == 0 || max < initial) return -1;

  memset(b, 0, sizeof(*b));
  b->max_cap = max;
  b->cap = 0;
  b->initial_cap = initial;
  b->fixed = 0;
  b->owns = 1;
  b->data = NULL;

  return 0;
}

void peer_buffer_destroy(peer_buffer_t *b) {
  if(!b) return;
  if(b->owns) free(b->data);
  memset(b, 0, sizeof(*b));
}

char* peer_buffer_writable(peer_buffer_t *b, size_t *space) {
  if (!b || !space) return NULL;
  *space = 0;

  if (!b->fixed || !b->data) return NULL;
  if (b->len + 1 >= b->cap) return NULL;

  size_t n = b->cap - b->len - 1;
  b->prepared = n;
  *space = n;

  return b->data + b->len;
}

int peer_buffer_commit(peer_buffer_t *b, size_t n) {
  if (!b || !b->fixed || !b->data) return -1;
  if (n > b->prepared) return -1;
  if (b->len + n + 1 > b->cap) return -1;

  b->len += n;
  b->data[b->len] = '\0';
  b->prepared = 0;
  
  return 0;
}

int peer_buffer_append(peer_buffer_t *b, const char *data, size_t len) {
  if (!b || (len > 0 && !data)) return -1;

  if (b->fixed) {
    if (!b->data || b->len >= b->cap) return -1;
    if (len > b->cap - b->len - 1) return -1;

    memcpy(b->data + b->len, data, len);
    b->len += len;
    b->data[b->len] = '\0';
    return 0;
  }

  if (b->sent > 0) {
    size_t remain = b->len - b->sent;

    if (remain > 0) {
      memmove(b->data, b->data + b->sent, remain);
    }

    b->bytes_moved += remain;
    b->len = remain;
    b->sent = 0;
  }

  if (len > b->max_cap - b->len) return -1;

  size_t need = b->len + len;

  if (need > b->cap) {
    size_t cap = b->cap ? b->cap : b->initial_cap;

    while (cap < need) {
      size_t next = cap * 2;
      if (next <= cap) {
        cap = need;
        break;
      }
       cap = next;
    }

    if (cap > b->max_cap) cap = b->max_cap;
    if (cap < need) return -1;

    char *p = (char*)realloc(b->data, cap);
    if (!p) return -1;

    b->data = p;
    b->cap = cap;
    b->grow_count++;
  }

  memcpy(b->data + b->len, data, len);
  b->len += len;
  b->prepared = 0;
  
  return 0;
}

int peer_buffer_can_accept(const peer_buffer_t *b, size_t len) {
  if(!b) return 0;

  if(b->fixed) {
    return b->len < b->cap && len <= b->cap - b->len - 1;
  }

  size_t used = b->len - b->sent;
  return used <= b->max_cap && len <= b->max_cap - used;
}

size_t peer_buffer_readable(const peer_buffer_t *b) {
  if(!b) return 0;
  return b->len - b->sent;
}

size_t peer_buffer_capacity(const peer_buffer_t *b) {
  return b ? b->cap : 0;
}

size_t peer_buffer_max_capacity(const peer_buffer_t *b) {
  return b ? b->max_cap : 0;
}

int peer_buffer_empty(const peer_buffer_t *b) {
  return !b || b->len == b->sent;
}

const char* peer_buffer_readable_span(const peer_buffer_t *b, size_t *len) {
  if (len) *len = 0;
  if (!b || !b->data) return NULL;

  size_t n = b->len - b->sent;
  if (n == 0) return NULL;

  if (len) *len = n;
  return b->data + b->sent;
}

size_t peer_buffer_peek(const peer_buffer_t *b, size_t offset, char *out, size_t max_len) {
  if (!b || !b->data || !out || max_len == 0) return 0;

  size_t avail = b->len - b->sent;
  if (avail <= offset) return 0;

  size_t n = avail - offset;
  if (n >= max_len) n = max_len;

  memcpy(out, b->data + b->sent + offset, n);
  return n;
}

int peer_buffer_consume(peer_buffer_t *b, size_t n) {
  if (!b || !b->data) return -1;

  if (b->fixed) {
    if (n > b->len) return -1;

    if (n > 0) {
      memmove(b->data, b->data + n, b->len - n);
      b->len -= n;
      b->data[b->len] = '\0';
    }

    b->sent = 0;
  } else {
    if (n > b->len - b->sent) return -1;
    b->sent += n;

    if (b->sent == b->len) {
      b->sent = 0;
      b->len = 0;
    }
  }

  b->prepared = 0;
  return 0;
}

size_t peer_buffer_read(peer_buffer_t *b, char *out, size_t max_len) {
  size_t n = peer_buffer_peek(b, 0, out, max_len);
  if (n > 0) (void)peer_buffer_consume(b, n);
  return n;
}

size_t peer_buffer_find(const peer_buffer_t *b, char ch) {
  if (!b || !b->data) return (size_t)-1;

  size_t avail = b->len - b->sent;
  if (avail == 0) return (size_t)-1;

  const char *p = (const char*)memchr(b->data + b->sent, (unsigned char)ch, avail);
  if (!p) return (size_t)-1;

  return (size_t)(p - (b->data + b->sent));
}

void peer_buffer_clear(peer_buffer_t *b) {
  if(!b) return;

  b->len = 0;
  b->sent = 0;
  b->prepared = 0;

  if(b->fixed && b->data) {
    b->data[0] = '\0';
  }
}

void peer_buffer_maybe_shrink(peer_buffer_t *b) {
  (void)b;
}

size_t peer_buffer_block_count(const peer_buffer_t *b) {
  (void)b;
  return 1;
}

size_t peer_buffer_grow_count(const peer_buffer_t *b) {
  return b ? b->grow_count : 0;
}

size_t peer_buffer_shrink_count(const peer_buffer_t *b) {
  (void)b;
  return 0;
}

size_t peer_buffer_bytes_moved(const peer_buffer_t *b) {
  return b ? b->bytes_moved : 0;
}

const char *peer_buffer_kind(void) {
  return "original";
}

#endif
