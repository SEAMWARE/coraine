### Fixed

- `aggregatedValues` of an attribute with several `datasetId`s: one aggregation per `datasetId`, an array of them (TS 104-175 § 5.3.2.7) - they were aggregated together. With TimescaleDB and MongoDB as history store, a temporal query's `distinctCount` stopped at 64, and `stddev` lost its digits for large values close to each other
