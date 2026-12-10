### New

- NGSIv2's `covered` on an NGSI-LD Subscription: the notification member `x-ngsiv2-covered` (boolean). In an NGSIv2
  format, each attribute of `notification.attributes` the entity has not is in the notification all the same, null
  (`{"type": "None", "value": null, "metadata": {}}`; keyValues `null`). True needs an `x-ngsiv2-*` format and
  `notification.attributes`, and refuses `x-ngsiv2-onlyChangedAttrs`; anything but a boolean is a 400.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#covered-attributes))
