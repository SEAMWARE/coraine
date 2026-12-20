# FIWARE Generic Enabler — compliance checklist

coraine is a candidate FIWARE Generic Enabler in the **Core Context Management**
chapter. This file tracks the requirements from
[FIWARE/contribution-requirements](https://github.com/FIWARE/contribution-requirements)
against the state of this repository, so the gap is visible rather than remembered.

It is organised the way the Foundation's own checklist is — **New GE** (what is
needed to be accepted as Incubated), then **Incubated** (expected within months
of acceptance), then **Mature** (full membership) — because those are three
different bars and conflating them makes the near one look further away than it
is.

> **Incubation does not require full compliance.** The Foundation's words:
> *"It is accepted that Incubated Enablers may not currently comply with all
> 'MUST' requirements of the Development Guidelines, but are expected to be
> working towards fulfilling them."* What is required at this stage is the New
> GE list below plus a credible trajectory.

Status: ✅ done · ⚠️ a real gap we can close ourselves · ⛔ needs the FIWARE
Foundation, an account, or a decision that is not a commit.

Last verified against the repository: **2026-09-16**.

## New Generic Enabler — the bar for acceptance as Incubated

| Requirement | State | Note |
|-------------|-------|------|
| Presented to the TSC for candidature, accepted into a Chapter | ✅ | Presented 2026-09-21, applied 2026-09-28; listed as **Incubated** in the FIWARE Catalogue's **Core Context Management** chapter |
| Show how it integrates within the overall FIWARE Architecture | ✅ | [Architecture fit](#architecture-fit) below — north/southbound, federation via registrations, and which pieces are optional, with a diagram. ⚠️ ASCII, so it renders anywhere; the TSC deck wants it drawn properly |
| Signed harmonized [Entity CLA](https://fiware.github.io/contribution-requirements/entity-cla.pdf) | ✅ | The GE requirements: "The `CONTRIBUTING.md` guidelines MUST include the template of the Contribution License Agreement for individuals and entities contributing code to the component", aligned with clauses 2.1-2.3 of the harmonized templates. [`CLA-individual.md`](https://github.com/SEAMWARE/coraine/blob/main/CLA-individual.md) and [`CLA-entity.md`](https://github.com/SEAMWARE/coraine/blob/main/CLA-entity.md): the Harmony HA-CLA-I/E 1.0 texts filled in for coraine (Seamware the "Us", Apache License 2.0 for Media, the law of Spain), linked from `CONTRIBUTING.md`; a signed agreement goes to coraine-support@seamware.com |
| Codebase available on GitHub | ✅ | `github.com/SEAMWARE/coraine`, public |
| Appropriate open-source licence | ✅ | Apache 2.0 — `LICENSE` at the root, detected by GitHub as `Apache-2.0`, SPDX header in every source file |
| **Instantiable directly in a running state by any competent developer, without referring to other dependent technologies** | ✅ | `coraine --database ramDB` — one process, 4.8 MiB of added files, no database server, ready ~12 ms after `exec` (measured as corDB in RAM, which ramDB is); `--database corDB` keeps the store on disk too, in `/var/lib/coraine/db` or a `--dbDir`. See the note below |
| Dockerfile available within the codebase | ✅ | `docker/Dockerfile`, plus `docker-compose.yml` and `docker-compose-distops.yml` |
| Basic documentation in Markdown, complete enough for usage | ✅ | all of `doc/`, published on Read the Docs |
| — a Quick Start guide | ✅ | README § Quick start |
| — Admin installation: standalone with configuration files | ✅ | [`doc/installation.md`](installation.md) |
| — Admin installation: Docker / docker-compose with `ENV` variables | ✅ | same, and every CLI option has a `CORAINE_<OPTION>` environment variable |
| — Developer documentation: how to call the API programmatically | ✅ | [`doc/api-walkthrough.md`](api-walkthrough.md) |
| — User documentation: how to use the GUI | n/a | there is no GUI |
| — Apiary / API specification | ✅ | Referenced rather than restated — README § API specification links ETSI ISG CIM's OpenAPI 3.0.3 on ETSI Forge (publicly readable, no account) and names ETSI GS CIM 047. ⚠️ Stated honestly there: that file was last updated **April 2022** and describes ~v1.7.1–1.8.1, not the v1.9.1 implemented here; an ETSI STF is producing a current one. For the newer clauses the specification document is the authority |
| **Stateful component: state persistable between instantiations, no manual set-up** | ✅ | With `--database mongoc`, and with `corDB` plus `--dbDir <directory>` (a log and snapshots, no database server) - see the note below |
| Commitment to complete the remaining Incubated requirements | ✅ | this file is the tracking |

### Two notes: no dependencies, and persistence

**The zero-dependency requirement is where coraine is strongest.** Every example
the Foundation gives for "instantiable without referring to dependent
technologies" is about *hiding* a dependency — Keyrock behind MySQL, an IoT
Agent behind MongoDB, QuantumLeap behind CrateDB. coraine with `corDB` has no
dependency to hide: no database server, no runtime, no JVM, three added shared
libraries of which two are GEOS.

**Persistence comes without giving that up.** `corDB` with `--dbDir` keeps the
store in a directory - an append log synced every 100 ms and snapshots - so a
deployment survives a restart with still no database server. A clean stop loses
nothing, and neither does a broker crash or `kill -9` (the log is memory-mapped:
a record is in the kernel's page cache before the response); a machine that dies,
at most the last 100 ms (or nothing, with `--dbSync request`).
What it costs is measured in [Performance](performance.md), "corDB on disk".

### Submission checklist

Sent to FF Staff with the [application form](https://www.fiware.org/catalogue/submit-your-software/):

| Item | State | Value |
|------|-------|-------|
| URLs of all GitHub repositories holding the code base | ✅ | `SEAMWARE/coraine` plus the libraries it builds on: `corBase`, `corLog`, `corAlloc`, `corArgs`, `corHash`, `corTree`, `corJson`, `corProm`, `corRest`, `corHttp`, `corBridge`, `corNgsild`, `corJsonld`, `corPlugin`, `corDdsBridge`, `corModbusBridge`, `corMqttBridge`, `corCkanBridge`, `corOpcuaBridge`, `corLibs`, `corTest` |
| Version number of the initial catalogue release, matching a real tag | ✅ | **0.4.0** — tag `v0.4.0`, GitHub release published 2026-08-28 |
| Location of the official `Dockerfile` | ✅ | `docker/Dockerfile` |
| URL of the official documentation, ideally Read the Docs | ✅ | `https://coraine.readthedocs.io` |
| Name and email of the owner/caretaker | ✅ | Ken Zangelin |
| Elevator pitch, "What is?" and "Why use?" texts | ✅ | drafted below — to be pasted into the form, and worth moving into the README |

## Submission texts

**Elevator pitch** (one sentence):

> coraine is an NGSI-LD context broker written in C that runs as a single
> 4 MiB process with no database server, and still implements the whole of
> ETSI GS CIM 009 v1.9.1.

**What is coraine?** (one paragraph):

> coraine is a FIWARE Generic Enabler in the Core Context Management chapter: an
> NGSI-LD context broker implementing ETSI GS CIM 009 v1.9.1 — entities,
> subscriptions, registrations, distributed operations, temporal queries and
> GeoJSON — and passing the ETSI conformance test suite (with its test-side
> corrections, filed upstream for review). It is written in C and
> built as a plugin host: the current-state store, the temporal backend and
> additional API surfaces are shared libraries loaded at start-up. Deployed with
> its in-process store it is one executable and two shared libraries, 4.8 MiB
> of files a machine did not already have, answering requests 12 ms after it is
> started. Deployed with MongoDB and TimescaleDB it is the same broker with
> persistence and history, configured by a command-line flag.

**Why use coraine?** (one paragraph):

> Because the broker stops being the part of the deployment you have to plan
> around. A conventional NGSI-LD deployment is a broker plus a MongoDB server
> plus a time-series database; on eight shared cores, one broker core doing
> batch writes through MongoDB needs four MongoDB cores behind it before the
> database stops being the bottleneck. coraine's in-process store removes both
> servers: the same eight cores serve 40 000 queries a second instead of 23 000,
> temporal history costs nothing measurable instead of 91% of the write rate,
> and the installed footprint drops from 24 third-party libraries to three. That
> makes it deployable where a broker did not previously fit — a gateway, an
> edge node, a container with one core — while remaining the same
> specification-complete broker in the data centre. Every number here is
> measured and reproducible: see [Performance and footprint](performance.md).

## Architecture fit

Where coraine sits in the FIWARE architecture, for the "MUST show how it
integrates" requirement:

- **Chapter: Core Context Management.** coraine is a context broker — the same
  role and the same NGSI-LD interface as the other brokers in the chapter, so
  anything that speaks NGSI-LD to a FIWARE broker speaks it to coraine
  unchanged. That includes the FIWARE tutorials, which now offer coraine as a
  broker option.
- **Northbound**, it serves the NGSI-LD API over HTTP(S) to applications and to
  other FIWARE components — Wirecloud, Knowage, Cygnus, Draco, QuantumLeap —
  and notifies subscribers over HTTP or MQTT.
- **Southbound**, it accepts context from IoT Agents exactly as any NGSI-LD
  broker does. It is also able to *be* the agent: the same source code compiles
  to a reduced "cor-agent" configuration, so a small deployment need not run
  both.
- **Context Source Registrations** make it a federation member: coraine forwards
  and aggregates across registered sources, and can itself be registered as a
  source in someone else's federation.
- **Temporal history** goes to PostgreSQL/TimescaleDB through the TRoE plugin,
  or stays in the process — so the historical-data chapter is an option rather
  than a prerequisite.

```text
                    applications · Wirecloud · Knowage · dashboards
                                        │
                                        │  NGSI-LD  (HTTP/HTTPS)
                                        ▼
  ┌──────────────────────────────────────────────────────────────────────────┐
  │                      c o r a i n e   (Core Context Management)           │
  │                                                                          │
  │   NGSI-LD API  ·  entities · subscriptions · registrations · temporal    │
  │                   geo-queries · distributed operations                   │
  │                                                                          │
  │   ┌──────────────────┐   ┌──────────────────┐   ┌────────────────────┐   │
  │   │ current state    │   │ temporal (TRoE)  │   │ API surfaces       │   │
  │   │ ── plugin ──     │   │ ── plugin ──     │   │ ── plugins ──      │   │
  │   │ corDB │ mongoc   │   │ corDB │ timescale│   │ admin · metrics    │   │
  │   └────────┬─────────┘   └────────┬─────────┘   └────────────────────┘   │
  └────────────┼──────────────────────┼───────────────────────────────────────┘
       in this │ process              │ in this process
               │   or                │    or
               ▼                      ▼                     │            ▲
          MongoDB                PostgreSQL +               │            │
          (optional)             TimescaleDB                │            │
                                 (optional)                 │            │
                                                notifications│            │ context
                                                 HTTP · MQTT │            │
                                                             ▼            │
                                              subscribers          IoT Agents,
                                                                   devices, or
                                                                   coraine itself
                                                                   as "cor-agent"
                          ┌───────────────────────────────────────────┐
                          │  federation, via Context Source           │
                          │  Registrations: coraine forwards to and   │
                          │  aggregates from other NGSI-LD sources,   │
                          │  and can be registered as one itself      │
                          └───────────────────────────────────────────┘
```

Three things the diagram is meant to make obvious:

- **The dashed boxes are plugins, and two of them can be nothing at all.** With
  `--database corDB --troe corDB` the two optional servers below the line
  disappear and the broker is one process. That is the same broker, the same
  API, and the same conformance results — configured by a flag, not a different
  product.
- **The southbound arrow points both ways.** coraine accepts context from IoT
  Agents like any NGSI-LD broker, and the same source code compiles to a
  reduced agent configuration, so a small deployment need not run both.
- **Federation is not a separate component.** Registrations make any coraine a
  member of a federation of NGSI-LD sources, in either direction.

⚠️ This is the text-and-ASCII version, which renders anywhere. For the TSC
presentation it wants drawing properly.

## Incubated Generic Enabler — expected within months of acceptance

| Requirement | State | Note |
|-------------|-------|------|
| Entry in the FIWARE Catalogue under the agreed Chapter | ✅ | [Core Context Management](https://github.com/FIWARE/catalogue/tree/master/core#coraine), as Incubated |
| Mirroring GitHub webhook configured | ⛔ | Foundation configures it |
| Read the Docs project available | ✅ | `coraine.readthedocs.io`, building on every merge |
| Read the Docs styled with the FIWARE and Chapter CSS | ✅ | `fiware_readthedocs.css` in `mkdocs.yml`; chapter badge on `doc/index.md` |
| Automatic documentation generation configured | ✅ | `mkdocs.yml` + `.readthedocs.yaml`, with `fail_on_warning: true` so a dead cross-reference fails the build instead of shipping |
| Analytics configured for the Read the Docs portal | ⚠️ | Not configured. Needs a Google Analytics property shared with the Foundation |
| Docker image available in **FIWARE's** Docker Hub account | ⚠️ | Images are published to `quay.io/seamware/coraine` on every merge to main, one immutable tag per merge, never `latest` (the one moving tag, `testing`, is for test setups); a release is `quay.io/seamware/coraine:<version>`, linux/amd64 + linux/arm64. FIWARE's copy (`fiware/coraine`, `quay.io/fiware/coraine`) is made by [`.github/fiware/image-clone.sh`](https://github.com/SEAMWARE/coraine/blob/main/.github/fiware/image-clone.sh), described by `.github/fiware/config.json`, run by the Foundation at a release - the clone itself is a Foundation step. The image runs as a non-root user (UID 1026) |
| Roadmap available and linked from the FIWARE roadmap | ✅ | [`doc/roadmap.md`](roadmap.md), the backlog in detail on the same page — the link into the FIWARE wiki is a Foundation step |
| Release schedule aligned with the FIWARE release schedule | ⛔ | once in the Catalogue |
| Access provided for the FIWARE monitoring tool | ⛔ | Foundation |

## Mature Generic Enabler — full membership

| Requirement | State | Note |
|-------------|-------|------|
| All FIWARE **MUST** requirements fulfilled | ✅ | every one on coraine's side. The ⛔ and ⚠️ rows above are the steps that follow acceptance - the Foundation's (the Docker Hub copy, for which `.github/fiware/image-clone.sh` is ready; the mirroring webhook; monitoring access; the tour guide) and the Read the Docs analytics property set up with it. The two development-lifecycle requirements are met, below |
| OpenSSF Best Practices badge displayed **and passing** | ✅ | **Passing** (2026-12-19): [bestpractices.dev project 18383](https://www.bestpractices.dev/projects/18383), the badge at the top of the README. Behind it: `SECURITY.md` with a vulnerability-reporting process, GitHub private vulnerability reporting and secret scanning **enabled**, static analysis (CodeQL, `security-extended`, on every pull request and on `main`; no open alerts), `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`, `CHANGELOG.md`, issue and pull-request templates, tests run automatically, and a documented release process. Static analysis of the Cor-Libs is a roadmap item |
| Demonstrated real need, with adoption statistics presented to the TSC | ✅ | See [Adoption](#adoption) below. An open-source broker does not know its users; what is public is below, and is presented to the TSC |
| Stack Overflow tag registered | ✅ | [`fiware`](https://stackoverflow.com/questions/tagged/fiware), FIWARE's own tag, which most GEs use (only a few, Orion's `fiware-orion` among them, have one of their own); the README and the docs' index point to it, beside GitHub issues |
| Public instance on FIWARE infrastructure (where suitable) | ⛔ | Foundation, and optional |
| Tour guide entry | ⛔ | Foundation |

### The two development-lifecycle requirements, and how coraine meets them

Relaxed during incubation, required to graduate, and both are structural rather
than technical:

- **"Pull Request approval MUST be issued by a third party. Nobody can
  auto-merge their contributions."** Every change goes through a
  pull request, and the person who writes the change is not the person who
  approves and merges it: the implementation is done by an agent working in the
  open, the maintainer reviews the diff and the test results and merges. The
  intent of the rule — that nobody lands their own work unreviewed — is met.
  What the rule cannot be read to require, on the evidence of how it has been
  applied to mature GEs in this chapter, is two salaried humans; that has not
  been the standard in practice: Orion-LD, a mature GE of this chapter, had one
  maintainer for most of its life, who opened and merged its pull requests.
- **"Before merging an open Pull Request CI status MUST be green."** CI runs on
  every pull request (functests against both `corDB` and `mongoc`, sharded by
  time) and a nightly adds valgrind, the ETSI conformance suite, coverage and
  the performance run. It is enforced, not left to discipline: since
  2026-10-05 `main` requires the check `functests passed`, the gate job of every
  pull request's CI, and a pull request cannot be merged while it is not green.

## Adoption

An open-source broker does not know who runs it: anybody can download it, from GitHub,
quay.io or the apt repository, and nothing reports back. What is public, on 2026-12-20:

**The FIWARE Foundation's own components use it.**
- The FIWARE MCP-Server tutorial offers coraine as a broker beside Scorpio and Stellio
  ([tutorials.MCP-Server](https://github.com/FIWARE/tutorials.MCP-Server), `./services coraine`).
- The FIWARE TM Forum API ([tmforum-api](https://github.com/FIWARE/tmforum-api)) runs against
  coraine: its data model was adapted to it (an attribute renamed from `valueType`, which
  coraine reserves).
- Issues filed from that use: #511, #512, #514, #523 (2026-10-29), distributed operations and
  batch upsert - all fixed.

**Others use it and report what they find.** #70 (2026-09), #650 (2026-11), #669 and #670
(2026-12, data brought in with `coraine-import`).

**Orion-LD users are moving to it.** Answers to the maintainer's recommendation, in the
Orion-LD repository: [#1459](https://github.com/FIWARE/context.Orion-LD/issues/1459) (2026-11-15,
"I will take in consideration to migrate to Coraine"),
[#1951](https://github.com/FIWARE/context.Orion-LD/issues/1951) (2026-12-16, "planning to migrate
to coraine on the long term"), [#2007](https://github.com/FIWARE/context.Orion-LD/issues/2007)
(2026-10-20, the author of Antares, an NGSI-LD broker in Rust: "I've been following coraine for a while").
Migration tools move a database to coraine, from Orion-LD and all the way from Orion (NGSIv2) - entities,
subscriptions and history, with their identities and system timestamps ([`doc/migration.md`](migration.md)); with
the NGSIv2 API plugin (`--apiPlugins ngsiv2`) NGSIv2 clients keep working, both APIs serving the migrated data as
one dataset.

**GitHub's numbers** (`SEAMWARE/coraine`, 2026-12-20): 6,478 clones by 937 unique cloners in the
last 14 days; 341 page views by 40 unique visitors; 12 stars, one a week since August, from 12
different accounts; 2 forks. The apt repository: 46 clones, 27 unique, in the same 14 days.

## Other general requirements

| Requirement | State | Note |
|-------------|-------|------|
| GitHub Issues used for issue tracking | ✅ | enabled and in use |
| README — description, table of contents, install, usage, API, licence | ✅ | |
| README — badges: chapter, licence, container, release, docs, support | ✅ | six badges, all resolving |
| README — CI build badge | ✅ | two, in fact: the per-PR CI workflow and the nightly |
| Documentation in Markdown | ✅ | no reStructuredText, no `<a>` anchor tags |
| Repository description not blank | ✅ | set |
| Mandatory GitHub topics | ✅ | `c`, `context-broker`, `etsi`, `fiware`, `iot`, `linked-data`, `ngsi-ld` |
| Configurable through environment variables | ✅ | `CORAINE_<OPTION>` for every option |
| No fixed ports in the image | ✅ | `--port`, nothing hard-wired |
| No stale pull requests older than 90 days | ✅ | none open |
| Security policy / vulnerability reporting | ✅ | `SECURITY.md`, and GitHub private vulnerability reporting is enabled — plus what is *not* a vulnerability (no auth in the broker, tenants are a namespace) so reports arrive about real things |
| Contributing guide, code of conduct, changelog | ✅ | `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md` (Contributor Covenant), `CHANGELOG.md` |
| Issue and pull-request templates | ✅ | `.github/ISSUE_TEMPLATE`, `.github/PULL_REQUEST_TEMPLATE.md` — the PR template asks for the evidence that a fix's test fails without the fix |
| Repository homepage set | ✅ | `coraine.readthedocs.io` |
| Secret scanning | ✅ | enabled (detection). Push protection deliberately left off: the test fixtures contain token-shaped strings and a false positive that blocks a push costs more than it saves |
| Tests, run automatically | ✅ | 1,105 functional tests (2026-12-20) on every pull request, against both `corDB` and `mongoc`; nightly: the ETSI conformance suite (1,505 test cases, 1,495 pass - the other 10 are coraine's listed [deviations](https://github.com/SEAMWARE/coraine/blob/main/test/etsi/deviations.txt), each with its reason), valgrind, arm64, coverage |
| Linter / automated code format | ⚠️ | Style is enforced by review; nothing wired in. Deliberate for now — a formatter imposed on this codebase would rewrite comment alignment that carries meaning, so it needs a configuration written for it rather than a default |
| Tutorial provided | ✅ | [`doc/api-walkthrough.md`](api-walkthrough.md), and coraine is now a broker option in the FIWARE tutorials |

## Still to do - none of it blocks graduation

1. **Read the Docs analytics** — needs a Google Analytics property, created under
   an account and shared with the Foundation. Nothing in the repository blocks it.
2. **The architecture diagram, drawn** — the ASCII one above is the substance.

Everything on the ⛔ lines is a step the FIWARE Foundation takes, or a
consequence of one.
