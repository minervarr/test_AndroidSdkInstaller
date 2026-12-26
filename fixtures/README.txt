Offline fixtures (static files, no Google data).
repository_small.xml : small repository manifest with the cases the loader must handle (obsolete, other OS, other CPU,
                       sha256-only, missing checksum, repeated path, entities, CDATA, beta/rc versions, a prefixed root).
tiny_ndk.zip         : one top-level directory, an executable, a symlink (toolchains/cc -> clang) and a __MACOSX folder.
flat_tools.zip       : no single top-level directory (the staging directory itself becomes the destination).
