### Fixed

- `notification.showChanges` on an Attribute with several instances (datasetIds): every instance a change
  wrote carries its own previous value. A `deleteAll`, or an update of one instance, notified none at all,
  and an Entity deletion's notification had a null marker for one instance only - now one per instance,
  each with its `datasetId` and its previous value (TS 104 175 clause 10.5.7; ETSI 046_22_15).
