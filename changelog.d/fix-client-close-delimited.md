### Fixed

- A notification to a receiver that answers HTTP/1.0 with no `Content-Length` and closes the connection (Python's
  `http.server`, the ETSI suite's notification mock) counted as failed - the subscription's `notification.status`
  `failed`, and a context source registration subscription's next notifications held back by the cooldown - although
  the receiver had answered 200. Such a response ends where the connection does; it is now read to the end. Broken
  since #717 (HTTP/1.0 connections close after the response), not released.
