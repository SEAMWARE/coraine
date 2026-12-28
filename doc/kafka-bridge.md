# The Kafka bridge

`kafka.so`, from [corKafkaBridge](https://github.com/SEAMWARE-cor/corKafkaBridge), loaded with
`--bridges kafka`. It delivers notifications to Kafka topics, through librdkafka. It has no Channels: topics
are not read into entities.

NGSI-LD has no Kafka binding: the endpoint below is coraine's own, in the form TS 104 243 gives MQTT's.

## Notifications to `kafka://`

Everything is in the Subscription:

| Where | What |
|---|---|
| `endpoint.uri` | `kafka://<host>[:<port>][,<host>[:<port>]]/<topic>` - one server or more of the cluster, the port 9092 by default. A topic is 1 - 249 of `A-Z a-z 0-9 . _ -`. No user or password in it: a 400 |
| `endpoint.notifierInfo` | the key, the credentials and the security protocol, below |
| `endpoint.receiverInfo` | headers of the message |

| `notifierInfo` key | Value |
|---|---|
| `Kafka-Key` | the key of every message. Not given: the entity's id, when the Notification has one entity; with several, no key |
| `Kafka-User`, `Kafka-Password` | SASL credentials, together and with `Kafka-SASL-Mechanism`, as they are (nothing is escaped). A response shows the password as `***` |
| `Kafka-SASL-Mechanism` | `PLAIN`, `SCRAM-SHA-256` or `SCRAM-SHA-512`; mandatory with a user |
| `Kafka-Security-Protocol` | `PLAINTEXT`, `SSL`, `SASL_PLAINTEXT` or `SASL_SSL`. Default: `SASL_SSL` with a user, else `PLAINTEXT` |

```json
{
  "id": "urn:ngsi-ld:Subscription:line7",
  "type": "Subscription",
  "entities": [ { "type": "Machine" } ],
  "notification": {
    "endpoint": {
      "uri": "kafka://kafka1:9092,kafka2:9092/machines",
      "notifierInfo": [
        { "key": "Kafka-User",           "value": "coraine" },
        { "key": "Kafka-Password",       "value": "secret" },
        { "key": "Kafka-SASL-Mechanism", "value": "SCRAM-SHA-512" }
      ]
    }
  }
}
```

⚠ Without `--bridges kafka` the broker has nothing that speaks Kafka, and a Subscription with such an endpoint
is refused (400) when it is created or updated.

## The message

- **Value**: the Notification, as an HTTP endpoint gets it in the body.
- **Headers**: what an HTTP endpoint gets in headers - `Content-Type`, `Link` (when the @context is not in the
  body), `NGSILD-Tenant` (when not the default tenant) and each `receiverInfo` pair.
- **Key**: Kafka keeps the order of the messages of one key, so by default the changes of one entity arrive in
  order. NGSIv2-format notifications have no default key, as in Orion.

A message counts as sent when every in-sync replica has it (`acks=all`, idempotent producer). When it is not:

- **no server of the list can be used** - none answers, or they refuse the credentials or the certificate: the
  notification fails after about a second, when each has been tried more than once. A server that is connected and slow
  to answer is waited for, 10 seconds at most;
- **a connection that has delivered before** is lost: the message is tried again for 10 seconds, so a short outage
  loses nothing.

A failed notification is `status` `failed` and `timesFailed` in the Subscription, and the reason in the broker's log.

The connections are kept: one producer per list of servers and settings, whatever the number of Subscriptions.

With `--insecureNotif`, the server's certificate is not verified.

## NGSIv2: `kafka` and `kafkaCustom`

The NGSIv2 API plugin takes Orion's `notification.kafka` and `notification.kafkaCustom`, with Orion's message:
the NGSIv2 notification, the headers `Fiware-Service`, `Fiware-Servicepath` (Orion's spelling: the case matters in Kafka) and `Ngsiv2-AttrsFormat`, and no
key unless the subscription gives one ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2)). The Kafka
subscriptions of an Orion database are migrated ([Migration](migration.md)).

## Tests

`subscription_notify_kafka`, and corNgsiV2's `v2_notification_kafka`, both against librdkafka's own mock
cluster (`test/funcTests/tools/kafkaMock.c`): no Kafka server is needed.
