### Fixed

- `lang` with a `q=0` range (TS 104 175 § 7.2.7, "not acceptable"): when no range matched, the default language
  (`@none`, then `en`, then the first key) could be the excluded one - `lang=en;q=0` answered `en`. The default now
  skips excluded languages (`nl;q=0` also excludes `nl-BE`); only when every language is excluded is one returned all
  the same, rather than no value (corNgsild#194).
