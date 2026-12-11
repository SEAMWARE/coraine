### Changed behaviour

- `?via=` and `options=audit` are refused - 400 InvalidRequest, as any unknown URL parameter or `options` token -
  instead of accepted and ignored. Neither is NGSI-LD (`Via` is a header, and is answered as before).
