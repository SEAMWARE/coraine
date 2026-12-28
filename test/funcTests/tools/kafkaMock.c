//
// FILE            kafkaMock.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// kafkaMock - a Kafka server for the functional tests, and a reader of what is published on it
//
// Usage: kafkaMock <servers file> <messages file> <topic>...
//        kafkaMock --version          librdkafka's
//
// librdkafka's mock cluster (rdkafka_mock.h): one broker on a port of its choosing, written to <servers file> as
// host:port when it is ready. Every message on the topics goes to <messages file>, a line each for its topic, its key,
// each header (sorted by name) and its value. Ends on SIGTERM.
//
#include <signal.h>                                   // signal, sig_atomic_t
#include <stdio.h>                                    // fopen, fprintf
#include <stdlib.h>                                   // qsort
#include <string.h>                                   // strcmp

#include <librdkafka/rdkafka.h>                       // rd_kafka_*
#include <librdkafka/rdkafka_mock.h>                  // rd_kafka_mock_*



static volatile sig_atomic_t stop = 0;

static void onSignal(int sig)
{
  (void) sig;
  stop = 1;
}



typedef struct Header
{
  const char* name;
  const char* value;
  size_t      size;
} Header;

static int headerCompare(const void* a, const void* b)
{
  return strcmp(((const Header*) a)->name, ((const Header*) b)->name);
}



static void messagePrint(FILE* fP, rd_kafka_message_t* messageP)
{
  rd_kafka_headers_t* headersP;
  Header              headerV[64];
  size_t              headers = 0;

  fprintf(fP, "topic: %s\n", rd_kafka_topic_name(messageP->rkt));

  if (messageP->key != NULL)
    fprintf(fP, "key: %.*s\n", (int) messageP->key_len, (const char*) messageP->key);
  else
    fprintf(fP, "key: none\n");

  if (rd_kafka_message_headers(messageP, &headersP) == RD_KAFKA_RESP_ERR_NO_ERROR)
  {
    while ((headers < 64) && (rd_kafka_header_get_all(headersP, headers, &headerV[headers].name, (const void**) &headerV[headers].value, &headerV[headers].size) == RD_KAFKA_RESP_ERR_NO_ERROR))
      ++headers;
  }

  qsort(headerV, headers, sizeof(Header), headerCompare);

  for (size_t ix = 0; ix < headers; ix++)
    fprintf(fP, "header: %s: %.*s\n", headerV[ix].name, (int) headerV[ix].size, headerV[ix].value);

  fprintf(fP, "value: %.*s\n\n", (int) messageP->len, (const char*) messageP->payload);
  fflush(fP);
}



int main(int argC, char* argV[])
{
  if ((argC == 2) && (strcmp(argV[1], "--version") == 0))
  {
    printf("%s\n", rd_kafka_version_str());
    return 0;
  }

  char  errBuf[512];
  FILE* serversP  = (argC > 3) ? fopen(argV[1], "w") : NULL;
  FILE* messagesP = (argC > 3) ? fopen(argV[2], "w") : NULL;

  if ((serversP == NULL) || (messagesP == NULL))
  {
    fprintf(stderr, "usage: kafkaMock <servers file> <messages file> <topic>...\n");
    return 1;
  }

  signal(SIGTERM, onSignal);
  signal(SIGINT, onSignal);

  rd_kafka_t*              hostP    = rd_kafka_new(RD_KAFKA_PRODUCER, rd_kafka_conf_new(), errBuf, sizeof(errBuf));
  rd_kafka_mock_cluster_t* clusterP = rd_kafka_mock_cluster_new(hostP, 1);
  const char*              servers  = rd_kafka_mock_cluster_bootstraps(clusterP);

  rd_kafka_conf_t* confP = rd_kafka_conf_new();
  rd_kafka_conf_set(confP, "bootstrap.servers", servers, errBuf, sizeof(errBuf));
  rd_kafka_conf_set(confP, "group.id", "kafkaMock", errBuf, sizeof(errBuf));
  rd_kafka_conf_set(confP, "fetch.wait.max.ms", "20", errBuf, sizeof(errBuf));

  rd_kafka_t*                      readerP = rd_kafka_new(RD_KAFKA_CONSUMER, confP, errBuf, sizeof(errBuf));
  rd_kafka_topic_partition_list_t* listP   = rd_kafka_topic_partition_list_new(argC - 3);

  rd_kafka_poll_set_consumer(readerP);

  for (int ix = 3; ix < argC; ix++)
  {
    rd_kafka_mock_topic_create(clusterP, argV[ix], 1, 1);
    rd_kafka_topic_partition_list_add(listP, argV[ix], 0)->offset = RD_KAFKA_OFFSET_BEGINNING;
  }

  rd_kafka_assign(readerP, listP);
  rd_kafka_topic_partition_list_destroy(listP);

  fprintf(serversP, "%s\n", servers);
  fclose(serversP);

  while (stop == 0)
  {
    rd_kafka_message_t* messageP = rd_kafka_consumer_poll(readerP, 100);

    if (messageP == NULL)
      continue;

    if (messageP->err == RD_KAFKA_RESP_ERR_NO_ERROR)
      messagePrint(messagesP, messageP);

    rd_kafka_message_destroy(messageP);
  }

  rd_kafka_consumer_close(readerP);
  rd_kafka_destroy(readerP);
  rd_kafka_mock_cluster_destroy(clusterP);
  rd_kafka_destroy(hostP);
  fclose(messagesP);

  return 0;
}
