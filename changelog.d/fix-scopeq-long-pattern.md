### Fixed

- MongoDB: a `scopeQ` pattern of more than ~500 characters was truncated (a fixed 512-byte buffer) and matched only to there; the scope regex is now sized to the pattern and matched whole, however long
