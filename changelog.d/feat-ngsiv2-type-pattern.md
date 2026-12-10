### New

- NGSIv2's `typePattern` on an NGSI-LD Subscription: the `entities[]` member `x-ngsiv2-typePattern`, a regular
  expression on the entity type, in place of `type`. It matches the type as the subscription's `jsonldContext` names
  it, and, like `idPattern`, is not anchored. On-change and periodic subscriptions both honour it; a selector with it
  is not forwarded to Context Sources. `type` and `x-ngsiv2-typePattern` together are a 400.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#type-patterns))
