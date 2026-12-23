### Changed behaviour

- An expired Entity that the broker removes is reported as a deletion: subscribers get the `entityDeleted` notification and its history records the deletion. An expired Attribute instance is reported as a Delete Attribute of that instance (`attributeDeleted`, with its datasetId). Both carry the time of the read that found them expired. The removal used to be silent.
