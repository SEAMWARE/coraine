//
// FILE            mongocCoStream.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// mongocCoStream - libmongoc's socket stream, waiting through corRestWaitFd
//
// libmongoc waits for its sockets inside its own stream code (poll()), where the event loop cannot see it,
// so a request on mongoc runs on a worker thread (doc/coroutines.md § 1). This stream is a plain TCP socket
// whose every wait is corRestWaitFd: inside a coroutine the socket goes to the loop's epoll and the
// coroutine yields; outside one (libmongoc's monitoring threads, a worker) it is poll(), as before.
//
// Installed as the client pool's stream initiator (mongocCoStreamInstall), before the first client is popped.
// Plain TCP only: a URI with TLS or a Unix socket keeps libmongoc's own streams.
//
#include <errno.h>                                   // errno, EAGAIN, EINPROGRESS, EINTR
#include <netdb.h>                                   // freeaddrinfo, struct addrinfo
#include <netinet/in.h>                              // IPPROTO_TCP
#include <netinet/tcp.h>                             // TCP_NODELAY
#include <poll.h>                                    // poll, POLLIN, POLLOUT
#include <stdio.h>                                   // snprintf
#include <stdlib.h>                                  // calloc, free
#include <string.h>                                  // memcpy, memset
#include <sys/socket.h>                              // socket, connect, recv, setsockopt
#include <sys/uio.h>                                 // readv, writev
#include <time.h>                                    // clock_gettime
#include <unistd.h>                                  // close

#include <mongoc/mongoc.h>                           // mongoc_stream_t, mongoc_client_pool_t, ...

#include "corBase/corMemory.h"                       // corCalloc
#include "corLog/corLog.h"                           // COR_I, COR_W
#include "corRest/corRestResolve.h"                  // corRestResolve
#include "corRest/corRestWait.h"                     // corRestWaitFd, corRestPark

#include "currentState/mongoc/mongocCoStream.h"      // Own interface



#if COR_FEATURE_DB_COROUTINES
#define MONGOC_STREAM_CO  1001                       // a type of our own: libmongoc never casts it to its socket stream

typedef struct MongocCoStream
{
  mongoc_stream_t  vtable;                           // FIRST: libmongoc sees a mongoc_stream_t*
  int              fd;
  bool             timedOut;
  bool             wrote;                            // the last I/O was a write: the reply cannot be there yet
  size_t           aheadOff;                         // read ahead, not yet asked for: ahead[aheadOff .. aheadLen)
  size_t           aheadLen;
  char             ahead[16 * 1024];
} MongocCoStream;



// -----------------------------------------------------------------------------
//
// msNow - a monotonic clock in milliseconds
//
static int64_t msNow(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}



// -----------------------------------------------------------------------------
//
// msLeft - what is left of timeoutMs since start: < 0 no limit (libmongoc: a negative timeout), else >= 0
//
static int msLeft(int32_t timeoutMs, int64_t start)
{
  if (timeoutMs < 0)
    return -1;

  int64_t left = timeoutMs - (msNow() - start);

  return (left > 0)? (int) left : 0;
}



// -----------------------------------------------------------------------------
//
// iovAdvance - n bytes of iov done: the first iovec not yet complete, trimmed by what of it is done
//
static void iovAdvance(struct iovec** iovPP, int* iovcntP, size_t n)
{
  while ((n > 0) && (*iovcntP > 0))
  {
    if (n >= (*iovPP)->iov_len)
    {
      n -= (*iovPP)->iov_len;
      *iovPP += 1;
      *iovcntP -= 1;
    }
    else
    {
      (*iovPP)->iov_base  = (char*) (*iovPP)->iov_base + n;
      (*iovPP)->iov_len  -= n;
      n = 0;
    }
  }

  while ((*iovcntP > 0) && ((*iovPP)->iov_len == 0))     // empty iovecs at the head
  {
    *iovPP += 1;
    *iovcntP -= 1;
  }
}



// -----------------------------------------------------------------------------
//
// coWrite - writev until everything is out; waits through corRestWaitFd
//
// libmongoc's contract: the number of bytes written, or -1 (errno) - on a timeout errno ETIMEDOUT and
// timed_out() true
//
static ssize_t coWrite(MongocCoStream* sP, mongoc_iovec_t* iov, size_t iovcnt, int32_t timeoutMs)
{
  struct iovec  local[16];
  struct iovec* copyP = (iovcnt <= 16)? local : corCalloc(iovcnt, sizeof(struct iovec));

  if (copyP == NULL)
  {
    errno = ENOMEM;
    return -1;
  }

  memcpy(copyP, iov, iovcnt * sizeof(struct iovec));     // mongoc_iovec_t IS struct iovec on POSIX

  struct iovec* curP  = copyP;
  int           cnt   = (int) iovcnt;
  size_t        done  = 0;
  int64_t       start = msNow();
  ssize_t       ret   = -1;

  sP->timedOut = false;
  sP->wrote    = true;
  iovAdvance(&curP, &cnt, 0);

  while (true)
  {
    if (cnt == 0)
    {
      ret = (ssize_t) done;
      break;
    }

    ssize_t n = writev(sP->fd, curP, cnt);

    if (n > 0)
    {
      done += (size_t) n;
      iovAdvance(&curP, &cnt, (size_t) n);
      continue;
    }

    if ((n < 0) && (errno == EINTR))
      continue;

    if ((n == 0) || ((errno != EAGAIN) && (errno != EWOULDBLOCK)))
      break;

    int left = msLeft(timeoutMs, start);

    if ((left == 0) || ((left = corRestWaitFd(sP->fd, POLLOUT, left, NULL)) == 0))
    {
      sP->timedOut = true;
      errno        = ETIMEDOUT;
      break;
    }

    if (left < 0)
      break;
  }

  if (copyP != local)
    free(copyP);

  return ret;
}



// -----------------------------------------------------------------------------
//
// The stream's functions
//
// -----------------------------------------------------------------------------
//
// coReadv - libmongoc reads a reply in two calls (the 4-byte length, then the rest): the first readv reads
// ahead as well, into the stream's own buffer, and the second is served from it - one system call a reply
//
static ssize_t coReadv(mongoc_stream_t* streamP, mongoc_iovec_t* iov, size_t iovcnt, size_t minBytes, int32_t timeoutMs)
{
  MongocCoStream* sP     = (MongocCoStream*) streamP;
  struct iovec    local[17];
  struct iovec*   copyP  = (iovcnt <= 16)? local : corCalloc(iovcnt + 1, sizeof(struct iovec));
  size_t          copied = 0;
  size_t          capLeft = 0;

  if (copyP == NULL)
  {
    errno = ENOMEM;
    return -1;
  }

  memcpy(copyP, iov, iovcnt * sizeof(struct iovec));

  struct iovec* curP = copyP;
  int           cnt  = (int) iovcnt;

  for (int ix = 0; ix < cnt; ix++)
    capLeft += curP[ix].iov_len;

  //
  // What was read ahead first
  //
  while ((sP->aheadOff < sP->aheadLen) && (capLeft > 0))
  {
    iovAdvance(&curP, &cnt, 0);

    size_t n = sP->aheadLen - sP->aheadOff;

    if (n > curP->iov_len)
      n = curP->iov_len;

    memcpy(curP->iov_base, &sP->ahead[sP->aheadOff], n);
    sP->aheadOff += n;
    copied       += n;
    capLeft      -= n;
    iovAdvance(&curP, &cnt, n);
  }

  if (sP->aheadOff == sP->aheadLen)
    sP->aheadOff = sP->aheadLen = 0;

  if ((copied >= minBytes) || (capLeft == 0))
  {
    sP->wrote = false;
    if (copyP != local)
      free(copyP);
    return (ssize_t) copied;
  }

  //
  // The rest from the socket - and, after what was asked for, as much more as the buffer takes
  //
  curP[cnt].iov_base = sP->ahead;                    // the buffer is empty here (drained above, capLeft > 0)
  curP[cnt].iov_len  = sizeof(sP->ahead);
  cnt += 1;

  bool    waitFirst = sP->wrote;
  int64_t start     = msNow();
  ssize_t ret       = -1;

  sP->wrote    = false;
  sP->timedOut = false;

  while (true)
  {
    ssize_t n;

    if (waitFirst == true)
    {
      waitFirst = false;
      n         = -1;
      errno     = EAGAIN;
    }
    else
      n = readv(sP->fd, curP, cnt);

    if (n > 0)
    {
      size_t mine  = ((size_t) n < capLeft)? (size_t) n : capLeft;

      copied       += mine;
      capLeft      -= mine;
      sP->aheadLen += (size_t) n - mine;
      iovAdvance(&curP, &cnt, (size_t) n);

      if (copied >= minBytes)
      {
        ret = (ssize_t) copied;
        break;
      }
      continue;
    }

    if (n == 0)
    {
      errno = ECONNRESET;
      break;
    }

    if (errno == EINTR)
      continue;

    if ((errno != EAGAIN) && (errno != EWOULDBLOCK))
      break;

    int left = msLeft(timeoutMs, start);

    if ((left == 0) || ((left = corRestWaitFd(sP->fd, POLLIN, left, NULL)) == 0))
    {
      sP->timedOut = true;
      errno        = ETIMEDOUT;
      break;
    }

    if (left < 0)
      break;
  }

  if (copyP != local)
    free(copyP);

  return ret;
}

static ssize_t coWritev(mongoc_stream_t* streamP, mongoc_iovec_t* iov, size_t iovcnt, int32_t timeoutMs)
{
  return coWrite((MongocCoStream*) streamP, iov, iovcnt, timeoutMs);
}

static int coClose(mongoc_stream_t* streamP)
{
  MongocCoStream* sP = (MongocCoStream*) streamP;

  if (sP->fd != -1)
  {
    close(sP->fd);
    sP->fd = -1;
  }

  return 0;
}

static void coDestroy(mongoc_stream_t* streamP)
{
  coClose(streamP);
  free(streamP);
}

static int coFlush(mongoc_stream_t* streamP)
{
  (void) streamP;
  return 0;
}

static int coSetsockopt(mongoc_stream_t* streamP, int level, int optname, void* optval, mongoc_socklen_t optlen)
{
  return setsockopt(((MongocCoStream*) streamP)->fd, level, optname, optval, optlen);
}

//
// check_closed - a peer that has closed: readable with nothing to read (or an error/hang-up)
//
static bool coCheckClosed(mongoc_stream_t* streamP)
{
  MongocCoStream* sP  = (MongocCoStream*) streamP;
  struct pollfd   pfd = { .fd = sP->fd, .events = POLLIN };

  if (sP->fd == -1)
    return true;

  if (sP->aheadOff < sP->aheadLen)                     // a reply read ahead and not yet taken: not closed
    return false;

  if (poll(&pfd, 1, 0) <= 0)
    return false;

  if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
    return true;

  char    c;
  ssize_t n = recv(sP->fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);

  return (n == 0) || ((n < 0) && (errno != EAGAIN) && (errno != EWOULDBLOCK));
}

//
// poll - libmongoc asks it of a set of its streams, all of this type; with a timeout of 0 in practice (liveness)
//
static ssize_t coPoll(mongoc_stream_poll_t* streams, size_t nstreams, int32_t timeoutMs)
{
  struct pollfd  local[16];
  struct pollfd* pfdP = (nstreams <= 16)? local : corCalloc(nstreams, sizeof(struct pollfd));

  if (pfdP == NULL)
    return -1;

  bool buffered = false;                             // read ahead (coReadv): readable whatever the socket says

  for (size_t ix = 0; ix < nstreams; ix++)
  {
    MongocCoStream* sP = (MongocCoStream*) streams[ix].stream;

    pfdP[ix].fd      = sP->fd;
    pfdP[ix].events  = streams[ix].events;
    pfdP[ix].revents = 0;

    if ((streams[ix].events & POLLIN) && (sP->aheadOff < sP->aheadLen))
      buffered = true;
  }

  int n = poll(pfdP, nstreams, buffered? 0 : timeoutMs);

  if (buffered == true)
  {
    n = 0;

    for (size_t ix = 0; ix < nstreams; ix++)
    {
      MongocCoStream* sP = (MongocCoStream*) streams[ix].stream;

      if ((streams[ix].events & POLLIN) && (sP->aheadOff < sP->aheadLen))
        pfdP[ix].revents |= POLLIN;

      if (pfdP[ix].revents != 0)
        n += 1;
    }
  }

  for (size_t ix = 0; ix < nstreams; ix++)
    streams[ix].revents = pfdP[ix].revents;

  if (pfdP != local)
    free(pfdP);

  return n;
}

static void coFailed(mongoc_stream_t* streamP)
{
  coDestroy(streamP);
}

static bool coTimedOut(mongoc_stream_t* streamP)
{
  return ((MongocCoStream*) streamP)->timedOut;
}

static bool coShouldRetry(mongoc_stream_t* streamP)
{
  (void) streamP;
  return false;
}



// -----------------------------------------------------------------------------
//
// coConnect - a non-blocking TCP connection to host:port; the connect's wait through corRestWaitFd
//
static int coConnect(const mongoc_host_list_t* hostP, int32_t timeoutMs, bson_error_t* errorP)
{
  struct addrinfo  hints = { .ai_family = hostP->family, .ai_socktype = SOCK_STREAM, .ai_protocol = IPPROTO_TCP };
  struct addrinfo* resP  = NULL;
  char             port[16];

  if (hints.ai_family == 0)
    hints.ai_family = AF_UNSPEC;

  snprintf(port, sizeof(port), "%hu", hostP->port);

  if (corRestResolve(hostP->host, port, &hints, &resP) != 0)      // a name server's wait yields too
  {
    bson_set_error(errorP, MONGOC_ERROR_STREAM, MONGOC_ERROR_STREAM_NAME_RESOLUTION, "failed to resolve '%s'", hostP->host);
    return -1;
  }

  int fd = -1;

  for (struct addrinfo* aiP = resP; aiP != NULL; aiP = aiP->ai_next)
  {
    fd = socket(aiP->ai_family, aiP->ai_socktype | SOCK_NONBLOCK | SOCK_CLOEXEC, aiP->ai_protocol);
    if (fd == -1)
      continue;

    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    setsockopt(fd, SOL_SOCKET,  SO_KEEPALIVE, &one, sizeof(one));

    if (connect(fd, aiP->ai_addr, aiP->ai_addrlen) == 0)
      break;

    if (errno == EINPROGRESS)
    {
      short revents = 0;
      int   soErr   = 0;
      socklen_t len = sizeof(soErr);

      if ((corRestWaitFd(fd, POLLOUT, timeoutMs, &revents) == 1) &&
          (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len) == 0) && (soErr == 0))
        break;
    }

    close(fd);
    fd = -1;
  }

  freeaddrinfo(resP);

  if (fd == -1)
    bson_set_error(errorP, MONGOC_ERROR_STREAM, MONGOC_ERROR_STREAM_CONNECT, "failed to connect to %s", hostP->host_and_port);

  return fd;
}



// -----------------------------------------------------------------------------
//
// coInitiator - libmongoc's mongoc_stream_initiator_t: a new connection to a server
//
static mongoc_stream_t* coInitiator(const mongoc_uri_t* uriP, const mongoc_host_list_t* hostP, void* userData, bson_error_t* errorP)
{
  (void) userData;

  int32_t timeoutMs = mongoc_uri_get_option_as_int32(uriP, MONGOC_URI_CONNECTTIMEOUTMS, 10000);
  int     fd        = coConnect(hostP, timeoutMs, errorP);

  if (fd == -1)
    return NULL;

  MongocCoStream* sP = corCalloc(1, sizeof(MongocCoStream));

  if (sP == NULL)
  {
    close(fd);
    bson_set_error(errorP, MONGOC_ERROR_STREAM, MONGOC_ERROR_STREAM_SOCKET, "out of memory");
    return NULL;
  }

  sP->fd                     = fd;
  sP->vtable.type            = MONGOC_STREAM_CO;
  sP->vtable.destroy         = coDestroy;
  sP->vtable.close           = coClose;
  sP->vtable.flush           = coFlush;
  sP->vtable.writev          = coWritev;
  sP->vtable.readv           = coReadv;
  sP->vtable.setsockopt      = coSetsockopt;
  // get_base_stream stays NULL: this is a ROOT stream - libmongoc walks get_base_stream while it is set
  sP->vtable.check_closed    = coCheckClosed;
  sP->vtable.poll            = coPoll;
  sP->vtable.failed          = coFailed;
  sP->vtable.timed_out       = coTimedOut;
  sP->vtable.should_retry    = coShouldRetry;

  return (mongoc_stream_t*) sP;
}



// libmongoc's, exported but not in its headers ("for tests"): the pool's initiator, before the first pop
extern void _mongoc_client_pool_set_stream_initiator(mongoc_client_pool_t* pool, mongoc_stream_initiator_t si, void* context);



// -----------------------------------------------------------------------------
//
// mongocCoStreamInstall - the pool's connections through this stream; false: not for this URI (TLS, a Unix socket)
//
bool mongocCoStreamInstall(mongoc_client_pool_t* poolP, const mongoc_uri_t* uriP)
{
  if (mongoc_uri_get_tls(uriP) == true)
  {
    COR_W("mongoc: coroutine stream: not with TLS - libmongoc's own streams, requests on workers");
    return false;
  }

  for (const mongoc_host_list_t* hP = mongoc_uri_get_hosts(uriP); hP != NULL; hP = hP->next)
  {
    if (hP->family == AF_UNIX)
    {
      COR_W("mongoc: coroutine stream: not with a Unix socket - libmongoc's own streams, requests on workers");
      return false;
    }
  }

  _mongoc_client_pool_set_stream_initiator(poolP, coInitiator, NULL);
  COR_I("mongoc: coroutine stream installed - every wait for MongoDB through corRestWaitFd");
  return true;
}



#endif  // COR_FEATURE_DB_COROUTINES



// -----------------------------------------------------------------------------
//
// mongocClientPop - a client of the pool; a coroutine waits for one without blocking its thread
//
// mongoc_client_pool_pop blocks while every client of the pool is out (maxPoolSize). In a coroutine
// that blocks the thread - and with it the coroutines of the thread that hold the clients, which then
// never give them back. Inside a coroutine of the loop: try_pop, and as long as there is none, park for
// a millisecond and try again. Anywhere else: mongoc_client_pool_pop.
//
mongoc_client_t* mongocClientPop(mongoc_client_pool_t* poolP)
{
  mongoc_client_t* clientP;
  void*            handle = NULL;

  while ((clientP = mongoc_client_pool_try_pop(poolP)) == NULL)
  {
    if (corRestPark(&handle, 1) < 0)                // not in a coroutine of a loop (corRestPark: the request kept bound)
      return mongoc_client_pool_pop(poolP);
  }

  return clientP;
}
