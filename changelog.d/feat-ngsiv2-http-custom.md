### New

- NGSIv2's custom notifications on an NGSI-LD Subscription: the endpoint member `x-ngsiv2-httpCustom` (with an
  `x-ngsiv2-*` format and the NGSIv2 API plugin), a template filled in for each entity notified - `url`, `qs`,
  `headers`, `method`, `timeout`, and the body: `payload` (a text; `null` for none), `json` or `ngsi` (patched
  over the entity). Macros `${id}`, `${type}`, `${service}`, `${servicePath}`, `${<attribute>}`. Kept as it was
  sent: its names are never expanded.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#custom-notifications))
