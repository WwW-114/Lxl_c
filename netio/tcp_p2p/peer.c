#include "peer.h"
#include "reactor.h"
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <arpa/inet.h>

#ifdef TCP_P2P_KVSTORE
#include "kvstore.h"
#endif

#define PEER_SEND_INIT_CAP 1024
#define PEER_RECV_INIT_CAP 1024
#define PEER_SEND_MAX_CAP (1024 * 1024)
#define PEER_DRAIN_MAX (512 * 1024) /*关掉连接之前最多能读取的数据*/

#ifdef TCP_P2P_KVSTORE
#if KVSTORE_REQUEST_MAX >= BUFFER_SIZE
#error "KVSTORE_REQUEST_MAX must be smaller than BUFFER_SIZE"
#endif
#if KVSTORE_RESPONSE_MAX <= KVSTORE_VALUE_MAX
#error "KVSTORE_RESPONSE_MAX must be larger than KVSTORE_VALUE_MAX"
#endif
#if KVSTORE_MAX_CLIENTS <= 0
#error "KVSTORE_MAX_CLIENTS must be positive"
#endif

static const char KV_ERR_TOOLONG[] = "-ERR TOOLONG request too long";
static const char KV_ERR_NUL[] = "-ERR BADREQ embedded null byte";
static const char KV_ERR_INTERNAL[] = "-ERR INTERNAL internal error";
#endif

//前向声明
static int peer_process_lines(peer_node_t *node, peer_t *conn);
static void handle_accept(reactor_t *reactor, int fd, uint32_t events, void *arg);

#ifndef TCP_P2P_KVSTORE
static void handle_connect(reactor_t *reactor, int fd, uint32_t events, void *arg);
#endif

static void handle_peer_events(reactor_t *reactor, int fd, uint32_t events, void *arg);

static peer_t* peer_alloc(peer_node_t* node);
static void peer_close(peer_node_t *node, peer_t *conn, const char* reason);
static int do_read(peer_node_t *node, peer_t *conn);
static int do_write(peer_node_t *node, peer_t *conn);
static int peer_queue(peer_t *conn, const char *data, size_t length);
static void peer_update_interest(peer_t *conn, uint32_t events);
static void reject_connect(int fd, const char *msg);
static void peer_flush_before_exit(peer_node_t *node);

#ifdef TCP_P2P_KVSTORE
static int peer_send_to(peer_t *conn, const char *data, size_t length);
static void peer_list_add(peer_node_t *node, peer_t *conn);
static void peer_list_remove(peer_node_t *node, peer_t *conn);
#endif

peer_node_t* peer_node_create(reactor_t *reactor) {
  peer_node_t *node = calloc(1, sizeof(peer_node_t));
  if(!node) return NULL;
  
  node->listen_fd = -1;
  node->reactor = reactor;
  node->conn = NULL;

#ifdef TCP_P2P_KVSTORE
  node->conns = NULL;
  node->conn_count = 0;
#endif
  
  return node;
}

void peer_node_destory(peer_node_t *node) {
  if(!node) return;

#ifdef TCP_P2P_KVSTORE
  peer_flush_before_exit(node);

  while(node->conns) {
    peer_close(node, node->conns, "processing exit");
  }
#else
  if(node->conn) {
    peer_flush_before_exit(node);
    if(node->conn) {
      peer_close(node, node->conn, "processing exit");
    }
  }
#endif

  if(node->listen_fd >= 0) {
    reactor_remove(node->reactor, node->listen_fd);
    close(node->listen_fd);
    node->listen_fd = -1;
  }

  free(node);
}

static peer_t* peer_alloc(peer_node_t *node) {
  peer_t *conn = (peer_t*)calloc(1, sizeof(peer_t));
  if(!conn) return NULL;

  conn->node = node;
  conn->reactor = node->reactor;
  conn->state = PEER_DISCONNECTED;
  conn->fd = -1;

#if defined(PEER_BUFFER_ORIGINAL)
  if(peer_buffer_init_recv(&conn->recv_buf,
                           conn->recv_storage,
                           sizeof(conn->recv_storage),
                           PEER_RECV_INIT_CAP,
                           BUFFER_SIZE) < 0) {
    free(conn);
    return NULL;
  }
#else
  if(peer_buffer_init_recv(&conn->recv_buf,
                           NULL, 0,
                           PEER_RECV_INIT_CAP,
                           BUFFER_SIZE) < 0) {
    free(conn);
    return NULL;
  }
#endif

  if(peer_buffer_init_send(&conn->send_buf,
                           PEER_SEND_INIT_CAP,
                           PEER_SEND_MAX_CAP) < 0) {
    peer_buffer_destroy(&conn->recv_buf);
    free(conn);
    return NULL;
  }
  
  return conn;
}

#ifdef TCP_P2P_KVSTORE
static void peer_list_add(peer_node_t *node, peer_t *conn) {
  conn->next = node->conns;
  node->conns = conn;
  node->conn_count++;
  node->conn = conn;
}

static void peer_list_remove(peer_node_t *node, peer_t *conn) {
  peer_t **pp = &node->conns;

  while(*pp) {
    if(*pp == conn) {
      *pp = conn->next;
      conn->next = NULL;

      if(node->conn_count > 0) {
        node->conn_count--;
      }

      if(node->conn == conn) {
        node->conn = node->conns;
      }

      return;
    }

    pp = &(*pp)->next;
  }
}
#endif

static void peer_close(peer_node_t *node, peer_t *conn, const char* reason) {
  if(!conn) return;

  int fd = conn->fd;
  int port = 0;
  char ip[INET_ADDRSTRLEN];
  ip[0] = '\0';

  if(fd >= 0) {
    inet_ntop(AF_INET, &conn->peer_addr.sin_addr, ip, sizeof(ip));
    port = ntohs(conn->peer_addr.sin_port);

    reactor_remove(conn->reactor, fd);

    char temp[1024];
    int drained = 0;

    while(drained < PEER_DRAIN_MAX - 1) {
      ssize_t n = read(fd, temp, sizeof(temp));
      if(n > 0) { drained += (int)n; continue; }
      else if(n < 0 && errno == EINTR) continue;
      break;
    }

    close(fd);
  }

#ifdef TCP_P2P_KVSTORE
  peer_list_remove(node, conn);
#endif
  if(node->conn == conn) node->conn = NULL;
  peer_buffer_destroy(&conn->send_buf);
  peer_buffer_destroy(&conn->recv_buf);
  free(conn);

#ifdef TCP_P2P_KVSTORE
  printf("[KV] client disconnected");
  if(port) printf(" %s:%d", ip, port);
  if(reason) printf(" (%s)", reason);
  printf("\n");
#else
  printf("connection is disconnect");
  if(port) printf("%s:%d", ip, port);
  if(reason) printf(" (%s) ", reason);
  printf("\n");
#endif
  fflush(stdout);
}

static void peer_flush_conn(peer_t *conn) {
  if(!conn || conn->state != PEER_CONNECTED) {
    return;
  }

  for(int i = 0; i < 5 && (int)peer_buffer_readable(&conn->send_buf) < 0; ++i) {
    fd_set write_fd;
    FD_ZERO(&write_fd);
    FD_SET(conn->fd, &write_fd);

    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 100 * 1000;

    if(select(conn->fd + 1, NULL, &write_fd, NULL, &tv) <= 0) {
      break;
    }

    if(do_write(conn->node, conn) < 0) {
      return;
    }
  }
}

static void peer_flush_before_exit(peer_node_t *node) {
#ifdef TCP_P2P_KVSTORE
  peer_t *next = NULL;

  for(peer_t *conn = node->conns; conn != NULL; conn = next) {
    next = conn->next;
    peer_flush_conn(conn);
  }
#else
  peer_flush_conn(node->conn);
#endif
}

/*
 * 从 recv_buff 中取出所有完整行并分派。
 * 返回 0 成功；返回 -1 表示连接已经被关闭/释放，
 * 调用者必须立即返回，不能再访问 conn。
 */
static int peer_process_lines(peer_node_t *node, peer_t *conn) {
  char line[BUFFER_SIZE + 1];

#ifdef TCP_P2P_KVSTORE
  if(conn->discarding) {
    size_t nl = peer_buffer_find(&conn->recv_buf, '\n');

    if(nl == (size_t)-1) {
      /* 还没等到换行，整段丢弃，避免长行继续占内存 */
      peer_buffer_clear(&conn->recv_buf);
      return 0;
    }

    if(peer_buffer_consume(&conn->recv_buf, nl + 1) < 0) {
      peer_close(node, conn, "recv consume failed");
      return -1;
    }

    conn->discarding = false;
  }
#endif

  for(;;) {
    size_t nl = peer_buffer_find(&conn->recv_buf, '\n');
    if(nl == (size_t)-1) break;

    size_t line_len = nl;
    if(line_len > BUFFER_SIZE) line_len = BUFFER_SIZE;

    size_t got = peer_buffer_peek(&conn->recv_buf, 0, line, line_len);
    if(got != line_len) {
      peer_close(node, conn, "recv peek failed");
      return -1;
    }

    line[line_len] = '\0';

#ifdef TCP_P2P_KVSTORE
    if(line_len > 0 && line[line_len - 1] == '\r') {
      line_len--;
      line[line_len] = '\0';
    }

    if(memchr(line, '\0', line_len) != NULL) {
      if(peer_send_to(conn, KV_ERR_NUL,
                      sizeof(KV_ERR_NUL) - 1) < 0) {
        return -1;   /* conn 可能已被释放 */
      }
    } else if(line_len == 0) {
      /* 空行忽略 */
    } else if(line_len > (size_t)KVSTORE_REQUEST_MAX) {
      if(peer_send_to(conn, KV_ERR_TOOLONG,
                      sizeof(KV_ERR_TOOLONG) - 1) < 0) {
        return -1;
      }
    } else {
      char resp[KVSTORE_RESPONSE_MAX];
      size_t resp_len = 0;

      int rc = kvstore_handle_request(line, line_len,
                                      resp, sizeof(resp),
                                      &resp_len);

      if(rc < 0) {
        if(peer_send_to(conn, KV_ERR_INTERNAL,
                        sizeof(KV_ERR_INTERNAL) - 1) < 0) {
          return -1;
        }
      } else if(resp_len > 0) {
        if(peer_send_to(conn, resp, resp_len) < 0) {
          return -1;
        }
      }
    }
#else
    printf("[Received] %.*s\n", (int)line_len, line);
    fflush(stdout);
#endif

    if(peer_buffer_consume(&conn->recv_buf, nl + 1) < 0) {
      peer_close(node, conn, "recv consume failed");
      return -1;
    }
  }

  peer_buffer_maybe_shrink(&conn->recv_buf);
  return 0;
}

static int do_read(peer_node_t *node, peer_t *conn) {
  for(;;) {
    size_t space = 0;
    char *ptr = peer_buffer_writable(&conn->recv_buf, &space);

    if(!ptr || space == 0) {
      size_t avail = peer_buffer_readable(&conn->recv_buf);

      if(avail == 0) {
        peer_close(node, conn, "receive buffer unavailable");
        return -1;
      }

#ifdef TCP_P2P_KVSTORE
      if(!conn->discarding) {
        if(peer_send_to(conn, KV_ERR_TOOLONG,
                        sizeof(KV_ERR_TOOLONG) - 1) < 0) {
          return -1;
        }
        conn->discarding = true;
      }

      /* 清空当前缓冲区，后续再丢到下一个换行 */
      peer_buffer_clear(&conn->recv_buf);
      continue;
#else
      char *tmp = (char*)malloc(avail + 1);
      if(!tmp) {
        peer_close(node, conn, "out of memory");
        return -1;
      }

      size_t got = peer_buffer_peek(&conn->recv_buf, 0, tmp, avail);
      tmp[got] = '\0';

      printf("[Warning] Buffer full, processing as message\n");
      printf("[Received] %.*s\n", (int)got, tmp);
      fflush(stdout);

      free(tmp);
      peer_buffer_clear(&conn->recv_buf);
      continue;
#endif
    }

    ssize_t n = read(conn->fd, ptr, space);

    if(n > 0) {
      if(peer_buffer_commit(&conn->recv_buf, (size_t)n) < 0) {
        peer_close(node, conn, "recv commit failed");
        return -1;
      }

      if(peer_process_lines(node, conn) < 0) {
        return -1;
      }

      continue;
    } else if(n == 0) {
      peer_close(node, conn, "aside close");
      return -1;
    }

    if(errno == EINTR) {
      continue;
    }

    if(errno == EAGAIN || errno == EWOULDBLOCK) {
      return 0;
    }

    peer_close(node, conn, strerror(errno));
    return -1;
  }
}

static int do_write(peer_node_t *node, peer_t *conn) {
  for(;;) {
    size_t len = 0;
    const char *data = peer_buffer_readable_span(&conn->send_buf, &len);

    if(!data || len == 0) break;

    ssize_t n = write(conn->fd, data, len);

    if(n > 0) {
      if(peer_buffer_consume(&conn->send_buf, (size_t)n) < 0) {
        peer_close(node, conn, "send buffer consume failed");
        return -1;
      }
      continue;
    }

    if(n < 0 && errno == EINTR) continue;

    if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      peer_update_interest(conn, EPOLLIN | EPOLLOUT);
      return 0;
    }

    if(n == 0) {
      peer_close(node, conn, "(write) return zero");
      return -1;
    }

    peer_close(node, conn, strerror(errno));
    return -1;
  }

  peer_buffer_maybe_shrink(&conn->send_buf);

  peer_update_interest(conn, EPOLLIN);

  if(conn->closing) {
    peer_close(node, conn, "proactive close");
    return -1;
  }

  return 0;
}

static void peer_update_interest(peer_t *conn, uint32_t events) {
  if(conn->interest == events) return;
  conn->interest = events;
  reactor_modify(conn->reactor, conn->fd, events, handle_peer_events, conn);
}

static void reject_connect(int fd, const char *msg) {
  char temp[256];
  int drained = 0;

  while(drained < 64 * 1024) {
    ssize_t n = read(fd, temp, sizeof(temp));
    if(n > 0) { drained += (int)n; continue; }
    else if(n < 0 && errno == EINTR) continue;
    break;
  }

  if(msg) {
    ssize_t ignored = write(fd, msg, strlen(msg));
    (void)ignored;
  }

  close(fd);
}

static int peer_queue(peer_t *conn, const char *data, size_t length) {
  if(!conn || !data || length == (size_t)-1) return -1;

  if(!peer_buffer_can_accept(&conn->send_buf, length + 1)) {
#ifdef TCP_P2P_KVSTORE
    fprintf(stderr, "[KV] send buffer full, closing connection\n");
    peer_close(conn->node, conn, "send buffer overflow");
    return -1;
#else
    fprintf(stderr,
            "[Error] 发送缓冲已满（上限 %d 字节），本条消息未发送\n",
            PEER_SEND_MAX_CAP);
    return -1;
#endif
  }

  if(peer_buffer_append(&conn->send_buf, data, length) < 0) {
#ifdef TCP_P2P_KVSTORE
    fprintf(stderr, "[KV] out of memory, closing connection\n");
    peer_close(conn->node, conn,
               "send buffer allocation failed");
    return -1;
#else
    fprintf(stderr, "[Error] 内存不足，本条消息未发送\n");
    return -1;
#endif
  }

  if(peer_buffer_append(&conn->send_buf, "\n", 1) < 0) {
#ifdef TCP_P2P_KVSTORE
    peer_close(conn->node, conn,
               "send buffer allocation failed");
#else
    fprintf(stderr, "[Error] 追加换行失败\n");
#endif
    return -1;
  }

  return do_write(conn->node, conn);
}

#ifdef TCP_P2P_KVSTORE
static int peer_send_to(peer_t *conn, const char *data,
                        size_t length) {
  if(conn == NULL || conn->state != PEER_CONNECTED ||
     conn->closing) {
    return -1;
  }

  return peer_queue(conn, data, length);
}
#endif

static void handle_accept(reactor_t *reactor, int fd,
                          uint32_t events, void *arg) {
  peer_node_t *node = (peer_node_t*)arg;
  (void)events;

  for(;;) {
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);

    int client_fd = accept(fd, (struct sockaddr*)&client_addr,
                           &addr_len);
    if(client_fd < 0) {
      if(errno != EAGAIN && errno != EWOULDBLOCK &&
         errno != EINTR) {
        perror("accept");
      }
      return;
    }

    set_noblocking(client_fd);

    char ip[INET_ADDRSTRLEN];
    ip[0] = '\0';
    inet_ntop(AF_INET, &client_addr.sin_addr, ip, sizeof(ip));

#ifdef TCP_P2P_KVSTORE
    if(node->conn_count >= (size_t)KVSTORE_MAX_CLIENTS) {
      reject_connect(client_fd,
                     "Server busy: too many clients\n");
      printf("[KV] reject %s:%d (client limit %d)\n",
             ip, ntohs(client_addr.sin_port),
             (int)KVSTORE_MAX_CLIENTS);
      fflush(stdout);
      continue;
    }

    peer_t *conn = peer_alloc(node);
    if(!conn) {
      close(client_fd);
      continue;
    }

    conn->fd = client_fd;
    conn->inbound = true;
    conn->peer_addr = client_addr;
    conn->state = PEER_CONNECTED;
    conn->interest = EPOLLIN;

    if(reactor_add(reactor, client_fd, EPOLLIN,
                   handle_peer_events, conn) < 0) {
      fprintf(stderr, "[KV] register client fd failed\n");
      close(client_fd);
      free(conn);
      continue;
    }

    peer_list_add(node, conn);

    printf("[KV] client connected from %s:%d (%zu/%d)\n",
           ip, ntohs(client_addr.sin_port),
           node->conn_count, (int)KVSTORE_MAX_CLIENTS);
    fflush(stdout);

#else
    if(node->conn) {
      reject_connect(client_fd, "Have already connected\n");
      printf("[Node] 拒绝来自 %s:%d 的连接（已有一对端）\n",
             ip, ntohs(client_addr.sin_port));
      fflush(stdout);
      continue;
    }

    peer_t *conn = peer_alloc(node);
    if(!conn) {
      close(client_fd);
      continue;
    }

    conn->fd = client_fd;
    conn->inbound = true;
    conn->peer_addr = client_addr;
    conn->state = PEER_CONNECTED;
    conn->interest = EPOLLIN;

    if(reactor_add(reactor, client_fd, EPOLLIN,
                   handle_peer_events, conn) < 0) {
      fprintf(stderr, "[Node] 注册连接 fd 失败\n");
      close(client_fd);
      free(conn);
      continue;
    }

    node->conn = conn;
    printf("[node] 新连接来自 %s:%d（入向）\n",
           ip, ntohs(client_addr.sin_port));
    fflush(stdout);
#endif
  }
}

#ifndef TCP_P2P_KVSTORE
static void handle_connect(reactor_t *reactor, int fd,
                           uint32_t events, void *arg) {
  peer_t *conn = (peer_t*)arg;
  peer_node_t *node = conn->node;
  (void)events;

  int error = 0;
  socklen_t len = sizeof(error);

  if((getsockopt(fd, SOL_SOCKET, SO_ERROR,
                 &error, &len)) < 0 || error != 0) {
    char buf[128];
    snprintf(buf, sizeof(buf), "连接失败: %s",
             strerror(error ? error : errno));
    peer_close(node, conn, buf);
    return;
  }

  conn->state = PEER_CONNECTED;
  reactor_modify(reactor, fd, EPOLLIN,
                 handle_peer_events, conn);

  char ip[INET_ADDRSTRLEN];
  inet_ntop(AF_INET, &conn->peer_addr.sin_addr,
            ip, sizeof(ip));

  printf("[Node] 已连接到 %s:%d（出向）\n",
         ip, ntohs(conn->peer_addr.sin_port));
  fflush(stdout);
}
#endif

static void handle_peer_events(reactor_t *reactor, int fd, uint32_t events, void *arg) {
  peer_t* conn  = (peer_t*)arg;
  peer_node_t *node = conn->node;
  (void)reactor;
  (void)fd;

  if((events & (EPOLLIN | EPOLLERR | EPOLLHUP)) && do_read(node, conn) < 0) return;
  if((events & EPOLLOUT) && do_write(node, conn) < 0) return;
}

int peer_node_listen(peer_node_t *node, const char *host, int port) {
  if(node->listen_fd >= 0) {
    fprintf(stderr, "[Node] 已在监听中，请先 /unlisten\n");
    return -1;
  }
  
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) {
    perror("socket");
    return -1;
  }

  int opt = 1;
  if((setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt))) < 0) {
    perror("setsockopt");
    close(fd);
    return -1;
  }

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);

  if(host) {
    if(inet_pton(AF_INET, host, &addr.sin_addr) <= 0) {
      perror("inet_pton");
      close(fd);
      return -1;
    }
  } else {
    addr.sin_addr.s_addr = INADDR_ANY;
  }

  if(bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
    perror("bind");
    close(fd);
    return -1;
  }

  if(listen(fd, SOMAXCONN) < 0) {
    perror("listen");
    close(fd);
    return -1;
  }

  set_noblocking(fd);

  if(reactor_add(node->reactor, fd, EPOLLIN, handle_accept, node) < 0) {
    fprintf(stderr, "[Node] 注册监听 fd 失败\n");
    close(fd);
    return -1;
  }

  node->listen_fd = fd;
  node->listen_addr = addr;

  printf("[Node] 正在监听 %s:%d\n", host ? host : "0.0.0.0", port);
  fflush(stdout);
      
  return 0;
}

int peer_node_unlisten(peer_node_t *node) {
  if(node->listen_fd < 0) {
    fprintf(stderr, "[Node] 当前未监听\n");
    return -1;
  }

  reactor_remove(node->reactor, node->listen_fd);
  close(node->listen_fd);
  node->listen_fd = -1;

  printf("[Node] 已停止监听（已有连接不受影响）\n");
  fflush(stdout);
  
  return 0;
}

int peer_node_connect(peer_node_t *node, const char *host, int port) {
#ifdef TCP_P2P_KVSTORE
  (void)node;
  (void)host;
  (void)port;

  fprintf(stderr, "[KV] server mode does not support outbound "
                  "connect\n");
  return -1;
#else
  if(node->conn) {
    peer_node_disconnect(node);
    printf("[Node] 先断开已有连接...\n");

    if(node->conn) {
      fprintf(stderr,
              "[Node] 上一条连接仍在断开中，请稍后再试 /connect\n");
      return -1;
    }
  }
  
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) {
    perror("socket");
    return -1;
  }

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);

  if(!host || inet_pton(AF_INET, host, &addr.sin_addr) <= 0) {
    fprintf(stderr, "[Node] 地址非法: %s\n", host ? host : "(null)");
    close(fd);
    return -1;
  }

  peer_t *conn = peer_alloc(node);
  if(!conn) {
    close(fd);
    return -1;
  }

  conn->fd = fd;
  conn->inbound = false;
  conn->interest = EPOLLOUT;
  conn->peer_addr = addr;
  conn->state = PEER_CONNECTIING;

  set_noblocking(fd);
  
  if((connect(fd, (struct sockaddr*)&addr, sizeof(addr))) < 0 && errno != EINPROGRESS) {
    char buf[128];
    snprintf(buf, sizeof(buf), "connect : %s", strerror(errno));

    node->conn = conn;
    peer_close(node, conn, buf);
    return -1;
  }
  
  if(reactor_add(node->reactor, fd, EPOLLOUT, handle_connect, conn) < 0) {
    fprintf(stderr, "[Node] 注册连接 fd 失败\n");
    close(fd);
    free(conn);
    return -1;
  }

  node->conn = conn;

  printf("[Node] 正在连接 %s:%d ...\n", host, port);  
  fflush(stdout);
  
  return 0;
#endif
}

int peer_node_disconnect(peer_node_t *node) {
#ifdef TCP_P2P_KVSTORE
  if(node->conns == NULL) {
    fprintf(stderr, "[KV] no clients\n");
    return -1;
  }

  peer_flush_before_exit(node);

  while(node->conns) {
    peer_close(node, node->conns, "disconnect all");
  }

  printf("[KV] disconnected all clients\n");
  fflush(stdout);

  return 0;
#else
  peer_t *conn = node->conn;
  if(!conn) {
    fprintf(stderr, "[Node] 当前没有连接\n");
    return -1;
  }

  if(conn->state != PEER_CONNECTED) {
    peer_close(node, conn, "Cut connection");
    return 0;
  }

  conn->closing = true;

  if(do_write(node, conn) < 0) {
    return 0;
  }

  printf("[Node] 仍有 %zu 字节待发送，写完即断开...\n",
         peer_buffer_readable(&conn->send_buf));
  fflush(stdout);

  return 0;
#endif
}
  
int peer_node_send(peer_node_t *node, const char *data, size_t length) {
  peer_t *conn = node->conn;
  
  if(!conn || conn->state != PEER_CONNECTED) {
    fprintf(stderr, "[Error] 尚未建立连接（先 /connect 或 /listen 等对端连入）\n");
    return -1;
  }

  if(conn->closing) {
    fprintf(stderr, "[Error] 正在断开，无法发送\n");
    return -1;
  }

  return peer_queue(conn, data, length);
}

void peer_node_status(const peer_node_t *node) {
  char buf[INET_ADDRSTRLEN];

  if(node->listen_fd >= 0) {
    inet_ntop(AF_INET, &node->listen_addr.sin_addr,
              buf, sizeof(buf));
    printf("[Node] 监听: %s:%d\n",
           buf, ntohs(node->listen_addr.sin_port));
  } else {
    printf("[Node] 监听: 未监听\n");
  }

#ifdef TCP_P2P_KVSTORE
  printf("[KV] 客户端: %zu/%d\n", node->conn_count,
         (int)KVSTORE_MAX_CLIENTS);

  const peer_t *conn = node->conn;

  if(!conn) {
    printf("[KV] 最近客户端: 无\n");
    fflush(stdout);
    return;
  }

  const char *dir = conn->inbound ? "入向" : "出向";
  inet_ntop(AF_INET, conn->peer_addr.sin_addr,
            buf, sizeof(buf));
  int port = ntohs((uint16_t)conn->peer_addr.sin_port);

  printf("[KV] 最近客户端: %s:%d（%s，待发 %zu 字节）\n",
         buf, port, dir,
         peer_buffer_readable(&conn->send_buf));

  printf("[Buffer] %s recv readable=%zu cap=%zu blocks=%zu "
         "grow=%zu shrink=%zu moved=%zu\n",
         peer_buffer_kind(),
         peer_buffer_readable(&conn->recv_buf),
         peer_buffer_capacity(&conn->recv_buf),
         peer_buffer_block_count(&conn->recv_buf),
         peer_buffer_grow_count(&conn->recv_buf),
         peer_buffer_shrink_count(&conn->recv_buf),
         peer_buffer_bytes_moved(&conn->recv_buf));

  printf("[Buffer] %s send readable=%zu cap=%zu blocks=%zu "
         "grow=%zu shrink=%zu moved=%zu\n",
         peer_buffer_kind(),
         peer_buffer_readable(&conn->send_buf),
         peer_buffer_capacity(&conn->send_buf),
         peer_buffer_block_count(&conn->send_buf),
         peer_buffer_grow_count(&conn->send_buf),
         peer_buffer_shrink_count(&conn->send_buf),
         peer_buffer_bytes_moved(&conn->send_buf));
  
  fflush(stdout);
#else
  peer_t *conn = node->conn;

  if(!conn) {
    printf("[Node] 连接: 无\n");
    fflush(stdout);
    return;
  }

  const char *dir = conn->inbound ? "入向" : "出向";
  inet_ntop(AF_INET, &conn->peer_addr.sin_addr,
            buf, sizeof(buf));
  int port = ntohs((uint16_t)conn->peer_addr.sin_port);

  switch (conn->state) {
    case PEER_CONNECTIING:
      printf("[Node] 连接: 连接中 %s:%d（%s）\n",
             buf, port, dir);
      break;
    case PEER_CONNECTED:
      printf("[Node] 连接: %s %s:%d（%s，待发 %zu 字节）\n",
             conn->closing ? "正在断开" : "已连接",
             buf, port, dir,
             peer_buffer_readable(&conn->send_buf));
      break;
    default:
      printf("[Node] 连接: 空闲\n");
      break;
  }

   printf("[Buffer] %s recv readable=%zu cap=%zu blocks=%zu "
         "grow=%zu shrink=%zu moved=%zu\n",
         peer_buffer_kind(),
         peer_buffer_readable(&conn->recv_buf),
         peer_buffer_capacity(&conn->recv_buf),
         peer_buffer_block_count(&conn->recv_buf),
         peer_buffer_grow_count(&conn->recv_buf),
         peer_buffer_shrink_count(&conn->recv_buf),
         peer_buffer_bytes_moved(&conn->recv_buf));

  printf("[Buffer] %s send readable=%zu cap=%zu blocks=%zu "
         "grow=%zu shrink=%zu moved=%zu\n",
         peer_buffer_kind(),
         peer_buffer_readable(&conn->send_buf),
         peer_buffer_capacity(&conn->send_buf),
         peer_buffer_block_count(&conn->send_buf),
         peer_buffer_grow_count(&conn->send_buf),
         peer_buffer_shrink_count(&conn->send_buf),
         peer_buffer_bytes_moved(&conn->send_buf));

  fflush(stdout);
#endif
}
