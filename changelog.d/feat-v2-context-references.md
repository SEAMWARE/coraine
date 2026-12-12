### New

- NGSIv2 API plugin: `contextReferences` in custom notifications (`httpCustom`, `mqttCustom`) - the entities a
  subscription's template names are read when a notification is built, and its macros see them
  (`${contextReferences[0].temperature}`). The broker registers its local entity read with corNgsild
  (`ldNotifyEntityReadSet`), shared with the throttling flush.
