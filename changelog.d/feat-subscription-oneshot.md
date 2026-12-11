### New

- A Subscription with `"oneshot": true` notifies once, then is paused (`isActive` false, `status` `"paused"`) and
  stored so, until a PATCH sets `isActive` true - NGSIv2's `status` `"oneshot"`. Of matching updates at the same time,
  one notifies. The Orion reader migrates such a subscription (`tools/migrate/orionExport.py`) - it left it out.
  ([API walkthrough](doc/api-walkthrough.md#5-subscribe), [Migration](doc/migration.md#reading-an-orion-ngsiv2-database))
