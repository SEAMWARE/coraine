/*
*
* FILE            kafkaShim.c
*
* AUTHOR          Ken Zangelin
*
* Copyright 2026 Seamware
* SPDX-License-Identifier: Apache-2.0
*
* LD_PRELOADed into the broker of subscription_notify_kafka.test: things that happen now and then, always.
*
*   thrd_create   a pause before each thread librdkafka starts. It starts one per server of the list, so the first ones have
*                 failed, "all brokers down", before it knows of the last.
*   getaddrinfo   two<anything>.test is a host with two addresses: 127.0.0.9, where nobody listens, and 127.0.0.1.
*                 none<anything>.test is a host without an address.
*/
#define _GNU_SOURCE
#include <dlfcn.h>                                    // dlsym, dladdr
#include <netdb.h>                                    // getaddrinfo
#include <string.h>                                   // strncmp, strstr
#include <threads.h>                                  // thrd_create
#include <unistd.h>                                   // usleep



// -----------------------------------------------------------------------------
//
// thrd_create -
//
int thrd_create(thrd_t* threadP, thrd_start_t func, void* arg)
{
  int     (*real)(thrd_t*, thrd_start_t, void*) = (int (*)(thrd_t*, thrd_start_t, void*)) dlsym(RTLD_NEXT, "thrd_create");
  Dl_info info;

  if ((dladdr(__builtin_return_address(0), &info) != 0) && (strstr(info.dli_fname, "rdkafka") != NULL))
    usleep(20000);

  return real(threadP, func, arg);
}



// -----------------------------------------------------------------------------
//
// getaddrinfo -
//
int getaddrinfo(const char* node, const char* service, const struct addrinfo* hints, struct addrinfo** resP)
{
  int (*real)(const char*, const char*, const struct addrinfo*, struct addrinfo**) =
    (int (*)(const char*, const char*, const struct addrinfo*, struct addrinfo**)) dlsym(RTLD_NEXT, "getaddrinfo");

  if ((node != NULL) && (strncmp(node, "none", 4) == 0) && (strstr(node, ".test") != NULL))
    return EAI_NONAME;

  if ((node == NULL) || (strncmp(node, "two", 3) != 0) || (strstr(node, ".test") == NULL))
    return real(node, service, hints, resP);

  struct addrinfo* liveP;
  int              r = real("127.0.0.9", service, hints, resP);

  if (r != 0)
    return r;

  if ((r = real("127.0.0.1", service, hints, &liveP)) != 0)
  {
    freeaddrinfo(*resP);
    return r;
  }

  struct addrinfo* lastP = *resP;
  while (lastP->ai_next != NULL)
    lastP = lastP->ai_next;
  lastP->ai_next = liveP;

  return 0;
}
