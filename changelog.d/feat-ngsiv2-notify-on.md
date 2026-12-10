### New

- NGSIv2's `alterationTypes` `entityChange` on an NGSI-LD Subscription: the member `x-ngsiv2-notifyOn`. `"change"`:
  an update notifies only when it changed an attribute's value, its type or a sub-attribute (`entityChange` with
  `notifyOnMetadataChange` true); `"valueChange"`: only when it changed a value (`notifyOnMetadataChange` false).
  `createdAt` and `modifiedAt` are no change; an attribute created or deleted is a value change; with
  `watchedAttributes` the change must be one of a watched attribute. Creates and deletes are not filtered.
  Anything but those two strings is a 400. ([corNgsiV2](https://github.com/SEAMWARE-cor/corNgsiV2#which-updates-notify))
