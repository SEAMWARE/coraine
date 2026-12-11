### New

- NGSIv2's `maxFailsLimit` on an NGSI-LD Subscription: the member `x-ngsiv2-maxFailsLimit`. So many failed
  notifications in a row stop the subscription: `isActive` false and `status` `"stopped"` (not `"paused"`: the broker
  stopped it), stored, not notified until a PATCH sets `isActive` true. A delivered notification starts the count
  again; a restart starts it at 0. An integer greater than 0; not with `timeInterval`, not on a Context Source
  subscription, else a 400. ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#stopped-after-failed-notifications))
