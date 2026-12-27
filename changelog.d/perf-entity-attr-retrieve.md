### Faster

- **[GET of one attribute](doc/performance.md#one-attribute-read-alone-dbdriverentityattrretrieve)** reads that attribute from the
  store, not the whole entity: on an entity of 50 attributes +70 % requests/s with `corDB`, +34 % with `mongoc`.
