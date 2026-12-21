### Changed behaviour

- A subscription that does not give `notification.endpoint.cooldown` has no cooldown: after a failed
  notification, the next change is notified again, as TS 104-175 clause 5.2.6.6.1 has it (the member is optional
  and has no default). `--cooldownMillis` defaulted to 30000, so a receiver that failed once - restarting, say -
  lost every notification of the next 30 seconds, even when it was back. The default is 0 now; `--cooldownMillis`
  still gives such subscriptions a cooldown, and a subscription's own `cooldown` is honoured as before.
  ([Command-line options](doc/options.md#--cooldownmillis))
