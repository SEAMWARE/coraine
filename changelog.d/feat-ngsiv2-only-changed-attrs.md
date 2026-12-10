### New

- NGSIv2's `onlyChangedAttrs` on an NGSI-LD Subscription: the notification member `x-ngsiv2-onlyChangedAttrs`
  (boolean). An update's notification carries only the attributes the update wrote, within `notification.attributes`;
  with `x-ngsiv2-notifyOn`, only those whose change reached its level. Every notification format; a create, a delete
  and a throttled notification carry the whole entity. Anything but a boolean is a 400.
  ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#only-the-changed-attributes))
