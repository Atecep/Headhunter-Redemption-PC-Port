# Development builds

Run normal development builds incrementally from the main project directory using the existing build directories, configurations and standard build scripts. Reuse compiled objects, dependencies, generated guest code and compatible caches. Do not create a new build directory for a development phase. Only clean when technically necessary and document why.

After implementing a correction, complete a successful incremental build and leave the updated main project executable ready for manual testing. Keep reports, diagnostic evidence and necessary historical snapshots in the archive. Do not use the archive for normal development builds.
