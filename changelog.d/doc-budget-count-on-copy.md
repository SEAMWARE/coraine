### Faster

- corDB: with the response byte budget on (`--maxResponseSize`, on by default) an entity query no longer walks each
  entity of its page a second time to count it: the entity's copy is counted while it is made (corDB#76,
  corAlloc#12). The budget cost corDB's queries 8-16 %; now within the run-to-run spread. The budget counts the bytes
  the copy takes in the request's memory, no longer the length of the JSON rendering.
