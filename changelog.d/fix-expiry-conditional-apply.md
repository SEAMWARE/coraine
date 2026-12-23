### Fixed

- Two reads that find the same expired Attribute instance at the same moment remove it, and report it, once. The removal is written only while the entity is still as that read saw it (unchanged modifiedAt). The other read writes nothing and reports nothing.
