#include <stdio.h>
#include <pthread.h>
#include <unistd.h>

pthread_mutex_t mtx1 = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mtx2 = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mtx3 = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mtx4 = PTHREAD_MUTEX_INITIALIZER;

void* t1_cb() {
  pthread_mutex_lock(&mtx1);
  sleep(1);
  pthread_mutex_lock(&mtx2);

  printf("t1_cb\n");
  
  pthread_mutex_unlock(&mtx2);
  pthread_mutex_unlock(&mtx1);
}

void* t2_cb() {
  pthread_mutex_lock(&mtx2);
  sleep(1);
  pthread_mutex_lock(&mtx3);

  printf("t2_cb\n");
  
  pthread_mutex_unlock(&mtx3);
  pthread_mutex_unlock(&mtx2);
}

void* t3_cb() {
  pthread_mutex_lock(&mtx3);
  sleep(1);
  pthread_mutex_lock(&mtx4);

  printf("t3_cb\n");
  
  pthread_mutex_unlock(&mtx4);
  pthread_mutex_unlock(&mtx3);
}

void* t4_cb() {
  pthread_mutex_lock(&mtx4);
  sleep(1);
  pthread_mutex_lock(&mtx1);

  printf("t4_cb\n");
  
  pthread_mutex_unlock(&mtx1);
  pthread_mutex_unlock(&mtx4);
}

int main() {
  pthread_t t1, t2, t3, t4;

  pthread_create(&t1, NULL, t1_cb, NULL);
  pthread_create(&t2, NULL, t2_cb, NULL);
  pthread_create(&t3, NULL, t3_cb, NULL);
  pthread_create(&t4, NULL, t4_cb, NULL);

  pthread_join(t1, NULL);
  pthread_join(t2, NULL);
  pthread_join(t3, NULL);
  pthread_join(t4, NULL);

  printf("complete\n");

  return 0;
}
