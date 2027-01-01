# coraine

A lightweight **NGSI-LD Context Broker** written in C, fully implementing
**ETSI GS CIM 009 v1.9.1** and passing the official ETSI NGSI-LD conformance test
suite.<sup>\*</sup>

coraine is small — one process, 13 MiB of RAM idle and answering its first request 8.2 ms
after `exec` (libmicrohttpd + `corDB`; 17 MiB and 6.7 ms with the built-in HTTP server;
[Performance](performance.md), RAM 2026-09-16, start-up 2026-12-04), with no other service required — and plugin-driven: the storage
backend, the temporal history, the extra API surfaces and (next) the wire
protocol itself are shared libraries chosen at startup. The core
broker speaks NGSI-LD; the plugins decide where data lives, what extra endpoints
exist, and how the broker talks to the world.

<sup>\*</sup> The conformance runs use a corrected fork of the ETSI suite. The changes
are test-side fixes — the suite has bugs of its own and parts of it do not run as
published — never relaxations of what the broker must do. They are filed upstream,
as merge requests for the suite's maintainers to review; until they are merged, the
result is against the corrected suite, not the published one: 1106 of 1106 test
cases, on MongoDB + TimescaleDB and on `corDB` (2026-10-07).

## Where to go

| If you want to | Read |
|----------------|------|
| install, build and run it | [Installation & Administration](installation.md) |
| run several instances behind a load balancer | [High Availability](high-availability.md) |
| hold more than one broker's RAM with corDB | [Scaling out corDB](scaling-out.md) |
| plan for 100 million requests a second, with HA (a design) | [100 million requests a second, and HA](extreme-scale.md) |
| move another broker's data into it (Orion-LD today) | [Migrating a database to coraine](migration.md) |
| see the API in action | [API walkthrough](api-walkthrough.md) |
| understand how it is put together, or write a plugin | [Plugin architecture](plugin-architecture.md) |
| know what it costs to run, and how fast it is | [Performance and footprint](performance.md) |
| build a broker for your own workload - the profile, the allocator, the lock | [Extreme performance](extreme-performance.md) |
| judge how well it is tested | [Test coverage](coverage.md) |
| know what is not built yet | [Roadmap](roadmap.md) |
| see every idea, planned or only possible | [Ideas](ideas.md) |
| connect it to DDS or ROS 2 | [DDS and ROS 2](dds.md) |
| see how it will reach devices without an IoT Agent | [Speaking to devices directly](device-protocols.md) |
| see how an IoT Agent's commands become Service Executions (design) | [IoT Agents as Service Executors](iot-agent-executor.md) |
| see how an IoT Agent's measures become DataChannel records (design) | [IoT Agent measures as DataChannel records](iot-agent-measures.md) |
| read Modbus devices and PLCs, and write to them | [The Modbus bridge](modbus-bridge.md) |
| send notifications over MQTT, or map MQTT topics to attributes | [The MQTT bridge](mqtt-bridge.md) |
| send notifications to Kafka topics | [The Kafka bridge](kafka-bridge.md) |
| run rules (when this, do that) inside the broker | [The rule engine in the broker](cep-plugin.md) |
| read and write OPC UA servers - Variables as attributes, Methods as Service Executions | [The OPC UA bridge](https://github.com/SEAMWARE-cor/corOpcuaBridge) |
| read a CKAN portal's DataStore resources into entities | [The CKAN bridge](https://github.com/SEAMWARE-cor/corCkanBridge) |
| secure it - the Data Space Connector's tokens and policies, or your own security layer, inside the broker | [Authorization in the broker](authorization.md) |
| see what an alternative provider side for the Data Space Connector, built on coraine, would be - a proposal | [A Cor Data Space Connector](cor-data-space-connector.md) |
| see the binary format for snapshots, the log and cor:// (design draft) | [The cor format and cor://](cor-protocol.md) |
| see what is served beyond the NGSI-LD API, under `/ngsi-ld/ex/v1` | [/ngsi-ld/ex/v1](ex-prefix.md) |
| use the API over a WebSocket and get the notifications on it | [WebSocket](websocket.md) |
| create a subscription whose notifications come back on the response, over plain HTTP | [Server-Sent Events](sse.md) |
| see where HTTP/2 and HTTP/3 stand - what they bring, a proxy in front today, what building them takes | [HTTP/2 and HTTP/3](http-versions.md) |
| ask an entity to do something - services, executions, executors | [Service Execution](service-execution.md) |
| see an entity, or a query's entities, as they were at a point in time | [Timepoint](timepoint.md) |
| see when an entity's `expiresAt` was set to what - its history, `expiresAtHistory`, in `/temporal` | [expiresAtHistory](expiresat-history.md) |
| geo-query any GeoProperty of an entity, not just one named (`geoproperty=*`) | [Geo-queries on any GeoProperty](geo-queries.md) |
| keep a time as an attribute - a DateTime, a Date or a Time that `q` and `orderBy` compare as a time | [TemporalProperty](temporal-property.md) |
| see where a request runs - inline, as a coroutine, on a worker - and how it waits | [Coroutines](coroutines.md) |
| read how it got here - designs dropped, regressions found, before and after | the History pages, e.g. [coroutines](history/coroutines.md), [performance](history/performance.md) |

## Support

Questions, bugs and feature requests all belong in
[GitHub issues](https://github.com/SEAMWARE/coraine/issues) — that is where the
maintainers are. General FIWARE questions also reach people under the
[`fiware`](https://stackoverflow.com/questions/tagged/fiware) tag on Stack
Overflow.

## License

[Apache License 2.0](https://github.com/SEAMWARE/coraine/blob/main/LICENSE) —
Copyright 2026 Seamware.
