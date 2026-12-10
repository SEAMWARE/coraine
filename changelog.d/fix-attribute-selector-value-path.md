### Fixed

- Service Execution: an `AttributeSelector` path into a JSON value is q's (TS 104 175 clause 7, `ValuePath`): one
  bracket with the members dotted inside it, `config[mode.night]`, each member `%XX`-decoded (`config[a%2Eb]` is
  the member `a.b`). It took one bracket per member (`config[mode][night]`), which is no q path.
