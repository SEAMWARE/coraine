### Faster

- A batch of many Entities: Batch Create, Upsert, Update, Merge and Delete find an Entity in the batch by a hash of its id, no longer by comparing it with the ids of the batch, one by one.
