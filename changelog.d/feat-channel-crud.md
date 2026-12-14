### New

- Channel CRUD: `POST /ngsi-ld/ex/v1/channels`, `PATCH` and `DELETE /ngsi-ld/ex/v1/channels/{channelId}`. A Channel
  created over the API is stored in the database of its tenant and brought up again at every start, beside the
  Channels of the configuration file (which the API does not change: 409). Its bridge is handed it before it is
  stored, and a bridge that will not carry it answers 400 with its own reason. A stored Channel whose bridge is not
  loaded is there, dormant. `COR_FEATURE_CHANNEL_CRUD`
  ([doc/bridge-channels.md](doc/bridge-channels.md#creating-changing-and-deleting-channels)).
