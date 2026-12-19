### Changed behaviour

- The auth plugins (fdsc.so, oidc.so) no longer use an RSA key under 2048 bits from the provider's JWK Set (RFC 7518 § 3.3: "A key of size 2048 bits or larger MUST be used"). A token signed by one is a 401, and the broker logs a warning naming the key's kid and size. A 2048-bit or larger RSA key and EC P-256 keys work as before.
