### Fixed

- Service Execution through a bridge: past its `executionTimeout` the bridge is asked to cancel the execution, a report that still comes is refused as for any ended execution, and the broker keeps nothing of it; an outcome reported before the bridge's `serviceExecute` has returned ends the execution cleanly (it was freed by a thread that still used it)
