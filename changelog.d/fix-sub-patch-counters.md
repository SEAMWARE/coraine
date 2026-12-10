### Fixed

- A PATCH of a Subscription or of a Context Source subscription no longer resets its notification counters
  (`timesSent`, `timesFailed`) to the last stored ones, nor its `lastNotification`, `lastSuccess`, `lastFailure`: the
  notifications since the last stats flush are carried over, as they were for a change from another broker.
