### Fixed

- mongoc: a PATCH or merge whose write MongoDB refused (a GeoProperty name held as another type, a geometry
  S2 will not take, any other update error) no longer leaks the 1 KiB reply document of the failed update.
