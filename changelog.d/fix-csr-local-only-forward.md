### Fixed

- A registration's `management.localOnly` (TS 104 175 § 5.2.6.6.6, § 8.6) is applied: every request forwarded to
  that Context Source asks local scope (`local=true` on `/entities`, `/types`, `/attributes`, `/entityOperations`,
  `/temporal/*`, TS 104 176 § 6.4.11; `localOnly: true` in a forwarded subscription), so the source answers with
  its own data only. It was accepted and stored, but never sent (corNgsild#193).
