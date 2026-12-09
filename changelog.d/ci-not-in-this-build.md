### Fixed

- The tests of a feature compiled out (`*_not_in_this_build`, marked `SKIP_FEATURE`) run every night, each on a
  build without its feature (`test/funcTests/tools/notInThisBuild.sh`, the nightly's `switches` job). No job ran
  them before: every functest job runs the default build, where they are skipped. The first run found
  `registrations_not_in_this_build` expecting the "Empty Structure" 400 that an empty registration no longer gets
  (it gets "Missing Type", on every build).

### Documentation

- Building - details says where the `SKIP_FEATURE` tests run.
