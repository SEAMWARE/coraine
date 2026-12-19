### Changed behaviour

- A page of an EntityMap is filled to `limit` (TS 104-175 § 7.4.2.4): an entity that is gone, or no
  longer matches the query, is removed from the map and the page takes the map's next entities in its
  place. Before, it was only left out of the page, which was then shorter than `limit`.
  `NGSILD-Results-Count` is the number of entities the map still holds, and the next page starts at
  `offset` + the entities on this one. An entity whose Context Source does not answer stays in the map.
