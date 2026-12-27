### Faster

- **[GET of one attribute](doc/performance.md#one-attribute-read-alone-dbdriverentityattrretrieve)** takes that attribute from the
  store, not the whole entity: on an entity of 50 attributes +70 % requests/s with `corDB`, +39 - 48 % with `mongoc`.
- **`mongoc`: the types of the stored entity**, read before a write when an auth plugin decides on it, without a projection: it cost
  MongoDB more CPU than the whole document.
