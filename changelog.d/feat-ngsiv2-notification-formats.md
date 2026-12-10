### New

- A subscription notifies as NGSIv2 notifies when its `notification.format` is one of NGSIv2's attrsFormats prefixed
  `x-ngsiv2-` (`x-ngsiv2-normalized`, `-keyValues`, `-values`, `-simplifiedNormalized`, `-simplifiedKeyValues`),
  with the NGSIv2 API plugin loaded (`--apiPlugins ngsiv2`): the entities as `GET /v2` gives them, the headers
  `Ngsiv2-AttrsFormat`, `Fiware-Service` and `Fiware-ServicePath`. The first step of NGSIv2 subscriptions - in the
  NGSI-LD API, for receivers of NGSIv2 notifications.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#notifications-in-ngsiv2s-formats))
