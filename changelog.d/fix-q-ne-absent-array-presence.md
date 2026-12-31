### Fixed

- A `q` value-path inequality (`q=a[b.c]!=X`, and `!~=`) no longer matches an Entity whose Attribute
  `a` has an array value in which no element carries the `b.c` value-path. The path is absent, so the
  Entity is not a match (§ 7.2.3.2 / § 7.2.3.3) - as the in-broker matcher and the corDB backend already
  answered; only the mongoc backend counted the empty array the path resolved to as "present".
