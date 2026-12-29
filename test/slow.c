#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int pthread_setname_np(pthread_t t, const char *n) {
  int (*f)(pthread_t, const char *) = dlsym(RTLD_NEXT, "pthread_setname_np"); int r = f(t, n);
  if (strcasestr(n, "sav")) { printf("[slow] thread %s sleeps\n", n); fflush(stdout); sleep(12); }
  return r;
}
