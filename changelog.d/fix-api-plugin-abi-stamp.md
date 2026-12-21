### Fixed

- An API plugin built against other headers than the broker's was loaded: an `ngsiv2.so` built before
  `CorNgsild` grew set its hooks at other offsets, and every NGSIv2 PATCH of attributes on a tenant crashed
  the broker. API plugins now carry an interface stamp, as the DB and TRoE plugins do
  (`tools/dbAbiStamp.sh --api`): the broker refuses a plugin built against other headers, the plugin a
  broker older than the check, each with a message saying which and how to fix it, exit 1
