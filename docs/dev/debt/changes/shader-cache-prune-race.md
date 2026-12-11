# shader

## add Functional

- [Shader cache key pruning](../../../core/shader/recompiler/ShaderDiskCache.cpp) (shader recompiler): housekeeping reads a sibling key folder's `last-used` stamp and then removes the folder when the stamp is more than 14 days old, with no lock between the two steps. Another process that starts using that key in between (refreshing its stamp or opening its files) can have the folder removed while it uses it, losing the shaders cached there. Closes when: the read and the removal exclude a process that takes the key, for example through a lock on the key folder.
